// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SideBySideDiff.h"
#include "DiffEditor.h"
#include <QPainter>
#include <QPainterPath>
#include <functional>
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

namespace {
class ConnectionsHandle : public QSplitterHandle {
public:
  ConnectionsHandle(QSplitter *parent, std::function<void(QPainter &, const QRect &)> paint)
      : QSplitterHandle(Qt::Horizontal, parent), mPaint(std::move(paint)) {
    setObjectName("DiffConnections");
  }
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    mPaint(painter, rect());
  }
private:
  std::function<void(QPainter &, const QRect &)> mPaint;
};
class ComparisonSplitter : public QSplitter {
public:
  ComparisonSplitter(QWidget *parent, std::function<void(QPainter &, const QRect &)> paint)
      : QSplitter(Qt::Horizontal, parent), mPaint(std::move(paint)) {}
protected:
  QSplitterHandle *createHandle() override { return new ConnectionsHandle(this, mPaint); }
private:
  std::function<void(QPainter &, const QRect &)> mPaint;
};
}

SideBySideDiff::SideBySideDiff(QWidget *parent) : QWidget(parent) {
  setObjectName("SideBySideDiff");
  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(2);
  mTitle = new QLabel(tr("Select a file to compare"), this);
  mTitle->setTextFormat(Qt::PlainText);
  layout->addWidget(mTitle);
  auto splitter = new ComparisonSplitter(this, [this](QPainter &painter, const QRect &rect) {
    paintConnections(painter, rect);
  });
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(44);
  mOld = new DiffEditor(splitter);
  mNew = new DiffEditor(splitter);
  mOld->setObjectName("DiffOld");
  mNew->setObjectName("DiffNew");
  mConnections = splitter->handle(1);
  mConnections->setObjectName("DiffConnections");
  for (auto edit : {mOld, mNew}) {
    connect(edit, &DiffEditor::foldActivated, this, &SideBySideDiff::toggleFold);
    connect(edit, &QPlainTextEdit::updateRequest, this, [this] { mConnections->update(); });
  }
  for (auto orientation : {Qt::Vertical, Qt::Horizontal}) {
    auto oldBar = orientation == Qt::Vertical ? mOld->verticalScrollBar() : mOld->horizontalScrollBar();
    auto newBar = orientation == Qt::Vertical ? mNew->verticalScrollBar() : mNew->horizontalScrollBar();
    connect(oldBar, &QScrollBar::valueChanged, newBar, &QScrollBar::setValue);
    connect(newBar, &QScrollBar::valueChanged, oldBar, &QScrollBar::setValue);
  }
  layout->addWidget(splitter, 1);
}

void SideBySideDiff::setTitleVisible(bool visible) { mTitle->setVisible(visible); }

void SideBySideDiff::setPatch(const git::Patch &patch) {
  mRows.clear();
  mBlocks.clear();
  mExpanded.clear();
  mOldSource.clear();
  mNewSource.clear();
  mCurrentChange = -1;
  mOldPath = patch.isValid() ? patch.name(git::Diff::OldFile) : QString();
  mNewPath = patch.isValid() ? patch.name() : QString();
  QString name = mOldPath == mNewPath ? mNewPath : tr("%1 → %2").arg(mOldPath, mNewPath);
  mTitle->setText(patch.isValid() ? tr("%1  —  Before  |  After").arg(name)
                                : tr("Select one file to compare"));
  if (patch.isValid() && !patch.isBinary()) {
    auto text = [](const QByteArray &data) {
      QString line = QString::fromUtf8(data);
      if (line.endsWith('\n')) line.chop(1);
      if (line.endsWith('\r')) line.chop(1);
      return line;
    };
    for (int h = 0; h < patch.count(); ++h) {
      for (int l = 0; l < patch.lineCount(h);) {
        char origin = patch.lineOrigin(h, l);
        if (origin == '-' || origin == '+') {
          QList<QPair<int, QString>> deleted, added;
          while (l < patch.lineCount(h)) {
            char kind = patch.lineOrigin(h, l);
            if (kind != '-' && kind != '+') break;
            if (kind == '-') deleted << qMakePair(patch.lineNumber(h, l, git::Diff::OldFile), text(patch.lineContent(h, l)));
            else added << qMakePair(patch.lineNumber(h, l), text(patch.lineContent(h, l)));
            ++l;
          }
          mBlocks << Change{int(mRows.size()), int(deleted.size()), int(added.size())};
          for (int row = 0; row < qMax(deleted.size(), added.size()); ++row) {
            Row aligned;
            aligned.oldText = deleted.value(row).second;
            aligned.newText = added.value(row).second;
            aligned.oldNumber = deleted.value(row).first;
            aligned.newNumber = added.value(row).first;
            aligned.changed = true;
            mRows << aligned;
          }
        } else {
          if (origin == ' ') {
            Row row;
            row.oldText = row.newText = text(patch.lineContent(h, l));
            row.oldNumber = patch.lineNumber(h, l, git::Diff::OldFile);
            row.newNumber = patch.lineNumber(h, l);
            mRows << row;
          }
          ++l;
        }
      }
    }
    // Lex the complete source on each side, including folded context, so block
    // comments and multiline strings keep their language state across folds.
    QByteArray oldSource, newSource;
    for (auto &row : mRows) {
      if (row.oldNumber > 0) {
        row.oldOffset = oldSource.size();
        oldSource += row.oldText.toUtf8() + '\n';
      }
      if (row.newNumber > 0) {
        row.newOffset = newSource.size();
        newSource += row.newText.toUtf8() + '\n';
      }
    }
    mOldSource = QString::fromUtf8(oldSource);
    mNewSource = QString::fromUtf8(newSource);
  }
  render();
  if (patch.isValid() && patch.isBinary()) {
    mOld->setPlainText(tr("Binary content — use Unified/Image view to inspect this file."));
  } else if (patch.isValid() && mBlocks.isEmpty()) {
    setMessage(tr("%1 — No textual changes").arg(name));
  } else if (!mChanges.isEmpty()) navigateChange();
}

void SideBySideDiff::render() {
  mChanges.clear();
  mFolds.clear();
  mFoldRows.clear();
  mVisibleRows = QList<int>(mRows.size(), -1);
  QList<bool> visible(mRows.size(), mContextLines < 0 || mBlocks.isEmpty());
  if (mContextLines >= 0) {
    for (const auto &block : mBlocks) {
      const int end = block.row + qMax(block.oldCount, block.newCount);
      for (int i = qMax(0, block.row - mContextLines); i < qMin(int(mRows.size()), end + mContextLines); ++i)
        visible[i] = true;
    }
  }
  QStringList before, after;
  QList<DiffEditor::Line> oldLines, newLines;
  QList<Range> removedWords, addedWords;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  const QColor red(dark ? "#63343c" : "#ffebed"), green(dark ? "#234d38" : "#eaffea");
  const QColor amber(dark ? "#554a28" : "#fff4d8"), gap(dark ? "#292d32" : "#f1f3f5");
  struct Background { int row; QColor oldColor, newColor; };
  QList<Background> backgrounds;
  auto append = [&](int i) {
    const auto &row = mRows[i];
    const int displayed = before.size();
    mVisibleRows[i] = displayed;
    before << row.oldText;
    after << row.newText;
    oldLines << DiffEditor::Line{row.oldNumber, row.oldOffset, -1};
    newLines << DiffEditor::Line{row.newNumber, row.newOffset, -1};
    if (row.changed) {
      const bool both = row.oldNumber > 0 && row.newNumber > 0;
      backgrounds << Background{displayed, row.oldNumber ? (both ? amber : red) : gap,
                                            row.newNumber ? (both ? amber : green) : gap};
      if (mHighlightWords && both)
        changedWords(row.oldText, row.newText, displayed, 0, 0, removedWords, addedWords);
    }
  };
  for (int i = 0; i < mRows.size();) {
    if (visible[i]) { append(i++); continue; }
    const int start = i;
    while (i < mRows.size() && !visible[i]) ++i;
    mFolds << qMakePair(start, i);
    mFoldRows.insert(before.size(), start);
    const bool expanded = mExpanded.contains(start);
    const auto label = expanded ? tr("▴ Collapse %1 unchanged lines").arg(i - start)
                                : tr("⋯ %1 lines hidden — click to expand").arg(i - start);
    backgrounds << Background{int(before.size()), gap, gap};
    before << label;
    after << label;
    oldLines << DiffEditor::Line{0, -1, start};
    newLines << DiffEditor::Line{0, -1, start};
    if (expanded) for (int row = start; row < i; ++row) append(row);
  }
  for (const auto &block : mBlocks) mChanges << mVisibleRows[block.row];
  mOld->setContent(mOldPath, mOldSource, before, oldLines);
  mNew->setContent(mNewPath, mNewSource, after, newLines);
  auto selections = [](DiffEditor *editor, const QList<Background> &backgrounds,
                       const QList<Range> &words, bool old, const QColor &wordColor) {
    QList<QTextEdit::ExtraSelection> result;
    for (const auto &background : backgrounds) {
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(editor->document()->findBlockByNumber(background.row));
      selection.format.setBackground(old ? background.oldColor : background.newColor);
      selection.format.setProperty(QTextFormat::FullWidthSelection, true);
      result << selection;
    }
    for (const auto &word : words) {
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(editor->document()->findBlockByNumber(word.row));
      selection.cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, word.start);
      selection.cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, word.length);
      selection.format.setBackground(wordColor);
      result << selection;
    }
    editor->setExtraSelections(result);
  };
  selections(mOld, backgrounds, removedWords, true, QColor(dark ? "#a24a56" : "#ffabb5"));
  selections(mNew, backgrounds, addedWords, false, QColor(dark ? "#34764d" : "#9be49b"));
  mConnections->update();
}

void SideBySideDiff::toggleFold(int id) {
  const int scroll = mOld->verticalScrollBar()->value();
  if (mExpanded.contains(id)) mExpanded.remove(id);
  else mExpanded.insert(id);
  render();
  mOld->verticalScrollBar()->setValue(scroll);
}

void SideBySideDiff::paintConnections(QPainter &painter, const QRect &rect) {
  painter.fillRect(rect, palette().color(QPalette::Window));
  painter.setRenderHint(QPainter::Antialiasing);
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (const auto &block : mBlocks) {
    if (block.row >= mVisibleRows.size()) continue;
    const int row = mVisibleRows[block.row];
    if (row < 0) continue;
    const qreal leftTop = mOld->rowY(row) + mOld->viewport()->y();
    const qreal rightTop = mNew->rowY(row) + mNew->viewport()->y();
    const qreal leftBottom = leftTop + block.oldCount * mOld->rowHeight();
    const qreal rightBottom = rightTop + block.newCount * mNew->rowHeight();
    if (qMax(leftBottom, rightBottom) < 0 || qMin(leftTop, rightTop) > rect.height()) continue;
    const bool added = block.oldCount == 0, removed = block.newCount == 0;
    QColor fill(added ? (dark ? "#234d38" : "#eaffea") : removed ? (dark ? "#63343c" : "#ffebed")
                  : (dark ? "#554a28" : "#fff4d8"));
    QColor border(added ? "#70c879" : removed ? "#e5959c" : "#d5b668");
    QPainterPath path;
    const qreal width = rect.width(), middle = width / 2.;
    path.moveTo(0, leftTop);
    path.cubicTo(middle, leftTop, middle, rightTop, width, rightTop);
    path.lineTo(width, rightBottom);
    path.cubicTo(middle, rightBottom, middle, leftBottom, 0, leftBottom);
    path.closeSubpath();
    painter.setPen(border);
    painter.setBrush(fill);
    painter.drawPath(path);
  }
}

void SideBySideDiff::setMessage(const QString &message) {
  mRows.clear();
  mBlocks.clear();
  render();
  mTitle->setText(message);
  mNew->setPlainText(message);
}

void SideBySideDiff::navigateChange(bool previous) {
  if (mChanges.isEmpty()) return;
  mCurrentChange = mCurrentChange < 0 ? (previous ? mChanges.size() - 1 : 0)
      : (mCurrentChange + (previous ? -1 : 1) + mChanges.size()) % mChanges.size();
  for (auto edit : {mOld, mNew}) {
    edit->setTextCursor(QTextCursor(edit->document()->findBlockByNumber(mChanges[mCurrentChange])));
    edit->centerCursor();
  }
}

void SideBySideDiff::find(const QString &text, bool previous) {
  if (text.isEmpty() || mRows.isEmpty()) return;
  auto first = mOld->hasFocus() ? mOld : mNew;
  auto other = first == mOld ? mNew : mOld;
  for (auto editor : {first, other}) {
    const auto current = editor->textCursor();
    auto endpoint = current;
    endpoint.setPosition(previous ? current.selectionStart() : current.selectionEnd());
    const int displayedRow = endpoint.blockNumber();
    int start = mVisibleRows.indexOf(displayedRow);
    int column = endpoint.positionInBlock() - (previous ? 1 : 0);
    if (start < 0) {
      // A fold control stands for hidden source, not for its label's columns.
      start = mFoldRows.value(displayedRow, 0);
      column = previous ? -1 : 0;
    }
    for (int step = 0; step <= mRows.size(); ++step) {
      const int row = (start + (previous ? -step : step) + int(mRows.size())) % mRows.size();
      const QString &source = editor == mOld ? mRows[row].oldText : mRows[row].newText;
      const int from = step == 0 ? column : (previous ? int(source.size()) : 0);
      if (previous && from < 0) continue;
      const int match = previous ? source.lastIndexOf(text, from, Qt::CaseInsensitive)
                                 : source.indexOf(text, from, Qt::CaseInsensitive);
      if (match < 0) continue;
      if (mVisibleRows[row] < 0) {
        for (const auto &fold : mFolds)
          if (row >= fold.first && row < fold.second) { mExpanded.insert(fold.first); break; }
        render();
      }
      auto cursor = QTextCursor(editor->document()->findBlockByNumber(mVisibleRows[row]));
      cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, match);
      cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, text.size());
      editor->setTextCursor(cursor);
      editor->centerCursor();
      editor->setFocus();
      return;
    }
  }
}
