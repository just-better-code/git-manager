// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/BisectWorkflow.h"
#include <QDialog>
namespace git { class Repository; }
class CommitGraphPicker;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QCloseEvent;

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
  void apply(const git::BisectResult &result);
  QString mWorkdir, mGood, mBad;
  git::BisectSnapshot mSnapshot;
  CommitGraphPicker *mPicker;
  QLabel *mBounds, *mState, *mError;
  QPlainTextEdit *mLog;
  QPushButton *mStart, *mChooseGood, *mChooseBad, *mGoodButton, *mBadButton, *mSkip, *mRetry, *mReset, *mReload;
  bool mBusy = true;
};
