// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/Remote.h"
#include <QDialog>

class RepoView;
class QComboBox;
class QTreeWidget;
class QSpinBox;
class QCheckBox;
class QPushButton;
class QLabel;

class RemoteHistoryDialog : public QDialog {
  Q_OBJECT
public:
  enum Mode { AdditionalBranches, SetDepth };
  RemoteHistoryDialog(Mode mode, RepoView *view);
  void accept() override;
private:
  void selectRemote();
  void loadHeads();
  void updateControls();
  Mode mMode;
  RepoView *mView;
  git::Repository mRepo;
  git::Remote mRemote;
  QString mRemoteUrl;
  QStringList mFetchRefspecs;
  QComboBox *mRemotes;
  QTreeWidget *mBranches = nullptr;
  QSpinBox *mDepth = nullptr;
  QCheckBox *mComplete;
  QPushButton *mSubmit, *mReload = nullptr;
  QLabel *mStatus;
  bool mLoading = false;
};
