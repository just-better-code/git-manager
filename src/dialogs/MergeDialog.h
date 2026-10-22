//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Bryan Williams
//

#ifndef MERGEDIALOG_H
#define MERGEDIALOG_H

#include "git/Repository.h"
#include "ui/RepoView.h"
#include <QDialog>

class CommitGraphPicker;
class QPushButton;
class QLabel;
class QAction;

namespace git {
class Reference;
}

class MergeDialog : public QDialog {
  Q_OBJECT

public:
  MergeDialog(RepoView::MergeFlags flags, const git::Repository &repo,
              QWidget *parent = nullptr);
  ~MergeDialog() override;

  git::Commit target() const;
  git::Reference reference() const;
  RepoView::MergeFlags flags() const;

  void setCommit(const git::Commit &commit);
  void setReference(const git::Reference &ref);

private:
  void update();
  void choose(RepoView::MergeFlags flags);

  git::Repository mRepo;
  CommitGraphPicker *mPicker;
  QLabel *mSelection;
  QList<QPushButton *> mAcceptButtons;
  QList<QAction *> mMoreActions;
  RepoView::MergeFlags mFlags;
  QString mHeadName;
  QString mHeadId;
};

#endif
