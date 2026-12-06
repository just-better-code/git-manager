// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef GIT_MANAGER_GITFLOWDIALOG_H
#define GIT_MANAGER_GITFLOWDIALOG_H
#include "git/GitFlow.h"
#include <QDialog>
#include <QHash>
class RepoView;
class QComboBox;
class QLineEdit;
class QCheckBox;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QTabWidget;
class QToolButton;
class QFormLayout;
class QRadioButton;
class QStringListModel;

class GitFlowDialog : public QDialog {
  Q_OBJECT
public:
  explicit GitFlowDialog(RepoView *view);
  ~GitFlowDialog() override;
  void selectOperation(const QString &topic, const QString &operation,
                       const QString &name = QString());
  void selectConfiguration();
  void selectRecovery(bool abort = false);
  void reject() override;
private:
  void reload();
  void updateNames();
  void refreshNames(const QString &requestedName = QString());
  void execute();
  void launch(const QStringList &args);
  void updatePresentation();
  void updateConfiguration();
  QString parentBranch() const;
  RepoView *mView;
  git::GitFlow mFlow;
  QWidget *mControls;
  QFormLayout *mConfigForm;
  QHash<QWidget *, QLabel *> mOperationLabels;
  QLabel *mHeading, *mSummary;
  QTabWidget *mPages;
  QComboBox *mPreset;
  QLineEdit *mMain;
  QLineEdit *mDevelop;
  QLineEdit *mFeaturePrefix;
  QLineEdit *mReleasePrefix;
  QLineEdit *mHotfixPrefix;
  QLineEdit *mSupportPrefix;
  QLineEdit *mTagPrefix;
  QComboBox *mRemote;
  QPushButton *mInitialize;
  QComboBox *mTopic;
  QComboBox *mOperation;
  QComboBox *mName;
  QStringListModel *mNameModel;
  QLineEdit *mStartName;
  QWidget *mStartNameRow;
  QComboBox *mStartPoint;
  QComboBox *mStartFetch;
  QLabel *mTrackHint;
  QCheckBox *mKeep;
  QCheckBox *mRebase;
  QRadioButton *mIntegrateMerge, *mIntegrateRebase;
  QWidget *mIntegrateStrategy;
  QRadioButton *mFinishMerge, *mFinishSquash, *mFinishRebase;
  QWidget *mFinishStrategies;
  QCheckBox *mFetch, *mDeleteRemote, *mDeleteLocal;
  QPlainTextEdit *mCommitMessage;
  QLineEdit *mMessage;
  QComboBox *mFinishStrategy, *mFastForward, *mCreateTag, *mSignTag, *mPreserveMerges;
  QLineEdit *mTagName, *mSigningKey, *mSquashMessage, *mMergeMessage, *mUpdateMessage;
  QCheckBox *mKeepWorktree, *mSkipHooks;
  QToolButton *mAdvancedFinish;
  QWidget *mFinishOptions;
  QPushButton *mRun;
  QLabel *mStatus;
  QPlainTextEdit *mOutput;
  QToolButton *mShowOutput;
  QWidget *mRecoveryBox;
  QLabel *mRecoveryStatus;
  QPushButton *mContinue;
  QPushButton *mAbort;
  QString mPreviousTopic, mPreviousOperation;
  QString mFixedName, mDefaultMessage;
  QMetaObject::Connection mReferenceUpdates;
  bool mRefreshingNames = false;
  bool mConfiguration = false;
};
#endif
