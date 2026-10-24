// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/SubtreeWorkflow.h"
#include <QDialog>
#include <QFutureWatcher>
class QComboBox;
class QLineEdit;
class QCheckBox;
class QLabel;
class QPushButton;
class QPlainTextEdit;
namespace git { class Repository; }

class SubtreeDialog : public QDialog {
  Q_OBJECT
public:
  SubtreeDialog(const git::Repository &repo, git::SubtreeWorkflow::Action action,
                const git::SubtreeWorkflow::Record &record = {}, QWidget *parent = nullptr,
                const QString &target = {}, bool noCommit = false, bool squashMerge = false,
                const QList<git::SubtreeWorkflow::Record> &candidates = {});
  ~SubtreeDialog() override;
  void reject() override;
signals:
  void repositoryChanged();
  void integrationFinished(bool success, bool pending);
private:
  void review();
  void execute(const git::SubtreeWorkflow::Snapshot &snapshot);
  void updateControls();
  git::SubtreeWorkflow::Options options() const;
  QString mWorkdir;
  QString mTarget;
  bool mIntegration = false, mNoCommit = false, mSquashMerge = false;
  git::SubtreeWorkflow::Action mAction;
  QComboBox *mPrefix, *mRemote;
  QLineEdit *mRepository, *mBranch, *mLocalBranch, *mAnnotate;
  QCheckBox *mSquash, *mRejoin;
  QLabel *mStatus;
  QPushButton *mRun;
  QPlainTextEdit *mOutput;
  QFutureWatcher<git::SubtreeWorkflow::Result> mWatcher;
  struct Discovery { QList<git::SubtreeWorkflow::Record> records; QString error; };
  QFutureWatcher<Discovery> mDiscovery;
  QList<git::SubtreeWorkflow::Record> mRecords;
  bool mBusy = false, mWriting = false, mDiscovering = true;
};
