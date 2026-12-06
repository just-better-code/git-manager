// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/NativeReplay.h"
#include <QDialog>
#include <QFutureWatcher>
namespace git { class Repository; }
class QTreeWidget;
class QComboBox;
class QCheckBox;
class QLabel;
class QPushButton;
class QPlainTextEdit;
class NativeReplayDialog : public QDialog {
  Q_OBJECT
public:
  NativeReplayDialog(const git::Repository &repo, bool reverting, const QStringList &ids, QWidget *parent = nullptr);
  ~NativeReplayDialog() override;
  void requestAction(git::NativeReplay::Action action);
  void setSelection(bool reverting, const QStringList &ids);
  bool isBusy() const { return mBusy; }
  void reject() override;
signals:
  void repositoryChanged();
private:
  void reload();
  void execute(bool starting, git::NativeReplay::Action action = git::NativeReplay::Continue);
  void updateControls();
  void move(int direction);
  QString mRoot;
  bool mReverting, mBusy = false;
  QStringList mIds;
  git::NativeReplayState mState;
  QFutureWatcher<git::NativeReplayResult> mWatcher;
  QTreeWidget *mTree;
  QComboBox *mMainline;
  QCheckBox *mNoCommit;
  QLabel *mStatus;
  QPlainTextEdit *mOutput;
  QPushButton *mStart, *mContinue, *mAbort, *mSkip, *mKeep, *mReload, *mUp, *mDown;
};
