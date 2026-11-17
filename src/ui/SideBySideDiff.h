// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef GIT_MANAGER_SIDEBYSIDEDIFF_H
#define GIT_MANAGER_SIDEBYSIDEDIFF_H
#include "git/Patch.h"
#include <QWidget>
#include <QSet>
#include <QHash>
class DiffEditor;
class QLabel;
class QPainter;
class QToolButton;
class DiffOverview;

class SideBySideDiff : public QWidget {
  Q_OBJECT
public:
  explicit SideBySideDiff(QWidget *parent = nullptr);
  ~SideBySideDiff() override;
  void setTitleVisible(bool visible);
  // A nonempty identity denotes the same selected file and comparison sources.
  // Refreshes retain source positions; explicit navigation uses a new identity.
  void setPatch(const git::Patch &patch, const QString &identity = QString());
  void setMessage(const QString &message);
  void setRevertEnabled(bool enabled);
  enum BlockTransfer { NoTransfer, StageToIndex, UnstageFromIndex };
  void setBlockTransfer(BlockTransfer mode, bool enabled = true,
                        const QString &disabledReason = QString());
  void setHighlightWords(bool enabled) { mHighlightWords = enabled; }
  void setContextLines(int lines) { mContextLines = lines; }
  void navigateChange(bool previous = false);
  void find(const QString &text, bool previous = false);
  int changeCount() const { return mBlocks.size(); }
signals:
  void revertBlockRequested(int block);
  void transferBlockRequested(int block);
protected:
  void resizeEvent(QResizeEvent *event) override;
private:
  struct Row {
    QString oldText, newText;
    int oldNumber = 0, newNumber = 0;
    int oldOffset = -1, newOffset = -1;
    bool changed = false;
  };
  struct Change { int row, oldCount, newCount; };
  void render();
  void toggleFold(int id);
  void paintConnections(QPainter &painter, const QRect &rect);
  void updateRevertButtons();
  void synchronizeScroll(int side);
  void jumpToChange(int block);
  void updateOverviews();
  int fullRowAt(int side, int displayedRow) const;
  int displayRowAt(int side, int fullRow) const;
  struct SourcePosition { int line = 0, column = 0; };
  struct Viewport {
    SourcePosition top[2], cursor[2], anchor[2];
    int horizontal[2]{};
    int currentChange = -1;
    QSet<int> expanded;
  };
  Viewport viewport() const;
  void restoreViewport(const Viewport &state);
  SourcePosition sourcePosition(int side, int row, int column = 0) const;
  int sourceRow(int side, int line) const;
  QLabel *mTitle;
  DiffEditor *mOld;
  DiffEditor *mNew;
  QWidget *mConnections = nullptr;
  DiffOverview *mOverviews[2]{};
  QList<QToolButton *> mRevertButtons;
  QList<QToolButton *> mTransferButtons;
  BlockTransfer mTransferMode = NoTransfer;
  bool mTransferEnabled = false;
  QString mTransferDisabledReason;
  bool mRevertEnabled = false;
  QList<Row> mRows;
  QList<Change> mBlocks;
  QList<Change> mColorSpans;
  QList<int> mVisibleRows[2];
  QList<int> mBoundaryRows[2];
  QList<int> mSourceBoundaries[2];
  QList<QPair<int, int>> mFolds;
  QHash<int, int> mFoldRows[2];
  QSet<int> mExpanded;
  QString mOldSource, mNewSource, mOldPath, mNewPath;
  QString mComparisonIdentity;
  quint64 mRenderGeneration = 0;
  QList<int> mChanges[2];
  int mCurrentChange = -1;
  int mContextLines = -1;
  bool mHighlightWords = true;
  bool mSyncingScroll = false;
};
#endif
