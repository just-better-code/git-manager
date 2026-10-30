// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "InteractiveRebaseDialog.h"
#include "MainWindow.h"
#include "git/Repository.h"
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace { enum { IdRole = Qt::UserRole, ActionRole, MessageRole, NameRole, EmailRole, DateRole }; }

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
  for (const auto action : {"pick", "reword", "edit", "squash", "fixup", "drop", "author", "split"}) mAction->addItem(action, action);
  row->addWidget(mAction);
  mUp = new QPushButton(tr("Move Up"), this); mUp->setObjectName("InteractiveRebaseUp"); row->addWidget(mUp);
  mDown = new QPushButton(tr("Move Down"), this); mDown->setObjectName("InteractiveRebaseDown"); row->addWidget(mDown); row->addStretch(); layout->addLayout(row);
  mHint = new QLabel(tr("Pick applies a commit; Reword changes its message; Edit pauses for manual amendments. "
      "Squash combines with the previous retained commit; Fixup discards its message; Drop removes it. "
      "Author changes the selected commit's identity and date. Split opens its changes in Index for repeated piece commits. "
      "An edited Squash message becomes the group's final message. Drag rows or use Move Up/Down."), this);
  mHint->setWordWrap(true); layout->addWidget(mHint);
  mAuthorBox = new QWidget(this);
  auto authors = new QHBoxLayout(mAuthorBox); authors->setContentsMargins(0, 0, 0, 0);
  mAuthorName = new QLineEdit(mAuthorBox); mAuthorName->setObjectName("InteractiveRebaseAuthorName");
  mAuthorEmail = new QLineEdit(mAuthorBox); mAuthorEmail->setObjectName("InteractiveRebaseAuthorEmail");
  mAuthorDate = new QLineEdit(mAuthorBox); mAuthorDate->setObjectName("InteractiveRebaseAuthorDate");
  mAuthorDate->setPlaceholderText(tr("Original date or ISO 8601 date with offset"));
  authors->addWidget(new QLabel(tr("Author"), mAuthorBox)); authors->addWidget(mAuthorName);
  authors->addWidget(new QLabel(tr("Email"), mAuthorBox)); authors->addWidget(mAuthorEmail);
  authors->addWidget(new QLabel(tr("Date"), mAuthorBox)); authors->addWidget(mAuthorDate);
  layout->addWidget(mAuthorBox);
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
  mStep = add(tr("Step"), "StepInteractiveRebase");
  mStep->setToolTip(tr("Apply the next reviewed commit and its following Squash/Fixup entries, then pause for amendments. Reviewed Edit and Split pauses remain in place."));
  mContinue = add(tr("Continue"), "ContinueInteractiveRebase");
  mSkip = add(tr("Skip"), "SkipInteractiveRebase"); mAbort = add(tr("Abort"), "AbortInteractiveRebase");
  mAnyway = add(tr("Continue Anyway"), "ContinueSplitAnyway");
  mRestoreSplit = add(tr("Put Changes Into Index"), "RestoreSplitChanges");
  mRestoreSplit->setToolTip(tr("Restore missing original Split content in Index and Working Tree for its affected paths. Separate drafts and unrelated paths are preserved."));
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &InteractiveRebaseDialog::reject);
  connect(mReload, &QPushButton::clicked, this, &InteractiveRebaseDialog::reload);
  connect(mStart, &QPushButton::clicked, this, &InteractiveRebaseDialog::start);
  connect(mContinue, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Continue, mState.splitActive ? mMessage->toPlainText() : QString()); });
  connect(mStep, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::Step); });
  connect(mAnyway, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::ContinueAnyway); });
  connect(mRestoreSplit, &QPushButton::clicked, this, [this] { resume(git::InteractiveRebase::RestoreSplit); });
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
  for (auto field : {mAuthorName, mAuthorEmail, mAuthorDate}) connect(field, &QLineEdit::textEdited, this, [this] {
    if (mApplying || mState.active || !mTree->currentItem()) return;
    auto item = mTree->currentItem();
    item->setData(0, NameRole, mAuthorName->text()); item->setData(0, EmailRole, mAuthorEmail->text()); item->setData(0, DateRole, mAuthorDate->text());
    const auto action = item->data(0, ActionRole).toString();
    if (action == "pick" || action == "reword") { item->setData(0, ActionRole, "author"); item->setText(0, "author"); QSignalBlocker guard(mAction); mAction->setCurrentIndex(mAction->findData("author")); }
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
  if (writing && result.ok() && !mState.active) { mQueued = false; accept(); return; }
  if (!result.ok()) {
    mStatus->setText(result.error);
    MainWindow::showOperationError(this, tr("Interactive Rebase"), result.error, mWorkdir);
  }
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
      item->setData(0, NameRole, entry.authorName); item->setData(0, EmailRole, entry.authorEmail); item->setData(0, DateRole, entry.authorDate);
      item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
    }
    mFlatten->setChecked(false); mPublished->setChecked(false);
    mStatus->setText(tr("Review %1 commits from the selected commit through HEAD on %2. Rebase rewrites commit IDs; nothing is pushed.")
        .arg(mPlan.entries.size()).arg(mPlan.branch));
    if (mTree->topLevelItemCount()) mTree->setCurrentItem(mTree->topLevelItem(0));
    applyPreset();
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
  if (item) {
    mAction->setCurrentIndex(mAction->findData(item->data(0, ActionRole))); mMessage->setPlainText(item->data(0, MessageRole).toString());
    mAuthorName->setText(item->data(0, NameRole).toString()); mAuthorEmail->setText(item->data(0, EmailRole).toString()); mAuthorDate->setText(item->data(0, DateRole).toString());
  }
  updateControls();
}
void InteractiveRebaseDialog::updateControls() {
  const bool planning = !mState.active && !mPlan.entries.isEmpty();
  mHint->setVisible(planning);
  mAuthorBox->setVisible(planning);
  mTree->setVisible(planning); mTree->setEnabled(planning && !mBusy);
  auto item = mTree->currentItem();
  for (auto widget : QList<QWidget *>{mAction, mUp, mDown}) widget->setVisible(planning);
  mAction->setEnabled(planning && !mBusy && item);
  const int row = mTree->indexOfTopLevelItem(item);
  mUp->setEnabled(planning && !mBusy && row > 0); mDown->setEnabled(planning && !mBusy && row >= 0 && row + 1 < mTree->topLevelItemCount());
  const auto action = item ? item->data(0, ActionRole).toString() : QString();
  mMessage->setEnabled(!mBusy && (mState.active ? (mState.editPaused && mState.pauseKind != "author") || (mState.splitActive && mState.canEditMessage)
      : item && (action == "pick" || action == "reword" || action == "squash" || action == "author" || action == "split")));
  const bool authorEnabled = planning && !mBusy && item && (action == "pick" || action == "reword" || action == "author" || action == "split");
  for (auto field : {mAuthorName, mAuthorEmail, mAuthorDate}) field->setEnabled(authorEnabled);
  mFlatten->setVisible(planning && mPlan.containsMerges); mPublished->setVisible(planning && mPlan.published);
  mFlatten->setEnabled(!mBusy); mPublished->setEnabled(!mBusy);
  mStart->setVisible(planning); mStart->setEnabled(planning && !mBusy && (!mPlan.containsMerges || mFlatten->isChecked()) && (!mPlan.published || mPublished->isChecked()));
  for (auto button : {mContinue, mSkip, mAbort}) { button->setVisible(mState.active); button->setEnabled(mState.active && !mBusy); }
  mSkip->setVisible(mState.active && !mState.splitActive);
  mContinue->setText(mState.splitActive && mState.canEditMessage ? tr("Commit Staged Piece") : tr("Continue"));
  mStep->setVisible(mState.active && mState.editPaused && mState.pauseKind != "author");
  mStep->setEnabled(mState.active && mState.editPaused && !mBusy && mState.planWarning.isEmpty());
  for (auto button : {mAnyway, mRestoreSplit}) { button->setVisible(mState.active && mState.splitActive && mState.splitMissing); button->setEnabled(!mBusy && mState.planWarning.isEmpty()); }
  if (!mState.planWarning.isEmpty()) { mContinue->setEnabled(false); mSkip->setEnabled(false); }
  mAmend->setVisible(mState.active && mState.editPaused && mState.pauseKind != "author"); mAmend->setEnabled(mState.active && mState.editPaused && !mState.conflicts && mState.planWarning.isEmpty() && !mBusy);
  mReload->setEnabled(!mBusy);
}
void InteractiveRebaseDialog::moveRow(int direction) {
  auto item = mTree->currentItem(); const int row = mTree->indexOfTopLevelItem(item), target = row + direction;
  if (!item || target < 0 || target >= mTree->topLevelItemCount()) return;
  { QSignalBlocker guard(mTree); mTree->takeTopLevelItem(row); mTree->insertTopLevelItem(target, item); mTree->setCurrentItem(item); }
  updateControls();
}
void InteractiveRebaseDialog::prepareAction(const QString &action, const QStringList &commits) {
  if (mPresetApplied || mWriting) return;
  mPreset = action == "modify" ? QString("edit") : action; mPresetIds = commits;
  if (!mBusy && !mPlan.entries.isEmpty()) applyPreset();
}
void InteractiveRebaseDialog::applyPreset() {
  if (mPreset.isEmpty() || mPresetApplied) return;
  mPresetApplied = true;
  if (!QStringList{"edit", "split", "reword", "author", "squash"}.contains(mPreset)) {
    mStatus->setText(tr("Choose a supported history action."));
    MainWindow::showOperationError(this, tr("Prepare Interactive Rebase"), mStatus->text(), mWorkdir);
    return;
  }
  QSet<QString> ids(mPresetIds.begin(), mPresetIds.end());
  if (ids.isEmpty() && mTree->topLevelItemCount()) ids.insert(mTree->topLevelItem(0)->data(0, IdRole).toString());
  QList<int> rows;
  for (int row = 0; row < mTree->topLevelItemCount(); ++row)
    if (ids.contains(mTree->topLevelItem(row)->data(0, IdRole).toString())) rows << row;
  if (rows.size() != ids.size() || (mPreset == "squash" && (rows.size() < 2 || rows.last() - rows.first() + 1 != rows.size()))) {
    mStatus->setText(tr("The selected commits must be present in this plan; Squash needs adjacent rows. Review or reorder the plan manually."));
    MainWindow::showOperationError(this, tr("Prepare Interactive Rebase"), mStatus->text(), mWorkdir);
    return;
  }
  for (int index = 0; index < rows.size(); ++index) {
    auto item = mTree->topLevelItem(rows[index]);
    const auto action = mPreset == "squash" && !index ? QString("pick") : mPreset;
    item->setData(0, ActionRole, action); item->setText(0, action);
  }
  if (!rows.isEmpty()) { mTree->setCurrentItem(mTree->topLevelItem(rows.first())); selectRow(); }
  updateControls();
}
void InteractiveRebaseDialog::start() {
  if (mBusy) return;
  QList<git::InteractiveRebaseEntry> entries;
  for (int row = 0; row < mTree->topLevelItemCount(); ++row) {
    auto item = mTree->topLevelItem(row); entries << git::InteractiveRebaseEntry{item->data(0, IdRole).toString(), item->data(0, ActionRole).toString(), item->data(0, MessageRole).toString(),
        item->data(0, NameRole).toString(), item->data(0, EmailRole).toString(), item->data(0, DateRole).toString()};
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
  if ((action == git::InteractiveRebase::Abort || action == git::InteractiveRebase::Skip || action == git::InteractiveRebase::ContinueAnyway) &&
      QMessageBox::question(this, tr("Interactive Rebase"), action == git::InteractiveRebase::Abort
          ? tr("Abort this native rebase and restore its original branch state?")
          : action == git::InteractiveRebase::Skip ? tr("Skip the current commit and discard its in-progress changes?")
          : tr("Continue even though the Split pieces omit original changes? Remaining drafts must first be staged or discarded."), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  const auto state = mState;
  mBusy = mWriting = true; updateControls();
  mWatcher.setFuture(QtConcurrent::run([state, action, message] { return git::InteractiveRebase::resume(state, action, message); }));
}
void InteractiveRebaseDialog::reject() { if (!mWriting) QDialog::reject(); }
void InteractiveRebaseDialog::closeEvent(QCloseEvent *event) { if (mWriting) event->ignore(); else QDialog::closeEvent(event); }
