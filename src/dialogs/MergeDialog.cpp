//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Bryan Williams
//

#include "MergeDialog.h"
#include "git/Commit.h"
#include "ui/CommitGraphPicker.h"
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

MergeDialog::MergeDialog(RepoView::MergeFlags flags,
                         const git::Repository &repo, QWidget *parent)
    : QDialog(parent), mRepo(repo), mFlags(flags) {
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName("MergeTargetDialog");
  const bool rebase = flags & RepoView::Rebase;
  setWindowTitle(rebase ? tr("Rebase") : tr("Merge"));
  resize(900, 620);

  const auto head = repo.head();
  if (head.isValid()) {
    mHeadName = head.qualifiedName();
    mHeadId = head.target().id().toString();
  }
  const auto branchName = head.isValid() ? head.name(false) : tr("unborn branch");
  auto description = new QLabel(rebase
      ? tr("Select the commit or branch onto which '%1' should be rebased.").arg(branchName)
      : tr("Select the commit or branch to merge into '%1'.").arg(branchName), this);
  description->setWordWrap(true);
  mPicker = new CommitGraphPicker(repo, this);
  connect(mPicker, &CommitGraphPicker::targetChanged, this, &MergeDialog::update);
  mSelection = new QLabel(this);
  mSelection->setObjectName("MergeTargetSummary");
  mSelection->setWordWrap(true);
  mSelection->setTextInteractionFlags(Qt::TextSelectableByMouse);

  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  const auto add = [&](const QString &text, const char *name, RepoView::MergeFlags action,
                       const QString &tip) {
    auto button = buttons->addButton(text, QDialogButtonBox::ActionRole);
    button->setObjectName(name);
    button->setToolTip(tip);
    button->setAutoDefault(false);
    connect(button, &QPushButton::clicked, this, [this, action] { choose(action); });
    mAcceptButtons << button;
    return button;
  };

  QHBoxLayout *footer = nullptr;
  if (rebase) {
    auto button = add(tr("Rebase"), "RebaseOntoTarget", RepoView::Rebase,
                     tr("Replay the current branch's commits on the selected target."));
    button->setDefault(true);
  } else {
    auto create = add(tr("Create Merge-Commit"), "CreateMergeCommit",
                     RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward,
                     tr("Merge the selected target and create a merge commit, even when fast-forward is possible."));
    add(tr("Merge to Working Tree"), "MergeToWorkingTree",
        RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward | RepoView::NoCommit,
        tr("Merge into Index and Working Tree without creating a commit. The merge remains pending."));
    auto squash = add(tr("Squash-Merge"), "SquashMergeTarget", RepoView::Squash,
        tr("Combine the target's changes in Index and Working Tree without merge history; commit them separately."));
    (flags & RepoView::Squash ? squash : create)->setDefault(true);

    auto more = new QToolButton(this);
    more->setText(tr("More"));
    more->setObjectName("MergeMoreModes");
    more->setPopupMode(QToolButton::InstantPopup);
    auto menu = new QMenu(more);
    const auto addMode = [&](const QString &text, RepoView::MergeFlags action) {
      auto item = menu->addAction(text);
      connect(item, &QAction::triggered, this, [this, action] { choose(action); });
      mMoreActions << item;
    };
    addMode(tr("Merge (Allow Fast-forward)"), RepoView::Merge);
    addMode(tr("Fast-forward Only"), RepoView::MergeFlags(RepoView::Merge) | RepoView::FastForward);
    more->setMenu(menu);
    footer = new QHBoxLayout;
    footer->addWidget(more);
    footer->addWidget(buttons);
  }
  auto layout = new QVBoxLayout(this);
  layout->addWidget(description);
  layout->addWidget(mPicker, 1);
  layout->addWidget(mSelection);
  if (footer) layout->addLayout(footer);
  else layout->addWidget(buttons);
  update();
}

MergeDialog::~MergeDialog() {
  for (auto child : findChildren<QObject *>())
    disconnect(child, nullptr, this, nullptr);
}

git::Commit MergeDialog::target() const { return mPicker->target(); }
git::Reference MergeDialog::reference() const { return mPicker->reference(); }
RepoView::MergeFlags MergeDialog::flags() const { return mFlags; }

void MergeDialog::setCommit(const git::Commit &commit) {
  mPicker->setCommit(commit);
  update();
}

void MergeDialog::setReference(const git::Reference &ref) {
  mPicker->setReference(ref);
  update();
}

void MergeDialog::update() {
  const auto selected = target();
  const auto head = mRepo.head();
  const bool pending = mRepo.state() != GIT_REPOSITORY_STATE_NONE;
  const bool local = head.isValid() && head.isLocalBranch();
  const bool changed = (head.isValid() ? head.qualifiedName() : QString()) != mHeadName ||
      (head.isValid() ? head.target().id().toString() : QString()) != mHeadId;
  const bool same = selected.isValid() && head.isValid() && selected.id() == head.target().id();
  const bool enabled = selected.isValid() && local && !pending && !same && !changed;
  for (auto button : mAcceptButtons) button->setEnabled(enabled);
  for (auto action : mMoreActions) action->setEnabled(enabled);
  if (changed)
    mSelection->setText(tr("The current branch or HEAD changed. Reopen this dialog before continuing."));
  else if (pending)
    mSelection->setText(tr("Finish or abort the pending Git operation before starting another merge or rebase."));
  else if (!local)
    mSelection->setText(tr("Check out a local branch before merging or rebasing."));
  else if (same)
    mSelection->setText(tr("Select a target other than the current HEAD."));
  else if (selected.isValid())
    mSelection->setText(tr("Target: %1 — %2").arg(selected.shortId(), selected.summary()));
  else
    mSelection->setText(tr("Select a commit in the graph."));
}

void MergeDialog::choose(RepoView::MergeFlags flags) {
  update();
  if (mAcceptButtons.isEmpty() || !mAcceptButtons.first()->isEnabled()) return;
  mFlags = flags;
  accept();
}
