// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SideBySideDiff.h"
#include "DiffEditor.h"
#include "Icons.h"
#include "editor/TextEditor.h"
#include <QStackedWidget>
#include <QPainter>
#include <QPainterPath>
#include <functional>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QHBoxLayout>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QToolButton>
#include <QTimer>
#include <QMouseEvent>
#include <limits>

class DiffOverview : public QWidget {
public:
  struct Marker { int first, count, block, kind; };
  DiffOverview(QWidget *parent, std::function<void(int)> jump)
      : QWidget(parent), mJump(std::move(jump)) {
    setFixedWidth(6);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("All changes in this source. Click to jump to a change; the outline shows visible source lines."));
  }
  void setMarkers(int lines, QList<Marker> markers) {
    mLines = qMax(1, lines);
    mMarkers = std::move(markers);
    update();
  }
  void setVisibleSource(const QRect &viewport, int first, int last) {
    mTrack = QRect(0, viewport.top(), width(), viewport.height());
    mFirst = first;
    mLast = last;
    update();
  }
protected:
  QRectF sourceRect(int first, int count) const {
    const qreal scale = qMax(1, mTrack.height() - 2) / qreal(mLines);
    const qreal top = qBound(qreal(mTrack.top()), mTrack.top() + first * scale,
                            qreal(mTrack.top() + qMax(0, mTrack.height() - 2)));
    return {0, top, qreal(width()), qMin(qMax(2., count * scale), qreal(mTrack.bottom() + 1) - top)};
  }
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    painter.fillRect(mTrack, palette().color(QPalette::Base));
    painter.setClipRect(mTrack);
    const bool dark = palette().color(QPalette::Base).lightness() < 128;
    for (const auto &marker : mMarkers) {
      const QColor color(marker.kind > 0 ? (dark ? "#70c879" : "#3d9b4a")
          : marker.kind < 0 ? (dark ? "#e5959c" : "#cb6574") : (dark ? "#d5b668" : "#b68a27"));
      painter.fillRect(sourceRect(marker.first, marker.count), color);
    }
    if (!mMarkers.isEmpty()) {
      painter.setPen(palette().color(QPalette::Highlight));
      painter.setBrush(Qt::NoBrush);
      painter.drawRect(sourceRect(mFirst, qMax(1, mLast - mFirst)).adjusted(0, 0, -1, -1));
    }
  }
  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton || !mTrack.contains(event->position().toPoint())) return;
    int nearest = -1;
    qreal distance = std::numeric_limits<qreal>::max();
    for (const auto &marker : mMarkers) {
      const auto area = sourceRect(marker.first, marker.count);
      const qreal y = event->position().y();
      const qreal next = y < area.top() ? area.top() - y : y > area.bottom() ? y - area.bottom() : 0;
      if (next < distance) { nearest = marker.block; distance = next; }
    }
    if (nearest >= 0) mJump(nearest);
  }
private:
  std::function<void(int)> mJump;
  QList<Marker> mMarkers;
  QRect mTrack;
  int mLines = 1, mFirst = 0, mLast = 0;
};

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
void changedWords(const QString &before, const QString &after, int oldRow,
                   int newRow,
                   QList<Range> &removed, QList<Range> &added) {
  const auto old = tokens(before), next = tokens(after);
  int n = old.size(), m = next.size();
  if (qint64(n + 1) * (m + 1) > 40000) {
    int prefix = 0, suffix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
           before[before.size() - suffix - 1] == after[after.size() - suffix - 1]) ++suffix;
    if (before.size() > prefix + suffix)
      removed << Range{oldRow, prefix, int(before.size()) - prefix - suffix};
    if (after.size() > prefix + suffix)
      added << Range{newRow, prefix, int(after.size()) - prefix - suffix};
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
      removed << Range{oldRow, old[i].start, int(old[i].text.size())};
      ++i;
    } else {
      added << Range{newRow, next[j].start, int(next[j].text.size())};
      ++j;
    }
  }
}
} // namespace

namespace {
class ConnectionsWidget : public QWidget {
public:
  ConnectionsWidget(QWidget *parent, std::function<void(QPainter &, const QRect &)> paint)
      : QWidget(parent), mPaint(std::move(paint)) {
    setObjectName("DiffConnections");
    setFixedWidth(44);
    setCursor(Qt::ArrowCursor);
  }
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    mPaint(painter, rect());
  }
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
  mConnections = new ConnectionsWidget(this, [this](QPainter &painter, const QRect &rect) {
    paintConnections(painter, rect);
  });
  mOld = new DiffEditor(this);
  mNew = new DiffEditor(this);
  mRightPane = new QStackedWidget(this);
  mRightPane->setMinimumWidth(0);
  mRightPane->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
  mWorkingEditor = new TextEditor(mRightPane);
  mWorkingEditor->setObjectName("DiffWorkingEditor");
  mWorkingEditor->setStatusDiff(false);
  mWorkingEditor->setMarginWidthN(TextEditor::LineNumber, 42);
  mRightPane->addWidget(mNew);
  mRightPane->addWidget(mWorkingEditor);
  for (auto edit : {mOld, mNew}) {
    edit->setMinimumWidth(0);
    edit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
  }
  mNew->setOuterEdge(Qt::RightEdge);
  mOld->setObjectName("DiffOld");
  mNew->setObjectName("DiffNew");
  for (int side = 0; side < 2; ++side) {
    mOverviews[side] = new DiffOverview(this, [this](int block) { jumpToChange(block); });
    mOverviews[side]->setObjectName(side ? "DiffOverviewNew" : "DiffOverviewOld");
    mOverviews[side]->setAccessibleName(side ? tr("After changes overview") : tr("Before changes overview"));
  }
  for (auto edit : {mOld, mNew}) {
    connect(edit, &DiffEditor::foldActivated, this, &SideBySideDiff::toggleFold);
    connect(edit, &QPlainTextEdit::updateRequest, this, [this] {
      mConnections->update();
      updateRevertButtons();
      updateOverviews();
    });
  }
  for (auto orientation : {Qt::Vertical, Qt::Horizontal}) {
    auto oldBar = orientation == Qt::Vertical ? mOld->verticalScrollBar() : mOld->horizontalScrollBar();
    auto newBar = orientation == Qt::Vertical ? mNew->verticalScrollBar() : mNew->horizontalScrollBar();
    if (orientation == Qt::Vertical) {
      connect(oldBar, &QScrollBar::valueChanged, this, [this] { synchronizeScroll(0); });
      connect(newBar, &QScrollBar::valueChanged, this, [this] { synchronizeScroll(1); });
    } else {
      connect(oldBar, &QScrollBar::valueChanged, newBar, &QScrollBar::setValue);
      connect(newBar, &QScrollBar::valueChanged, oldBar, &QScrollBar::setValue);
    }
  }
  auto comparison = new QHBoxLayout;
  comparison->setContentsMargins(0, 0, 0, 0);
  comparison->setSpacing(0);
  comparison->addWidget(mOverviews[0]);
  comparison->addWidget(mOld, 1);
  comparison->addWidget(mConnections);
  comparison->addWidget(mRightPane, 1);
  comparison->addWidget(mOverviews[1]);
  layout->addLayout(comparison, 1);
}

void SideBySideDiff::beginWorkingEdit(const QString &path, const QString &text) {
  mEditingWorking = true;
  const int context = mContextLines;
  mContextLines = -1;
  render();
  mContextLines = context;
  mWorkingEditor->setReadOnly(false);
  mWorkingEditor->load(path, text);
  int firstEol = 0;
  while (firstEol < text.size() && text[firstEol] != QLatin1Char('\r') &&
         text[firstEol] != QLatin1Char('\n')) ++firstEol;
  mWorkingEditor->setEOLMode(firstEol < text.size() && text[firstEol] == QLatin1Char('\r')
      ? (text.mid(firstEol, 2) == QStringLiteral("\r\n") ? SC_EOL_CRLF : SC_EOL_CR)
      : SC_EOL_LF);
  mRightPane->setCurrentWidget(mWorkingEditor);
  mOverviews[0]->hide();
  mOverviews[1]->hide();
  updateRevertButtons();
  mConnections->update();
  mWorkingEditor->QWidget::setFocus();
}

void SideBySideDiff::endWorkingEdit() {
  mEditingWorking = false;
  mRightPane->setCurrentWidget(mNew);
  mOverviews[0]->show();
  mOverviews[1]->show();
  render();
}

SideBySideDiff::~SideBySideDiff() {
  // QWidget closes its window and changes child focus after derived members
  // have been destroyed. Stop updateRequest/scroll callbacks before that.
  for (auto child : findChildren<QObject *>())
    QObject::disconnect(child, nullptr, this, nullptr);
}

void SideBySideDiff::setRevertEnabled(bool enabled) {
  mRevertEnabled = enabled;
  updateRevertButtons();
}

void SideBySideDiff::setBlockTransfer(BlockTransfer mode, bool enabled,
                                     const QString &disabledReason) {
  mTransferMode = mode;
  mTransferEnabled = enabled;
  mTransferDisabledReason = disabledReason;
  updateRevertButtons();
}

void SideBySideDiff::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  QTimer::singleShot(0, this, [this] { updateRevertButtons(); updateOverviews(); });
}

void SideBySideDiff::updateRevertButtons() {
  if (mEditingWorking) {
    for (auto button : mRevertButtons) button->hide();
    for (auto button : mTransferButtons) button->hide();
    return;
  }
  // Allocate only viewport controls, not a widget for every change in a large
  // file. Reuse them while scrolling; each button keeps its current block ID.
  const auto position = [this](QToolButton *button, int x, qreal top, qreal bottom) {
    // Center in the visible part of the target span, including zero-height
    // boundaries; a long block must retain a reachable action when scrolled.
    const qreal first = qBound(qreal(0), qMin(top, bottom), qreal(mConnections->height()));
    const qreal last = qBound(qreal(0), qMax(top, bottom), qreal(mConnections->height()));
    const int y = qBound(0, qRound((first + last - button->height()) / 2),
                         qMax(0, mConnections->height() - button->height()));
    button->move(x, y);
  };
  int transfers = 0;
  if (mTransferMode != NoTransfer && !mSyncingScroll) {
    for (int i = 0; i < mBlocks.size(); ++i) {
      const auto &block = mBlocks[i];
      const bool stage = mTransferMode == StageToIndex;
      const int side = stage ? 0 : 1;
      const int count = stage ? block.oldCount : block.newCount;
      auto target = stage ? mOld : mNew;
      const int row = displayRowAt(side, block.row);
      const qreal top = target->rowY(row) + target->viewport()->y();
      const qreal bottom = target->rowY(row + count) + target->viewport()->y();
      if (bottom < 0 || top > mConnections->height() - 18) continue;
      if (transfers == mTransferButtons.size()) {
        auto button = new QToolButton(mConnections);
        button->setAutoRaise(true);
        button->setFixedSize(18, 18);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QToolButton::clicked, this, [this, button] {
          emit transferBlockRequested(button->property("changeBlock").toInt());
        });
        mTransferButtons << button;
      }
      auto button = mTransferButtons[transfers++];
      button->setObjectName(stage ? "StageDiffBlock" : "UnstageDiffBlock");
      const bool hasSource = stage ? block.newCount > 0 : block.oldCount > 0;
      button->setText(hasSource ? QString() : QString::fromUtf8("×"));
      button->setIcon(hasSource ? Icons::get(stage ? "chevron-left" : "chevron-right") : QIcon());
      button->setIconSize(QSize(16, 16));
      const auto description = stage
          ? (block.newCount ? tr("Stage this block: copy Working Tree changes into Index")
                            : tr("Stage removal: remove these lines from Index to match Working Tree"))
          : (block.oldCount ? tr("Unstage this block: restore Index from HEAD")
                            : tr("Unstage addition: remove these added lines from Index"));
      button->setAccessibleName(description);
      button->setToolTip(mTransferEnabled ? description : description + "\n" + mTransferDisabledReason);
      button->setEnabled(mTransferEnabled);
      button->setProperty("changeBlock", i);
      position(button, stage ? 2 : mConnections->width() - 19, top, bottom);
      button->show();
    }
  }
  for (int i = transfers; i < mTransferButtons.size(); ++i) mTransferButtons[i]->hide();
  int used = 0;
  if (mRevertEnabled && !mSyncingScroll) {
    for (int i = 0; i < mBlocks.size(); ++i) {
      const auto &block = mBlocks[i];
      const int row = displayRowAt(1, block.row);
      const qreal top = mNew->rowY(row) + mNew->viewport()->y();
      const qreal bottom = mNew->rowY(row + block.newCount) + mNew->viewport()->y();
      if (bottom < 0 || top > mConnections->height() - 18) continue;
      if (used == mRevertButtons.size()) {
        auto button = new QToolButton(mConnections);
        button->setObjectName("RevertDiffBlock");
        button->setAutoRaise(true);
        button->setFixedSize(18, 18);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QToolButton::clicked, this, [this, button] {
          emit revertBlockRequested(button->property("changeBlock").toInt());
        });
        mRevertButtons << button;
      }
      auto button = mRevertButtons[used++];
      button->setText(block.oldCount ? QString() : QString::fromUtf8("×"));
      button->setIcon(block.oldCount ? Icons::get("chevron-right") : QIcon());
      button->setIconSize(QSize(16, 16));
      const auto description = block.oldCount
          ? tr("Discard this block: restore Working Tree from Index")
          : tr("Discard insertion: remove these added lines from Working Tree");
      button->setToolTip(description);
      button->setAccessibleName(description);
      button->setProperty("changeBlock", i);
      position(button, mConnections->width() - 19, top, bottom);
      button->show();
    }
  }
  for (int i = used; i < mRevertButtons.size(); ++i) mRevertButtons[i]->hide();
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
            if (kind == '<' || kind == '>' || kind == '=') { ++l; continue; }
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
  } else if (!mBlocks.isEmpty()) navigateChange();
}

void SideBySideDiff::render() {
  QScopedValueRollback scrollGuard(mSyncingScroll, true);
  mFolds.clear();
  mColorSpans.clear();
  // A replacement can include extra inserted/deleted rows. Match the source
  // backgrounds without splitting the logical block used for navigation/revert.
  for (const auto &block : mBlocks) {
    const int paired = qMin(block.oldCount, block.newCount);
    if (paired) mColorSpans << Change{block.row, paired, paired};
    if (block.oldCount > paired)
      mColorSpans << Change{block.row + paired, block.oldCount - paired, 0};
    if (block.newCount > paired)
      mColorSpans << Change{block.row + paired, 0, block.newCount - paired};
  }
  for (int side = 0; side < 2; ++side) {
    mChanges[side].clear();
    mFoldRows[side].clear();
    mVisibleRows[side] = QList<int>(mRows.size(), -1);
    mBoundaryRows[side] = QList<int>(mRows.size(), -1);
    mSourceBoundaries[side] = QList<int>(mRows.size() + 1, 0);
    int source = 0;
    for (int row = 0; row < mRows.size(); ++row) {
      const int number = side ? mRows[row].newNumber : mRows[row].oldNumber;
      if (number > 0) source = number - 1;
      mSourceBoundaries[side][row] = source;
      if (number > 0) ++source;
      mSourceBoundaries[side][row + 1] = source;
    }
    QList<DiffOverview::Marker> markers;
    for (int block = 0; block < mBlocks.size(); ++block) {
      const auto &change = mBlocks[block];
      markers << DiffOverview::Marker{mSourceBoundaries[side][change.row],
          side ? change.newCount : change.oldCount, block,
          !change.oldCount ? 1 : !change.newCount ? -1 : 0};
    }
    mOverviews[side]->setMarkers(source, std::move(markers));
  }
  QList<bool> visible(mRows.size(), mContextLines < 0 || mBlocks.isEmpty());
  if (mContextLines >= 0) {
    for (const auto &block : mBlocks) {
      const int end = block.row + qMax(block.oldCount, block.newCount);
      for (int i = qMax(0, block.row - mContextLines); i < qMin(int(mRows.size()), end + mContextLines); ++i)
        visible[i] = true;
    }
  }
  QStringList text[2];
  QList<DiffEditor::Line> lines[2];
  QList<Range> removedWords, addedWords;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  const QColor red(dark ? "#63343c" : "#ffebed"), green(dark ? "#234d38" : "#eaffea");
  const QColor amber(dark ? "#554a28" : "#fff4d8"), foldColor(dark ? "#292d32" : "#f1f3f5");
  struct Background { int row; QColor color; };
  QList<Background> backgrounds[2];
  auto append = [&](int i) {
    const auto &row = mRows[i];
    const int oldRow = text[0].size(), newRow = text[1].size();
    const bool both = row.oldNumber > 0 && row.newNumber > 0;
    for (int side = 0; side < 2; ++side) {
      mBoundaryRows[side][i] = text[side].size();
      const int number = side ? row.newNumber : row.oldNumber;
      if (!number) { mVisibleRows[side][i] = -2; continue; }
      const int displayed = text[side].size();
      mVisibleRows[side][i] = displayed;
      text[side] << (side ? row.newText : row.oldText);
      lines[side] << DiffEditor::Line{number, side ? row.newOffset : row.oldOffset, -1};
      if (row.changed)
        backgrounds[side] << Background{displayed, both ? amber : side ? green : red};
    }
    if (row.changed && mHighlightWords && both)
      changedWords(row.oldText, row.newText, oldRow, newRow, removedWords, addedWords);
  };
  for (int i = 0; i < mRows.size();) {
    if (visible[i]) { append(i++); continue; }
    const int start = i;
    while (i < mRows.size() && !visible[i]) ++i;
    mFolds << qMakePair(start, i);
    const bool expanded = mExpanded.contains(start);
    const auto label = expanded ? tr("▴ Collapse %1 unchanged lines").arg(i - start)
                                : tr("⋯ %1 lines hidden — click to expand").arg(i - start);
    for (int side = 0; side < 2; ++side) {
      const int displayed = text[side].size();
      mFoldRows[side].insert(displayed, start);
      for (int row = start; row < i; ++row) mBoundaryRows[side][row] = displayed;
      backgrounds[side] << Background{displayed, foldColor};
      text[side] << label;
      lines[side] << DiffEditor::Line{0, -1, start};
    }
    if (expanded) for (int row = start; row < i; ++row) append(row);
  }
  for (const auto &block : mBlocks)
    for (int side = 0; side < 2; ++side) mChanges[side] << mBoundaryRows[side][block.row];
  mOld->setContent(mOldPath, mOldSource, text[0], lines[0]);
  mNew->setContent(mNewPath, mNewSource, text[1], lines[1]);
  auto selections = [](DiffEditor *editor, const QList<Background> &backgrounds,
                       const QList<Range> &words, const QColor &wordColor) {
    QList<QTextEdit::ExtraSelection> result;
    for (const auto &background : backgrounds) {
      QTextEdit::ExtraSelection selection;
      selection.cursor = QTextCursor(editor->document()->findBlockByNumber(background.row));
      selection.format.setBackground(background.color);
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
  selections(mOld, backgrounds[0], removedWords, QColor(dark ? "#a24a56" : "#ffabb5"));
  selections(mNew, backgrounds[1], addedWords, QColor(dark ? "#34764d" : "#9be49b"));
  QList<DiffEditor::Border> borders[2];
  for (const auto &block : mColorSpans) {
    const QColor color(block.oldCount == 0 ? "#70c879" : block.newCount == 0 ? "#e5959c" : "#d5b668");
    borders[0] << DiffEditor::Border{displayRowAt(0, block.row), block.oldCount, color};
    borders[1] << DiffEditor::Border{displayRowAt(1, block.row), block.newCount, color};
  }
  mOld->setChangeBorders(borders[0]);
  mNew->setChangeBorders(borders[1]);
  mConnections->update();
  QTimer::singleShot(0, this, [this] { updateRevertButtons(); updateOverviews(); });
}

int SideBySideDiff::fullRowAt(int side, int displayedRow) const {
  const int row = mVisibleRows[side].indexOf(displayedRow);
  return row >= 0 ? row : mFoldRows[side].value(displayedRow, 0);
}

int SideBySideDiff::displayRowAt(int side, int fullRow) const {
  if (fullRow < 0 || fullRow >= mBoundaryRows[side].size()) return 0;
  return qMax(0, mBoundaryRows[side][fullRow]);
}

void SideBySideDiff::synchronizeScroll(int side) {
  if (mEditingWorking || mSyncingScroll || mRows.isEmpty()) return;
  QScopedValueRollback guard(mSyncingScroll, true);
  DiffEditor *editors[] = {mOld, mNew};
  const int top = editors[side]->firstVisibleRow();
  const int fullRow = fullRowAt(side, top);
  int target = displayRowAt(1 - side, fullRow);
  if (mFoldRows[side].contains(top))
    target = mFoldRows[1 - side].key(mFoldRows[side].value(top), target);
  editors[1 - side]->verticalScrollBar()->setValue(target);
  QTimer::singleShot(0, this, [this] { updateRevertButtons(); updateOverviews(); });
}

void SideBySideDiff::updateOverviews() {
  DiffEditor *editors[] = {mOld, mNew};
  for (int side = 0; side < 2; ++side) {
    if (!mOverviews[side]) continue;
    auto editor = editors[side];
    const int first = fullRowAt(side, editor->firstVisibleRow());
    const int displayedLast = editor->cursorForPosition(QPoint(0, editor->viewport()->height() - 1)).blockNumber();
    int last = fullRowAt(side, displayedLast) + 1;
    if (mFoldRows[side].contains(displayedLast)) {
      const int start = mFoldRows[side].value(displayedLast);
      if (!mExpanded.contains(start))
        for (const auto &fold : mFolds)
          if (fold.first == start) { last = fold.second; break; }
    }
    const auto &boundaries = mSourceBoundaries[side];
    mOverviews[side]->setVisibleSource(editor->viewport()->geometry(), boundaries.value(first),
        boundaries.value(qMin(last, int(boundaries.size()) - 1)));
  }
}

void SideBySideDiff::toggleFold(int id) {
  const int oldTop = fullRowAt(0, mOld->firstVisibleRow());
  const int newTop = fullRowAt(1, mNew->firstVisibleRow());
  if (mExpanded.contains(id)) mExpanded.remove(id);
  else mExpanded.insert(id);
  render();
  QScopedValueRollback guard(mSyncingScroll, true);
  mOld->verticalScrollBar()->setValue(displayRowAt(0, oldTop));
  mNew->verticalScrollBar()->setValue(displayRowAt(1, newTop));
}

void SideBySideDiff::paintConnections(QPainter &painter, const QRect &rect) {
  if (mEditingWorking) { painter.fillRect(rect, palette().color(QPalette::Window)); return; }
  painter.fillRect(rect, palette().color(QPalette::Window));
  painter.setRenderHint(QPainter::Antialiasing);
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (const auto &block : mColorSpans) {
    const int oldRow = displayRowAt(0, block.row), newRow = displayRowAt(1, block.row);
    const qreal leftTop = mOld->rowY(oldRow) + mOld->viewport()->y();
    const qreal rightTop = mNew->rowY(newRow) + mNew->viewport()->y();
    const qreal leftBottom = mOld->rowY(oldRow + block.oldCount) + mOld->viewport()->y();
    const qreal rightBottom = mNew->rowY(newRow + block.newCount) + mNew->viewport()->y();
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
  mOldSource.clear();
  mNewSource.clear();
  mExpanded.clear();
  mCurrentChange = -1;
  mRevertEnabled = false;
  mTransferMode = NoTransfer;
  render();
  mTitle->setText(message);
  mNew->setPlainText(message);
}

void SideBySideDiff::navigateChange(bool previous) {
  if (mEditingWorking) return;
  if (mBlocks.isEmpty()) return;
  const int next = mCurrentChange < 0 ? (previous ? mBlocks.size() - 1 : 0)
      : (mCurrentChange + (previous ? -1 : 1) + mBlocks.size()) % mBlocks.size();
  jumpToChange(next);
}

void SideBySideDiff::jumpToChange(int block) {
  if (block < 0 || block >= mBlocks.size()) return;
  QScopedValueRollback guard(mSyncingScroll, true);
  mCurrentChange = block;
  DiffEditor *editors[] = {mOld, mNew};
  for (int side = 0; side < 2; ++side) {
    const int row = qMin(mChanges[side][mCurrentChange], editors[side]->blockCount() - 1);
    editors[side]->setTextCursor(QTextCursor(editors[side]->document()->findBlockByNumber(row)));
    editors[side]->centerCursor();
  }
  QTimer::singleShot(0, this, [this] { updateRevertButtons(); updateOverviews(); });
}

void SideBySideDiff::find(const QString &text, bool previous) {
  if (mEditingWorking) {
    mWorkingEditor->find(text, !previous);
    mWorkingEditor->QWidget::setFocus();
    return;
  }
  if (text.isEmpty() || mRows.isEmpty()) return;
  auto first = mOld->hasFocus() ? mOld : mNew;
  auto other = first == mOld ? mNew : mOld;
  for (auto editor : {first, other}) {
    const int side = editor == mOld ? 0 : 1;
    const auto current = editor->textCursor();
    auto endpoint = current;
    endpoint.setPosition(previous ? current.selectionStart() : current.selectionEnd());
    const int displayedRow = endpoint.blockNumber();
    int start = mVisibleRows[side].indexOf(displayedRow);
    int column = endpoint.positionInBlock() - (previous ? 1 : 0);
    if (start < 0) {
      // A fold control stands for hidden source, not for its label's columns.
      start = mFoldRows[side].value(displayedRow, 0);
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
      if (mVisibleRows[side][row] == -1) {
        for (const auto &fold : mFolds)
          if (row >= fold.first && row < fold.second) { mExpanded.insert(fold.first); break; }
        render();
      }
      auto cursor = QTextCursor(editor->document()->findBlockByNumber(mVisibleRows[side][row]));
      cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, match);
      cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, text.size());
      editor->setTextCursor(cursor);
      editor->centerCursor();
      editor->setFocus();
      return;
    }
  }
}
