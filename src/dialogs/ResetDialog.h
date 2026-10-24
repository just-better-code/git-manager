// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/ResetWorkflow.h"
#include <QDialog>
class CommitGraphPicker;
class QLabel;
class QComboBox;
class QPushButton;
class QCloseEvent;

class ResetDialog : public QDialog {
  Q_OBJECT
public:
  explicit ResetDialog(const git::Repository &repo, QWidget *parent = nullptr);
  ~ResetDialog() override;
  void setCommit(const git::Commit &commit);
  git::Commit target() const;
  git_reset_t mode() const;
  void reject() override;
signals:
  void resetFinished(const QString &error, bool attempted);
protected:
  void closeEvent(QCloseEvent *event) override;
private:
  void update();
  void choose();
  void apply(const git::ResetSnapshot &snapshot);
  void setBusy(bool busy);
  bool headUnchanged() const;
  git::Repository mRepo;
  QString mHead, mBranch;
  CommitGraphPicker *mPicker;
  QComboBox *mMode;
  QLabel *mEffects, *mStatus;
  QPushButton *mReset;
  bool mBusy = false;
};
