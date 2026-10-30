// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Repository.h"
#include "git/ConflictSolverState.h"
#include <QDialog>
class TextEditor;
class QLabel;
class QPushButton;
class ConflictSolverDialog : public QDialog {
  Q_OBJECT
public:
  ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent = nullptr);
signals:
  void resolved();
private:
  void use(const git::ConflictVersion &version);
  void save();
  git::Repository mRepo;
  git::ConflictSolverSnapshot mSnapshot;
  git::ConflictVersion mResult;
  TextEditor *mEditor = nullptr;
  QLabel *mStatus = nullptr;
  QPushButton *mSave = nullptr;
  bool mEditable = false, mReady = false;
};
