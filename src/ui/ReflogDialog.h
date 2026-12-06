// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/ReflogRecovery.h"
#include <QDialog>
#include <QPointer>

class RepoView;
class QTreeWidget;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QLabel;
class QCloseEvent;
class ReflogDialog : public QDialog {
  Q_OBJECT
public:
  explicit ReflogDialog(RepoView *owner);
  void reject() override;
protected:
  void closeEvent(QCloseEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
private:
  void reload();
  void filter();
  void selectionChanged();
  void recover();
  void openCommit();
  void copy();
  void busy(bool value);
  const git::ReflogEntry *selected() const;
  QPointer<RepoView> mOwner;
  QString mDirectory;
  git::ReflogSnapshot mSnapshot;
  QTreeWidget *mTree;
  QLineEdit *mSearch;
  QPlainTextEdit *mDetails;
  QPushButton *mRecover, *mOpen, *mRefresh, *mOlder, *mCopy;
  QLabel *mStatus;
  int mLimit = 500, mGeneration = 0;
  bool mBusy = false;
};
