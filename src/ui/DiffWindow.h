// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/IndexEditorState.h"
#include "git/Patch.h"
#include "git/Repository.h"
#include "DiffConnections.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QTimer>

class TextEditor;
class SideBySideDiff;
class QComboBox;
class QLabel;
class QPushButton;
class QCheckBox;
class QStackedWidget;

class DiffWindow : public QDialog {
  Q_OBJECT
public:
  enum Comparison { HeadIndex, IndexWorking, HeadWorking };
  DiffWindow(const git::Repository &repo, const QString &path,
             const QString &baselinePath, const git::Patch &patch,
             bool status, bool staged, QWidget *parent = nullptr);
  ~DiffWindow() override;
  void reject() override;
signals:
  void fileSaved();
protected:
  void closeEvent(QCloseEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;
private:
  struct Loaded {
    git::IndexEditorResult state;
    QByteArray head, index;
  };
  bool dirty() const;
  bool allowDiscard();
  void reload();
  void save();
  void present();
  void rebuildDiff();
  void paintConnections(QPainter &painter, const QRect &rect);
  qreal boundaryY(int side, int line) const;
  void navigate(bool previous);
  void synchronizeScroll(int side);
  void observeNativeScroll(int side);
  void scheduleScrollSynchronization();
  void updateControls();
  bool decode(const QByteArray &bytes, QString &text) const;
  git::Repository mRepo;
  QString mPath, mBaselinePath;
  git::IndexEditorSnapshot mSnapshot;
  QByteArray mHead, mIndex;
  QFutureWatcher<Loaded> mLoadWatcher;
  QFutureWatcher<git::IndexEditorResult> mSaveWatcher;
  QTimer mDiffTimer;
  TextEditor *mEditors[2];
  QLabel *mLabels[2], *mStatus, *mPosition;
  QPushButton *mSave, *mReload, *mPrevious, *mNext;
  QComboBox *mComparison;
  QCheckBox *mLink;
  QStackedWidget *mSurface;
  SideBySideDiff *mReadOnly;
  DiffConnections *mConnections;
  struct ColorSpan {
    int oldStart, oldCount, newStart, newCount;
    DiffConnections::Kind kind;
  };
  QList<ColorSpan> mColorSpans;
  QList<git::IndexEditorState::Block> mBlocks;
  int mMode = IndexWorking, mCurrent = -1, mScrollAnchor = 1;
  int mObservedTop[2]{-1, -1};
  bool mRelayoutPending = false;
  bool mBusy = false, mReady = false, mApplying = false, mSyncing = false;
};
