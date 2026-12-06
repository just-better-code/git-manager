// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "NativeReplayDialog.h"
#include "MainWindow.h"
#include "git/Repository.h"
#include <QtConcurrent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>

namespace {
class ReplayCommitTree : public QTreeWidget {
public:
  explicit ReplayCommitTree(QWidget *parent) : QTreeWidget(parent) {
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
  }
protected:
  bool event(QEvent *event) override {
    if (event->type() == QEvent::ShortcutOverride) {
      auto key = static_cast<QKeyEvent *>(event);
      if (key->matches(QKeySequence::SelectAll) || key->matches(QKeySequence::Copy)) { event->accept(); return true; }
    }
    return QTreeWidget::event(event);
  }
  void keyPressEvent(QKeyEvent *event) override {
    if (event->matches(QKeySequence::SelectAll)) { selectAll(); event->accept(); return; }
    if (event->matches(QKeySequence::Copy)) {
      QStringList ids;
      for (int row = 0; row < topLevelItemCount(); ++row) if (topLevelItem(row)->isSelected()) ids << topLevelItem(row)->data(0, Qt::UserRole).toString();
      if (!ids.isEmpty()) QApplication::clipboard()->setText(ids.join('\n'));
      event->accept(); return;
    }
    QTreeWidget::keyPressEvent(event);
  }
};
}

NativeReplayDialog::NativeReplayDialog(const git::Repository &repo, bool reverting, const QStringList &ids, QWidget *parent)
    : QDialog(parent), mRoot(repo.workdir().path()), mReverting(reverting), mIds(ids) {
  setObjectName("NativeReplayDialog"); setAttribute(Qt::WA_DeleteOnClose); setWindowTitle(reverting ? tr("Revert Commits") : tr("Cherry-pick Commits")); resize(950, 700);
  auto layout = new QVBoxLayout(this);
  auto hint = new QLabel(tr("Review the execution order. Cherry-pick starts with ancestors; Revert starts with descendants. Ordering follows history topology, not commit dates. Merge commits use the selected mainline parent; ordinary commits use no mainline option. Native segments retain remaining steps across conflicts and reopening. This operation never starts an automatic Push."), this);
  hint->setWordWrap(true); layout->addWidget(hint);
  mTree = new ReplayCommitTree(this); mTree->setObjectName("ReplayCommits"); mTree->setHeaderLabels({tr("Order"), tr("Commit"), tr("Message"), tr("Parents (merge mainline choices)"), tr("Mainline")}); mTree->setRootIsDecorated(false); layout->addWidget(mTree, 1);
  auto options = new QHBoxLayout;
  mUp = new QPushButton(tr("Up"), this); mDown = new QPushButton(tr("Down"), this); options->addWidget(mUp); options->addWidget(mDown);
  options->addStretch(); options->addWidget(new QLabel(tr("Mainline parent for merge commits:"), this));
  mMainline = new QComboBox(this); mMainline->setObjectName("ReplayMainline"); options->addWidget(mMainline);
  connect(mMainline, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
    for (int row = 0; row < mTree->topLevelItemCount(); ++row) {
      auto item = mTree->topLevelItem(row); const bool merge = item->data(0, Qt::UserRole + 1).toBool();
      item->setText(4, merge ? tr("Parent %1").arg(mMainline->currentData().toInt()) : tr("Automatic (ordinary)"));
    }
  });
  mNoCommit = new QCheckBox(tr("Apply to Index and Working Tree without committing"), this); mNoCommit->setObjectName("ReplayNoCommit"); options->addWidget(mNoCommit); layout->addLayout(options);
  mStatus = new QLabel(this); mStatus->setObjectName("ReplayStatus"); mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText); layout->addWidget(mStatus);
  mOutput = new QPlainTextEdit(this); mOutput->setReadOnly(true); mOutput->setMaximumHeight(150); layout->addWidget(mOutput);
  auto commands = new QHBoxLayout;
  mReload = new QPushButton(tr("Reload"), this); mReload->setObjectName("ReplayReload"); commands->addWidget(mReload);
  mStart = new QPushButton(tr("Start"), this); mStart->setObjectName("ReplayStart"); commands->addWidget(mStart);
  mContinue = new QPushButton(tr("Continue"), this); mContinue->setObjectName("ReplayContinue"); commands->addWidget(mContinue);
  mSkip = new QPushButton(tr("Skip Current Commit…"), this); mSkip->setObjectName("ReplaySkip"); commands->addWidget(mSkip);
  mKeep = new QPushButton(tr("Keep Current State / Close Recovery…"), this); mKeep->setObjectName("ReplayKeepCurrent"); commands->addWidget(mKeep);
  mAbort = new QPushButton(tr("Abort Entire Batch…"), this); mAbort->setObjectName("ReplayAbort"); commands->addWidget(mAbort); commands->addStretch();
  auto close = new QPushButton(tr("Close"), this); commands->addWidget(close); layout->addLayout(commands);
  connect(close, &QPushButton::clicked, this, &NativeReplayDialog::reject);
  connect(mReload, &QPushButton::clicked, this, &NativeReplayDialog::reload);
  connect(mUp, &QPushButton::clicked, this, [this] { move(-1); }); connect(mDown, &QPushButton::clicked, this, [this] { move(1); });
  connect(mStart, &QPushButton::clicked, this, [this] { execute(true); });
  connect(mContinue, &QPushButton::clicked, this, [this] { requestAction(git::NativeReplay::Continue); });
  connect(mSkip, &QPushButton::clicked, this, [this] { requestAction(git::NativeReplay::Skip); });
  connect(mKeep, &QPushButton::clicked, this, [this] { requestAction(git::NativeReplay::KeepCurrent); });
  connect(mAbort, &QPushButton::clicked, this, [this] { requestAction(git::NativeReplay::Abort); });
  connect(&mWatcher, &QFutureWatcher<git::NativeReplayResult>::finished, this, [this] {
    const auto result = mWatcher.result(); mBusy = false; mState = result.state; mOutput->setPlainText(result.output);
    if (result.changed) emit repositoryChanged();
    if (!result.error.isEmpty()) { mStatus->setText(result.error); MainWindow::showOperationError(this, tr("Replay commits"), result.error, mRoot); }
    else mStatus->setText(mState.active ? (mState.conflicts ? tr("Resolve the conflicted files in Conflict Solver, then Reload or Continue here. Remaining commits are retained by Git.") : tr("Replay is paused. Continue to finish the remaining steps.")) : tr("Operation finished. Review Working Tree and Index before any further action."));
    updateControls();
  });
  reload();
}
NativeReplayDialog::~NativeReplayDialog() { disconnect(&mWatcher, nullptr, this, nullptr); }
void NativeReplayDialog::reject() { if (!mBusy) QDialog::reject(); }
void NativeReplayDialog::setSelection(bool reverting, const QStringList &ids) {
  if (ids.isEmpty() || mBusy || mState.active || git::NativeReplay::isActive(mRoot)) return;
  mReverting = reverting; mIds = ids; mOutput->clear(); reload();
}
void NativeReplayDialog::reload() {
  if (mBusy) return;
  mState = git::NativeReplay::inspect(mRoot, mReverting, mIds); mReverting = mState.reverting;
  setWindowTitle(mReverting ? tr("Revert Commits") : tr("Cherry-pick Commits"));
  mTree->clear(); int row = 1, commonParents = 0;
  for (const auto &entry : mState.entries) {
    auto item = new QTreeWidgetItem(mTree, {QString::number(row++), entry.id.left(12), entry.subject, entry.parents.join(" · ")}); item->setData(0, Qt::UserRole, entry.id);
    item->setData(0, Qt::UserRole + 1, entry.parents.size() > 1);
    if (entry.parents.size() > 1) commonParents = commonParents ? qMin(commonParents, int(entry.parents.size())) : entry.parents.size();
  }
  mTree->resizeColumnToContents(0); mTree->resizeColumnToContents(1); mTree->setColumnWidth(2, 300);
  mMainline->clear();
  if (!commonParents) mMainline->addItem(tr("Not needed"), 0);
  else for (int parent = 1; parent <= commonParents; ++parent) mMainline->addItem(tr("Parent %1 (all selected merges)").arg(parent), parent);
  mMainline->setCurrentIndex(qMax(0, mMainline->findData(mState.mainline)));
  mNoCommit->setChecked(mState.noCommit);
  if (!mState.error.isEmpty()) { mStatus->setText(mState.error); MainWindow::showOperationError(this, tr("Review replay"), mState.error, mRoot); }
  else mStatus->setText(mState.canKeepCurrent && !mState.noCommit
      ? tr("Native Git state is no longer present. Current HEAD: %1. Keep Current State closes only this recovery record; it does not apply remaining steps.").arg(mState.head)
      : mState.segmented && mState.segmentPhase == "empty" ? tr("The current revert step is already empty. Skip Current Commit consumes only this verified step and continues with the remaining commits.")
      : mState.active ? (mState.conflicts ? tr("Conflicts remain. Resolve and stage them, then Continue. Abort restores the original batch HEAD.") : tr("Pending replay found. Continue or Abort the complete batch.")) : tr("Review the list and options, then Start. The Mainline column shows the effective choice for each commit."));
  updateControls();
}
void NativeReplayDialog::updateControls() {
  const bool ready = !mBusy && mState.error.isEmpty();
  mStart->setEnabled(ready && !mState.active && !mState.entries.isEmpty() && mTree->topLevelItemCount());
  mContinue->setEnabled(ready && mState.active && (!mState.canKeepCurrent || mState.noCommit));
  mAbort->setEnabled(ready && mState.active && (!mState.canKeepCurrent || mState.noCommit || mState.head == mState.originalHead)); mReload->setEnabled(!mBusy);
  mSkip->setVisible(!mState.noCommit); mSkip->setEnabled(ready && mState.active && !mState.noCommit && !mState.canKeepCurrent);
  mKeep->setVisible(mState.canKeepCurrent); mKeep->setEnabled(ready && mState.canKeepCurrent);
  mMainline->setEnabled(ready && !mState.active); mNoCommit->setEnabled(ready && !mState.active && !mReverting);
  mUp->setEnabled(ready && !mState.active); mDown->setEnabled(ready && !mState.active);
}
void NativeReplayDialog::move(int direction) {
  if (mBusy || mState.active) return;
  const int row = mTree->indexOfTopLevelItem(mTree->currentItem()), next = row + direction;
  if (row < 0 || next < 0 || next >= mTree->topLevelItemCount()) return;
  auto item = mTree->takeTopLevelItem(row); mTree->insertTopLevelItem(next, item); mTree->setCurrentItem(item);
  for (int i = 0; i < mTree->topLevelItemCount(); ++i) mTree->topLevelItem(i)->setText(0, QString::number(i + 1));
}
void NativeReplayDialog::requestAction(git::NativeReplay::Action action) {
  if (mBusy) return;
  // Resolution happens in another window; refresh its actual Index first.
  mState = git::NativeReplay::inspect(mRoot);
  if (action == git::NativeReplay::KeepCurrent && QMessageBox::question(this, tr("Keep Current State and Close Recovery?"), tr("Current HEAD: %1\n\nRemove only the application's recovery record? HEAD, Index, Working Tree and refs will remain unchanged. Remaining replay steps will NOT be applied. Review your staged changes before committing.").arg(mState.head), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  if (action == git::NativeReplay::Abort && QMessageBox::question(this, tr("Abort Entire Replay Batch?"), tr("Restore the HEAD from before the batch and discard its staged resolutions? Unstaged edits to resolved or unrelated files must be saved first."), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  if (action == git::NativeReplay::Skip && QMessageBox::question(this, tr("Skip Current Commit?"), tr("Discard the current step and its resolution, then continue with the remaining commits? Commits already created by this batch will remain."), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  execute(false, action);
}
void NativeReplayDialog::execute(bool starting, git::NativeReplay::Action action) {
  if (mBusy) return;
  QStringList ids; for (int row = 0; row < mTree->topLevelItemCount(); ++row) ids << mTree->topLevelItem(row)->data(0, Qt::UserRole).toString();
  const auto review = mState; const auto mainline = mMainline->currentData().toInt(); const bool noCommit = mNoCommit->isChecked();
  mBusy = true; updateControls();
  mWatcher.setFuture(QtConcurrent::run([review, ids, mainline, noCommit, starting, action] { return starting ? git::NativeReplay::start(review, ids, mainline, noCommit) : git::NativeReplay::resume(review, action); }));
}
