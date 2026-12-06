// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/ConflictSolverState.h"
#include "ConflictComparison.h"
#include <QDialog>
#include <QTimer>
class TextEditor;
class QLabel;
class QPushButton;
class QComboBox;
class QCheckBox;
class QGridLayout;
class QSplitter;
class DiffConnections;
class ConflictSolverDialog : public QDialog {
  Q_OBJECT
public:
  ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent = nullptr);
  ~ConflictSolverDialog() override;
  void reject() override;
signals:
  void resolved();
  void workingSaved();
private:
  void use(const git::ConflictVersion &version);
  void save();
  bool saveWorking();
  void rebuildBlocks(bool immediate = true);
  void rebuildComparisons();
  void selectBlock(int index, bool navigate = true);
  void takeBlock(int side);
  void takeSpan(int side, int index);
  void replaceRange(int start, int length, const QByteArray &bytes);
  void navigateConflict(bool previous);
  void navigateChange(bool previous);
  void selectChange(int index);
  void updateNavigation();
  void updateLayout();
  void markChanges();
  void paintConnections(int side, QPainter &painter, const QRect &rect);
  void updateGutters();
  qreal boundaryY(int editor, int line, const DiffConnections *gutter) const;
  TextEditor *editor(int side) const;
  void observeScroll(int side);
  void synchronizeScroll(int side);
  void navigateTo(int start, int length);
  void scheduleLayoutSync();
  QByteArray draftBytes() const;
  bool dirty() const;
  struct Change {
    int line, count, conflict = -1;
    int left = -1, right = -1;
  };
  git::Repository mRepo;
  git::ConflictSolverSnapshot mSnapshot;
  git::ConflictVersion mResult;
  TextEditor *mEditor = nullptr;
  QLabel *mStatus = nullptr;
  QPushButton *mSave = nullptr;
  QPushButton *mSaveWorking = nullptr;
  QComboBox *mBlocks = nullptr;
  TextEditor *mAlternatives[3] = {};
  QPushButton *mTake[4] = {};
  QPushButton *mPrevious = nullptr, *mNext = nullptr;
  QPushButton *mPreviousChange = nullptr, *mNextChange = nullptr;
  QLabel *mChangeStatus = nullptr;
  QComboBox *mLayoutMode = nullptr;
  QCheckBox *mShowBase = nullptr, *mLinkScroll = nullptr;
  QWidget *mWorkspace = nullptr, *mBasePane = nullptr;
  QGridLayout *mGrid = nullptr;
  QSplitter *mSplitter = nullptr;
  QLabel *mLabels[4] = {};
  DiffConnections *mConnections[2] = {};
  QList<QPushButton *> mGutterButtons[2];
  conflict::Comparison mComparisons[3];
  bool mComparable[3] = {};
  QVector<Change> mChanges;
  QTimer mComparisonTimer;
  int mObservedTop[4] = {-1, -1, -1, -1};
  int mScrollAnchor = 3;
  int mCurrentChange = -1;
  bool mSyncing = false, mRelayoutPending = false, mComparisonDirty = true;
  QVector<git::ConflictBlock> mConflicts;
  int mActive = -1;
  bool mApplying = false;
  bool mEditable = false, mReady = false;
protected:
  void resizeEvent(QResizeEvent *event) override;
  void showEvent(QShowEvent *event) override;
};
