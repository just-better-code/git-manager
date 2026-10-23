// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "InteractiveRebaseDialog.h"
#include "git/Repository.h"
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace { enum { IdRole = Qt::UserRole, ActionRole, MessageRole }; }

InteractiveRebaseDialog::InteractiveRebaseDialog(const git::Repository &repo, const QString &oldest, QWidget *parent)
    : QDialog(parent), mWorkdir(repo.workdir().path()), mOldest(oldest) {
  setObjectName("InteractiveRebaseDialog"); setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("Interactive Rebase")); setWindowModality(Qt::WindowModal); resize(980, 720);
  auto layout = new QVBoxLayout(this);
  mStatus = new QLabel(this); mStatus->setObjectName("InteractiveRebaseStatus");
  mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText); layout->addWidget(mStatus);
  mTree = new QTreeWidget(this); mTree->setObjectName("InteractiveRebasePlan");
  mTree->setHeaderLabels({tr("Action"), tr("Commit message — oldest first"), tr("Commit")});
  mTree->setRootIsDecorated(false); mTree->setDragDropMode(QAbstractItemView::InternalMove);
  mTree->setDefaultDropAction(Qt::MoveAction); mTree->setSelectionMode(QAbstractItemView::SingleSelection);
  mTree->header()->setSectionResizeMode(1, QHeaderView::Stretch); layout->addWidget(mTree, 1);
  auto row = new QHBoxLayout;
  mAction = new QComboBox(this); mAction->setObjectName("InteractiveRebaseAction");
  for (const auto action : {"pick", "reword", "edit", "squash", "fixup", "drop"}) mAction->addItem(action, action);
  row->addWidget(mAction);
  mUp = new QPushButton(tr("Move Up"), this); mUp->setObjectName("InteractiveRebaseUp"); row->addWidget(mUp);
  mDown = new QPushButton(tr("Move Down"), this); mDown->setObjectName("InteractiveRebaseDown"); row->addWidget(mDown); row->addStretch(); layout->addLayout(row);
  mHint = new QLabel(tr("Pick applies a commit; Reword changes its message; Edit pauses for manual amendments. "
      "Squash combines with the previous retained commit; Fixup discards its message; Drop removes it. "
      "An edited Squash message becomes the group's final message. Drag rows or use Move Up/Down."), this);
  mHint->setWordWrap(true); layout->addWidget(mHint);
  mMessage = new QPlainTextEdit(this); mMessage->setObjectName("InteractiveRebaseMessage");
  mMessage->setPlaceholderText(tr("Commit message")); mMessage->setMaximumHeight(120); layout->addWidget(mMessage);
  mFlatten = new QCheckBox(tr("Flatten merge commits into ordinary commits; merge topology will be lost."), this);
  mFlatten->setObjectName("AcceptInteractiveFlatten"); layout->addWidget(mFlatten);
  mPublished = new QCheckBox(tr("Rewrite commits reachable from locally cached remote refs. Server state may be newer."), this);
  mPublished->setObjectName("AcceptInteractivePublished"); layout->addWidget(mPublished);
  mOutput = new QPlainTextEdit(this); mOutput->setObjectName("InteractiveRebaseOutput"); mOutput->setReadOnly(true);
  mOutput->setMaximumBlockCount(5000); mOutput->setMaximumHeight(140); layout->addWidget(mOutput);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto add = [&](const QString &text, const char *name) { auto button = buttons->addButton(text, QDialogButtonBox::ActionRole); button->setObjectName(name); button->setAutoDefault(false); return button; };
  mReload = add(tr("Reload"), "ReloadInteractiveRebase");
  mStart = add(tr("Rebase"), "StartInteractiveRebase");
  mAmend = add(tr("Amend Paused Commit"), "AmendInteractiveRebase");
  mContinue = add(tr("Continue"), "ContinueInteractiveRebase");
  mSkip = add(tr("Skip"), "SkipInteractiveRebase"); mAbort = add(tr("Abort"), "AbortInteractiveRebase");
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &InteractiveRebaseDialog::reject);
  connect(mReload, &QPushButton::clicked, this, &InteractiveRebaseDialog::reload);
  connect(mStart, &QPushButton::clicked, this, &InteractiveRebaseDialog::start);
  connect(mContinue, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Continue); });
  connect(mSkip, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Skip); });
  connect(mAbort, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Abort); });
  connect(mAmend, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Amend, mMessage->toPlainText()); });
  connect(mTree, &QTreeWidget::currentItemChanged, this, [this] { selectRow(); });
  connect(mTree->model(), &QAbstractItemModel::rowsMoved, this, [this] { updateControls(); });
  connect(mUp, &QPushButton::clicked, this, [this] { moveRow(-1); });
  connect(mDown, &QPushButton::clicked, this, [this] { moveRow(1); });
  connect(mAction, &QComboBox::currentIndexChanged, this, [this] {
    if (mApplying || !mTree->currentItem()) return;
    auto item = mTree->currentItem(); item->setData(0, ActionRole, mAction->currentData()); item->setText(0, mAction->currentData().toString()); updateControls();
  });
  connect(mMessage, &QPlainTextEdit::textChanged, this, [this] {
    if (mApplying || mState.active || !mTree->currentItem()) return;
    auto item = mTree->currentItem(); item->setData(0, MessageRole, mMessage->toPlainText()); item->setText(1, mMessage->toPlainText().section('\n', 0, 0));
    if (item->data(0, ActionRole).toString() == "pick") { item->setData(0, ActionRole, "reword"); item->setText(0, "reword"); QSignalBlocker guard(mAction); mAction->setCurrentIndex(mAction->findData("reword")); }
  });
  connect(mFlatten, &QCheckBox::toggled, this, &InteractiveRebaseDialog::updateControls);
  connect(mPublished, &QCheckBox::toggled, this, &InteractiveRebaseDialog::updateControls);
  connect(&mWatcher, &QFutureWatcher<git::InteractiveRebaseResult>::finished, this, &InteractiveRebaseDialog::complete);
  reload();
}

InteractiveRebaseDialog::~InteractiveRebaseDialog() {
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
  disconnect(&mWatcher, nullptr, this, nullptr);
  if (mWriting) mWatcher.waitForFinished();
}
void InteractiveRebaseDialog::reload() {
  if (mBusy) return;
  mBusy = true; mStatus->setText(tr("Reading native Git history and rebase state…")); updateControls();
  const auto root = mWorkdir, oldest = mOldest;
  mWatcher.setFuture(QtConcurrent::run([root, oldest] {
    auto state = git::InteractiveRebase::status(root);
    if (!state.ok() || state.state.active || oldest.isEmpty()) return state;
    return git::InteractiveRebase::inspect(root, oldest);
  }));
}
void InteractiveRebaseDialog::complete() {
  const bool wasActive = mState.active;
  const auto result = mWatcher.result(); const bool writing = mWriting;
  mBusy = mWriting = false; mState = result.state;
  if (!result.output.isEmpty()) mOutput->appendPlainText(result.output);
  if (result.changed) emit repositoryChanged();
  if (!result.ok()) mStatus->setText(result.error);
  else if (mState.active) {
    mStatus->setText(tr("%1 · %2 / %3 commands processed. %4 Close this dialog to stage files in the workspace, then reopen.")
        .arg(mState.branch).arg(mState.done).arg(mState.total).arg(mState.description));
    QScopedValueRollback guard(mApplying, true); mMessage->setPlainText(mState.message);
  } else if (writing) { mPlan = {}; mStatus->setText(tr("Interactive rebase finished. History and the workspace were refreshed; nothing was pushed.")); }
  else if (!result.plan.entries.isEmpty()) {
    mPlan = result.plan; mTree->clear();
    for (const auto &entry : mPlan.entries) {
      auto item = new QTreeWidgetItem(mTree, {entry.action, entry.message.section('\n', 0, 0), entry.id.left(12)});
      item->setData(0, IdRole, entry.id); item->setData(0, ActionRole, entry.action); item->setData(0, MessageRole, entry.message);
      item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
    }
    mFlatten->setChecked(false); mPublished->setChecked(false);
    mStatus->setText(tr("Review %1 commits from the selected commit through HEAD on %2. Rebase rewrites commit IDs; nothing is pushed.")
        .arg(mPlan.entries.size()).arg(mPlan.branch));
    if (mTree->topLevelItemCount()) mTree->setCurrentItem(mTree->topLevelItem(0));
  } else mStatus->setText(tr("No native interactive rebase is active."));
  updateControls();
  if (mState.active && !wasActive) resize(width(), 420);
  if (mQueued) {
    const auto action = mQueuedAction; const auto message = mQueuedMessage; mQueued = false;
    if (result.ok() && mState.active) resume(action, message);
  }
}
void InteractiveRebaseDialog::selectRow() {
  QScopedValueRollback guard(mApplying, true);
  auto item = mTree->currentItem();
  if (item) { mAction->setCurrentIndex(mAction->findData(item->data(0, ActionRole))); mMessage->setPlainText(item->data(0, MessageRole).toString()); }
  updateControls();
}
void InteractiveRebaseDialog::updateControls() {
  const bool planning = !mState.active && !mPlan.entries.isEmpty();
  mHint->setVisible(planning);
  mTree->setVisible(planning); mTree->setEnabled(planning && !mBusy);
  auto item = mTree->currentItem();
  for (auto widget : QList<QWidget *>{mAction, mUp, mDown}) widget->setVisible(planning);
  mAction->setEnabled(planning && !mBusy && item);
  const int row = mTree->indexOfTopLevelItem(item);
  mUp->setEnabled(planning && !mBusy && row > 0); mDown->setEnabled(planning && !mBusy && row >= 0 && row + 1 < mTree->topLevelItemCount());
  const auto action = item ? item->data(0, ActionRole).toString() : QString();
  mMessage->setEnabled(!mBusy && (mState.active ? mState.editPaused : item && (action == "pick" || action == "reword" || action == "squash")));
  mFlatten->setVisible(planning && mPlan.containsMerges); mPublished->setVisible(planning && mPlan.published);
  mFlatten->setEnabled(!mBusy); mPublished->setEnabled(!mBusy);
  mStart->setVisible(planning); mStart->setEnabled(planning && !mBusy && (!mPlan.containsMerges || mFlatten->isChecked()) && (!mPlan.published || mPublished->isChecked()));
  for (auto button : {mContinue, mSkip, mAbort}) { button->setVisible(mState.active); button->setEnabled(mState.active && !mBusy); }
  if (!mState.planWarning.isEmpty()) { mContinue->setEnabled(false); mSkip->setEnabled(false); }
  mAmend->setVisible(mState.active && mState.editPaused); mAmend->setEnabled(mState.active && mState.editPaused && !mState.conflicts && mState.planWarning.isEmpty() && !mBusy);
  mReload->setEnabled(!mBusy);
}
void InteractiveRebaseDialog::moveRow(int direction) {
  auto item = mTree->currentItem(); const int row = mTree->indexOfTopLevelItem(item), target = row + direction;
  if (!item || target < 0 || target >= mTree->topLevelItemCount()) return;
  { QSignalBlocker guard(mTree); mTree->takeTopLevelItem(row); mTree->insertTopLevelItem(target, item); mTree->setCurrentItem(item); }
  updateControls();
}
void InteractiveRebaseDialog::start() {
  if (mBusy) return;
  QList<git::InteractiveRebaseEntry> entries;
  for (int row = 0; row < mTree->topLevelItemCount(); ++row) {
    auto item = mTree->topLevelItem(row); entries << git::InteractiveRebaseEntry{item->data(0, IdRole).toString(), item->data(0, ActionRole).toString(), item->data(0, MessageRole).toString()};
  }
  const auto plan = mPlan; const bool flatten = mFlatten->isChecked(), published = mPublished->isChecked();
  mBusy = mWriting = true; updateControls();
  mWatcher.setFuture(QtConcurrent::run([plan, entries, flatten, published] { return git::InteractiveRebase::start(plan, entries, flatten, published); }));
}
void InteractiveRebaseDialog::resumeWhenReady(git::InteractiveRebase::Action action, const QString &message) {
  if (mWriting) return;
  if (mBusy) { mQueued = true; mQueuedAction = action; mQueuedMessage = message; }
  else if (mState.active) resume(action, message);
  else { mQueued = true; mQueuedAction = action; mQueuedMessage = message; reload(); }
}
void InteractiveRebaseDialog::resume(git::InteractiveRebase::Action action, const QString &message) {
  if (mBusy || !mState.active) return;
  if ((action == git::InteractiveRebase::Abort || action == git::InteractiveRebase::Skip) &&
      QMessageBox::question(this, tr("Interactive Rebase"), action == git::InteractiveRebase::Abort
          ? tr("Abort this native rebase and restore its original branch state?")
          : tr("Skip the current commit and discard its in-progress changes?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  const auto state = mState;
  mBusy = mWriting = true; updateControls();
  mWatcher.setFuture(QtConcurrent::run([state, action, message] { return git::InteractiveRebase::resume(state, action, message); }));
}
void InteractiveRebaseDialog::reject() { if (!mWriting) QDialog::reject(); }
void InteractiveRebaseDialog::closeEvent(QCloseEvent *event) { if (mWriting) event->ignore(); else QDialog::closeEvent(event); }
