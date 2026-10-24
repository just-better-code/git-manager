// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/Reference.h"
#include <QWidget>
#include <QTimer>
class QAbstractListModel;
class QListView;
class QLineEdit;
class QLabel;
class QTreeWidget;
class QCheckBox;
class QDialog;
class QFutureWatcherBase;

class CommitGraphPicker : public QWidget {
  Q_OBJECT
public:
  explicit CommitGraphPicker(const git::Repository &repo, QWidget *parent = nullptr);
  ~CommitGraphPicker() override;
  git::Commit target() const { return mTarget; }
  git::Reference reference() const { return mReference; }
  void setCommit(const git::Commit &commit);
  void setReference(const git::Reference &reference);
  QStringList roots() const { return mRoots; }
  void setRoots(const QStringList &roots);
  void setIncludeTrackedRemoteBranches(bool include);
  bool isLoading() const;
signals:
  void targetChanged();
private slots:
  void pickerLoadingChanged(bool loading);
private:
  void reload();
  void selectPending();
  void clearTarget();
  void resolveTarget();
  void readRoots();
  void updateRootChecks();
  void loadReferences();
  git::Repository mRepo;
  git::Repository mReferenceReader;
  QFutureWatcherBase *mReferenceWatcher = nullptr;
  git::Commit mTarget;
  git::Reference mReference;
  QStringList mRoots;
  QString mSelectedId;
  int mSelectionScanRow = 0;
  bool mPendingSelection = false;
  bool mProgrammatic = false, mRootsExplicit = false, mLoadingRefs = true;
  QAbstractListModel *mModel;
  QListView *mGraph;
  QLineEdit *mFilter, *mTargetInput;
  QLabel *mStatus;
  QTreeWidget *mBranches;
  QCheckBox *mIncludeTracked;
  QDialog *mBranchesDialog;
  QTimer mDebounce;
};
