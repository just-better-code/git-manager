// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QDialog>
#include <QPointer>
#include <functional>
#include "git/HistoricalChanges.h"
class RepoView;
class QLabel;
class QComboBox;
class QPlainTextEdit;
class QPushButton;
class HistoricalChangesDialog : public QDialog {
  Q_OBJECT
public:
  // An empty source opens the durable recovery for this worktree.
  HistoricalChangesDialog(RepoView *view, const QString &source = {},
                           const QStringList &paths = {}, QWidget *parent = nullptr);
  bool isBusy() const { return mBusy; }
  void reject() override;
signals:
  void repositoryChanged();
protected:
  void closeEvent(QCloseEvent *event) override;
private:
  void inspect();
  void showRecovery();
  void run(const std::function<git::HistoricalChangesResult()> &operation);
  void finish(const git::HistoricalChangesResult &result);
  QPointer<RepoView> mView;
  QString mRoot, mSource;
  QStringList mPaths;
  git::HistoricalChangesReview mReview;
  QLabel *mSummary;
  QComboBox *mMainline;
  QPlainTextEdit *mPreview;
  QPushButton *mStart, *mResolve, *mComplete, *mAbort, *mClose, *mRefresh;
  bool mBusy = false;
};
