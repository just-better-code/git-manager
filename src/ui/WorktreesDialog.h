// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Worktrees.h"
#include <QDialog>

class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QTreeWidget;
class QCloseEvent;

class WorktreesDialog : public QDialog {
  Q_OBJECT
public:
  WorktreesDialog(const QString &directory, QWidget *parent = nullptr);
  void reject() override;
protected:
  void closeEvent(QCloseEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
private:
  void reload(const QString &select = {});
  void setBusy(bool busy);
  void updateActions();
  void report(const QString &operation, const QString &error);
  void createWorktree();
  void removeWorktree();
  void pruneWorktrees();
  void keepCommit();
  void openWorktree();
  void copyDirectories();
  QString selectedPath() const;
  QString mDirectory;
  git::WorktreeList mListing;
  QTreeWidget *mTree;
  QComboBox *mMode, *mBranch;
  QLineEdit *mPath, *mStart;
  QPushButton *mCreate, *mOpen, *mRemove, *mPrune, *mRefresh, *mBrowse, *mKeep;
  QLabel *mStatus;
  bool mBusy = false;
};
