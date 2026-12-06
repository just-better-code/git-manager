// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/InteractiveRebase.h"
#include "git/RewordCommit.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QStringList>
namespace git { class Repository; }
class QTreeWidget;
class QComboBox;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QCheckBox;
class QCloseEvent;
class QLineEdit;
class InteractiveRebaseDialog : public QDialog {
  Q_OBJECT
public:
  InteractiveRebaseDialog(const git::Repository &repo, const QString &oldest = {}, QWidget *parent = nullptr, bool messageOnly = false);
  ~InteractiveRebaseDialog() override;
  void resumeWhenReady(git::InteractiveRebase::Action action, const QString &message = {});
  void prepareAction(const QString &action, const QStringList &commits = {});
  bool isWriting() const { return mWriting; }
signals:
  void repositoryChanged();
protected:
  void reject() override;
  void closeEvent(QCloseEvent *event) override;
private:
  void reload();
  void complete();
  void completeReword();
  void selectRow();
  void updateControls();
  void moveRow(int direction);
  void applyPreset();
  void start();
  void resume(git::InteractiveRebase::Action action, const QString &message = {});
  QString mWorkdir, mOldest;
  git::InteractiveRebasePlan mPlan;
  git::InteractiveRebaseState mState;
  QFutureWatcher<git::InteractiveRebaseResult> mWatcher;
  QFutureWatcher<git::RewordCommitResult> mRewordWatcher;
  git::RewordCommitSnapshot mReword;
  QTreeWidget *mTree;
  QComboBox *mAction;
  QPlainTextEdit *mMessage, *mOutput;
  QWidget *mAuthorBox;
  QLineEdit *mAuthorName, *mAuthorEmail, *mAuthorDate;
  QLineEdit *mOnto, *mBase;
  QWidget *mTargets;
  QLabel *mStatus, *mHint;
  QPushButton *mStart, *mReload, *mUp, *mDown, *mContinue, *mSkip, *mAbort, *mAmend;
  QPushButton *mStep, *mAnyway, *mRestoreSplit;
  QPushButton *mStashStart, *mRestoreChanges, *mKeepStash;
  QCheckBox *mFlatten, *mPublished, *mSignatures;
  bool mMessageOnly = false;
  bool mBusy = false, mWriting = false, mApplying = false;
  bool mQueued = false;
  git::InteractiveRebase::Action mQueuedAction = git::InteractiveRebase::Continue;
  QString mQueuedMessage;
  QString mPreset;
  QStringList mPresetIds;
  bool mPresetApplied = false;
};
