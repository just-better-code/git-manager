// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SideBySideDiff.h"
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>

namespace {
struct Range { int row, start, length; };
struct Token { QString text; int start; };

QList<Token> tokens(const QString &text) {
  static const QRegularExpression pattern("[\\p{L}\\p{N}_]+|\\s+|[^\\p{L}\\p{N}_\\s]");
  QList<Token> result;
  auto matches = pattern.globalMatch(text);
  while (matches.hasNext()) {
    auto match = matches.next();
    result << Token{match.captured(), int(match.capturedStart())};
  }
  return result;
}

// Match words and punctuation so separate edits do not highlight the unchanged
// words between them. Bound the matrix for generated or minified source lines.
void changedWords(const QString &before, const QString &after, int row,
                   int oldOffset, int newOffset,
                   QList<Range> &removed, QList<Range> &added) {
  const auto old = tokens(before), next = tokens(after);
  int n = old.size(), m = next.size();
  if (qint64(n + 1) * (m + 1) > 40000) {
    int prefix = 0, suffix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
           before[before.size() - suffix - 1] == after[after.size() - suffix - 1]) ++suffix;
    if (before.size() > prefix + suffix)
      removed << Range{row, oldOffset + prefix, int(before.size()) - prefix - suffix};
    if (after.size() > prefix + suffix)
      added << Range{row, newOffset + prefix, int(after.size()) - prefix - suffix};
    return;
  }
  QList<int> lengths((n + 1) * (m + 1), 0);
  auto cell = [&lengths, m](int i, int j) -> int & { return lengths[i * (m + 1) + j]; };
  for (int i = n - 1; i >= 0; --i)
    for (int j = m - 1; j >= 0; --j)
      cell(i, j) = old[i].text == next[j].text ? 1 + cell(i + 1, j + 1)
                                               : qMax(cell(i + 1, j), cell(i, j + 1));
  int i = 0, j = 0;
  while (i < n || j < m) {
    if (i < n && j < m && old[i].text == next[j].text) { ++i; ++j; }
    else if (i < n && (j == m || cell(i + 1, j) >= cell(i, j + 1))) {
      removed << Range{row, oldOffset + old[i].start, int(old[i].text.size())};
      ++i;
    } else {
      added << Range{row, newOffset + next[j].start, int(next[j].text.size())};
      ++j;
    }
  }
}
} // namespace

SideBySideDiff::SideBySideDiff(QWidget *parent) : QWidget(parent) {
  setObjectName("SideBySideDiff");
  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(2);
  mTitle = new QLabel(tr("Select a file to compare"), this);
  mTitle->setTextFormat(Qt::PlainText);
  layout->addWidget(mTitle);
  auto splitter = new QSplitter(Qt::Horizontal, this);
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(5);
  mOld = new QPlainTextEdit(splitter);
  mNew = new QPlainTextEdit(splitter);
  mOld->setObjectName("DiffOld");
  mNew->setObjectName("DiffNew");
  for (auto edit : {mOld, mNew}) {
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit->setFrameShape(QFrame::NoFrame);
  }
  for (auto bar : {Qt::Vertical, Qt::Horizontal}) {
    auto oldBar = bar == Qt::Vertical ? mOld->verticalScrollBar() : mOld->horizontalScrollBar();
    auto newBar = bar == Qt::Vertical ? mNew->verticalScrollBar() : mNew->horizontalScrollBar();
    connect(oldBar, &QScrollBar::valueChanged, newBar, &QScrollBar::setValue);
    connect(newBar, &QScrollBar::valueChanged, oldBar, &QScrollBar::setValue);
  }
  layout->addWidget(splitter, 1);
}

void SideBySideDiff::setTitleVisible(bool visible) { mTitle->setVisible(visible); }

void SideBySideDiff::setPatch(const git::Patch &patch) {
  mChanges.clear();
  mCurrentChange = -1;
  mOld->clear();
  mNew->clear();
  mOld->setExtraSelections({});
  mNew->setExtraSelections({});
  if (!patch.isValid()) {
    mTitle->setText(tr("Select one file to compare"));
    return;
  }
  QString name = patch.name(git::Diff::OldFile) == patch.name() ? patch.name()
      : tr("%1 → %2").arg(patch.name(git::Diff::OldFile), patch.name());
  mTitle->setText(tr("%1  —  Before  |  After").arg(name));
  if (patch.isBinary()) {
    mOld->setPlainText(tr("Binary content — use Unified/Image view to inspect this file."));
    return;
  }
  QStringList before, after;
  QList<Range> removedWords, addedWords;
  QList<int> removedRows, addedRows;
  auto text = [](const QByteArray &data) {
    QString line = QString::fromUtf8(data);
    if (line.endsWith('\n'))
      line.chop(1);
    if (line.endsWith('\r'))
      line.chop(1);
    return line;
  };
  auto numbered = [](int number, const QString &content) {
    return QString("%1  %2").arg(number, 6).arg(content);
  };
  for (int h = 0; h < patch.count(); ++h) {
    QString header = QString::fromUtf8(patch.header(h)).trimmed();
    before << header;
    after << header;
    for (int l = 0; l < patch.lineCount(h);) {
      char origin = patch.lineOrigin(h, l);
      if (origin == '-' || origin == '+') {
        QStringList deleted, added, oldText, newText;
        while (l < patch.lineCount(h)) {
          char kind = patch.lineOrigin(h, l);
          if (kind != '-' && kind != '+')
            break;
          if (kind == '-') {
            oldText << text(patch.lineContent(h, l));
            deleted << numbered(patch.lineNumber(h, l, git::Diff::OldFile), text(patch.lineContent(h, l)));
          } else {
            newText << text(patch.lineContent(h, l));
            added << numbered(patch.lineNumber(h, l), text(patch.lineContent(h, l)));
          }
          ++l;
        }
        mChanges << before.size();
        int count = qMax(deleted.size(), added.size());
        for (int row = 0; row < count; ++row) {
          if (mHighlightWords && row < deleted.size() && row < added.size())
            changedWords(oldText[row], newText[row], before.size(),
                          deleted[row].size() - oldText[row].size(),
                          added[row].size() - newText[row].size(), removedWords, addedWords);
          if (row < deleted.size()) removedRows << before.size();
          if (row < added.size()) addedRows << after.size();
          before << deleted.value(row);
          after << added.value(row);
        }
      } else {
        if (origin == ' ') {
          before << numbered(patch.lineNumber(h, l, git::Diff::OldFile), text(patch.lineContent(h, l)));
          after << numbered(patch.lineNumber(h, l), text(patch.lineContent(h, l)));
        }
        ++l;
      }
    }
  }
  mOld->setPlainText(before.join('\n'));
  mNew->setPlainText(after.join('\n'));
  bool dark = palette().color(QPalette::Base).lightness() < 128;
  auto highlight = [](QPlainTextEdit *editor, const QList<int> &rows, const QList<Range> &words,
                       const QColor &color, const QColor &wordColor) {
    QList<QTextEdit::ExtraSelection> selections;
    for (int row : rows) {
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(editor->document()->findBlockByNumber(row));
      selection.format.setBackground(color);
      selection.format.setProperty(QTextFormat::FullWidthSelection, true);
      selections << selection;
    }
    for (const auto &word : words) {
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(editor->document()->findBlockByNumber(word.row));
      selection.cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, word.start);
      selection.cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, word.length);
      selection.format.setBackground(wordColor);
      selections << selection;
    }
    editor->setExtraSelections(selections);
  };
  highlight(mOld, removedRows, removedWords, QColor(dark ? "#63343c" : "#ffe1e4"), QColor(dark ? "#a24a56" : "#ffabb5"));
  highlight(mNew, addedRows, addedWords, QColor(dark ? "#234d38" : "#ddf8dd"), QColor(dark ? "#34764d" : "#9be49b"));
  if (mChanges.isEmpty()) {
    mTitle->setText(tr("%1 — No textual changes").arg(patch.name()));
  } else {
    navigateChange();
  }
}

void SideBySideDiff::setMessage(const QString &message) {
  setPatch(git::Patch());
  mTitle->setText(message);
}

void SideBySideDiff::navigateChange(bool previous) {
  if (mChanges.isEmpty())
    return;
  mCurrentChange = mCurrentChange < 0 ? (previous ? mChanges.size() - 1 : 0)
      : (mCurrentChange + (previous ? -1 : 1) + mChanges.size()) % mChanges.size();
  for (auto edit : {mOld, mNew}) {
    edit->setTextCursor(QTextCursor(edit->document()->findBlockByNumber(mChanges[mCurrentChange])));
    edit->centerCursor();
  }
}

void SideBySideDiff::find(const QString &text, bool previous) {
  if (text.isEmpty()) return;
  auto flags = previous ? QTextDocument::FindBackward : QTextDocument::FindFlags();
  auto first = mOld->hasFocus() ? mOld : mNew;
  auto other = first == mOld ? mNew : mOld;
  for (auto editor : {first, other}) {
    auto original = editor->textCursor();
    bool found = editor->find(text, flags);
    if (!found) {
      editor->moveCursor(previous ? QTextCursor::End : QTextCursor::Start);
      found = editor->find(text, flags);
    }
    if (found) { editor->setFocus(); return; }
    editor->setTextCursor(original);
  }
}
