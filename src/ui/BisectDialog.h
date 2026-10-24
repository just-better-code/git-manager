// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/BisectWorkflow.h"
#include <QDialog>
#include <QFutureWatcher>
namespace git { class Repository; }
class CommitGraphPicker;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QCloseEvent;
class QLineEdit;

class BisectDialog : public QDialog {
  Q_OBJECT
public:
  BisectDialog(const git::Repository &repo, QWidget *parent = nullptr);
  ~BisectDialog() override;
  void reject() override;
signals:
  void repositoryChanged();
protected:
  void closeEvent(QCloseEvent *event) override;
private:
  void reload();
  void update();
  void choose(bool good);
  void start();
  void act(git::BisectWorkflow::Action action);
  void tryCommit();
  void runTests();
  void stopTests();
  void apply(const git::BisectResult &result);
  QString mWorkdir, mGood, mBad;
  git::BisectSnapshot mSnapshot;
  CommitGraphPicker *mPicker;
  QLabel *mBounds, *mState, *mError;
  QPlainTextEdit *mLog;
  QLineEdit *mProgram;
  QPlainTextEdit *mArguments;
  QWidget *mRunControls;
  QPushButton *mStart, *mChooseGood, *mChooseBad, *mGoodButton, *mBadButton, *mSkip, *mRetry, *mReset, *mReload;
  QPushButton *mTry, *mRun, *mStop;
  QFutureWatcher<git::BisectResult> *mRunner = nullptr;
  std::shared_ptr<std::atomic_bool> mStopRequest;
  bool mRunning = false;
  bool mBusy = true;
};
