// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/ConflictSolverState.h"
#include <QDialog>
class TextEditor;
class QLabel;
class QPushButton;
class QComboBox;
class ConflictSolverDialog : public QDialog {
  Q_OBJECT
public:
  ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent = nullptr);
  ~ConflictSolverDialog() override;
  void reject() override;
signals:
  void resolved();
  void workingSaved();
private:
  void use(const git::ConflictVersion &version);
  void save();
  bool saveWorking();
  void rebuildBlocks();
  void selectBlock(int index, bool navigate = true);
  void takeBlock(int side);
  QByteArray draftBytes() const;
  bool dirty() const;
  git::Repository mRepo;
  git::ConflictSolverSnapshot mSnapshot;
  git::ConflictVersion mResult;
  TextEditor *mEditor = nullptr;
  QLabel *mStatus = nullptr;
  QPushButton *mSave = nullptr;
  QPushButton *mSaveWorking = nullptr;
  QComboBox *mBlocks = nullptr;
  TextEditor *mAlternatives[3] = {};
  QPushButton *mTake[3] = {};
  QPushButton *mPrevious = nullptr, *mNext = nullptr;
  QVector<git::ConflictBlock> mConflicts;
  int mActive = -1;
  bool mApplying = false;
  bool mEditable = false, mReady = false;
};
