// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ResetDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "git/Reference.h"
#include "ui/CommitGraphPicker.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>

ResetDialog::ResetDialog(const git::Repository &repo, QWidget *parent)
    : QDialog(parent), mRepo(repo) {
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName("ResetDialog");
  setWindowTitle(tr("Reset"));
  setModal(true);
  resize(900, 650);
  const auto head = repo.head();
  if (head.isValid()) {
    mHead = head.target().id().toString();
    mBranch = head.qualifiedName();
  }
  auto layout = new QVBoxLayout(this);
  auto description = new QLabel(repo.isHeadDetached()
      ? tr("Move detached HEAD to the selected commit. No branch reference will move.")
      : tr("Move the current branch '%1' to the selected commit.").arg(head.name(false)), this);
  description->setWordWrap(true);
  layout->addWidget(description);
  mPicker = new CommitGraphPicker(repo, this);
  layout->addWidget(mPicker, 1);
  mMode = new QComboBox(this);
  mMode->setObjectName("ResetMode");
  mMode->addItem(tr("Soft — keep Index and Working Tree"), int(GIT_RESET_SOFT));
  mMode->addItem(tr("Mixed — reset Index, keep Working Tree"), int(GIT_RESET_MIXED));
  mMode->addItem(tr("Hard — reset Index and tracked Working Tree files"), int(GIT_RESET_HARD));
  mMode->setCurrentIndex(1);
  layout->addWidget(mMode);
  mEffects = new QLabel(this);
  mEffects->setObjectName("ResetConsequences");
  mEffects->setWordWrap(true);
  layout->addWidget(mEffects);
  mStatus = new QLabel(this);
  mStatus->setObjectName("ResetStatus");
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  layout->addWidget(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  mReset = buttons->addButton(tr("Reset"), QDialogButtonBox::ActionRole);
  mReset->setObjectName("ResetToTarget");
  mReset->setAutoDefault(false);
  connect(buttons, &QDialogButtonBox::rejected, this, &ResetDialog::reject);
  connect(mReset, &QPushButton::clicked, this, &ResetDialog::choose);
  connect(mMode, &QComboBox::currentIndexChanged, this, &ResetDialog::update);
  connect(mPicker, &CommitGraphPicker::targetChanged, this, &ResetDialog::update);
  layout->addWidget(buttons);
  if (head.isValid()) mPicker->setCommit(head.target());
  update();
}
ResetDialog::~ResetDialog() {
  for (auto child : findChildren<QObject *>())
    disconnect(child, nullptr, this, nullptr);
}
void ResetDialog::setCommit(const git::Commit &commit) { mPicker->setCommit(commit); update(); }
git::Commit ResetDialog::target() const { return mPicker->target(); }
git_reset_t ResetDialog::mode() const { return git_reset_t(mMode->currentData().toInt()); }
bool ResetDialog::headUnchanged() const {
  const auto head = mRepo.head();
  return head.isValid() && head.qualifiedName() == mBranch &&
         head.target().id().toString() == mHead;
}
void ResetDialog::update() {
  QString text;
  switch (mode()) {
  case GIT_RESET_SOFT:
    text = tr("Only HEAD moves. Current staged content stays in the Index; working files "
              "keep their exact current content. Differences from the target become staged."); break;
  case GIT_RESET_MIXED:
    text = tr("HEAD moves and the Index is replaced with the target commit, clearing current staging. "
              "Working files keep their exact current content, so differences become unstaged. "
              "Staged-only content that is absent from working files is discarded from the Index."); break;
  case GIT_RESET_HARD:
    text = tr("HEAD, the Index and tracked working files are replaced with the target commit. "
              "Current staged and unstaged changes to tracked files are discarded. "
              "Untracked and ignored files are kept; a path collision blocks the reset."); break;
  }
  mEffects->setText(text + '\n' + tr("Commits may become unreachable from this branch. No remote is changed."));
  mReset->setEnabled(!mBusy && target().isValid() && headUnchanged());
  if (!mBusy && !headUnchanged())
    mStatus->setText(tr("HEAD or the current branch changed. Reopen Reset before continuing."));
}
void ResetDialog::setBusy(bool busy) {
  mBusy = busy;
  mPicker->setEnabled(!busy);
  mMode->setEnabled(!busy);
  update();
}
void ResetDialog::choose() {
  update();
  if (!mReset->isEnabled()) return;
  const auto id = target().id().toString();
  const auto ref = mPicker->reference();
  const auto name = ref.isValid() ? ref.qualifiedName() : QString();
  const auto workdir = mRepo.workdir().path();
  const auto selectedMode = mode();
  setBusy(true);
  mStatus->setText(tr("Checking the selected reset…"));
  auto worker = new QFutureWatcher<git::ResetResult>(this);
  connect(worker, &QFutureWatcher<git::ResetResult>::finished, this, [this, worker] {
    const auto result = worker->result();
    worker->deleteLater();
    if (!result.ok() || !headUnchanged() || result.snapshot.head != mHead) {
      setBusy(false);
      mStatus->setText(result.ok() ? tr("HEAD changed. Reopen Reset before continuing.") : result.error);
      MainWindow::showOperationError(this, tr("Prepare Reset"), mStatus->text(), mRepo.workdir().path());
      return;
    }
    const auto snapshot = result.snapshot;
    if (snapshot.mode != GIT_RESET_HARD) { apply(snapshot); return; }
    auto confirm = new QMessageBox(QMessageBox::Warning, tr("Hard Reset"),
        tr("Discard current staged and unstaged changes to tracked files and reset to %1?")
            .arg(snapshot.target.left(12)), QMessageBox::Cancel, this);
    confirm->setObjectName("HardResetConfirmation");
    confirm->setAttribute(Qt::WA_DeleteOnClose);
    confirm->setInformativeText(mEffects->text());
    auto reset = confirm->addButton(tr("Hard Reset"), QMessageBox::DestructiveRole);
    reset->setObjectName("ConfirmHardReset");
    confirm->setDefaultButton(QMessageBox::Cancel);
    connect(confirm, &QMessageBox::finished, this, [this, confirm, reset, snapshot] {
      if (confirm->clickedButton() == reset) apply(snapshot);
      else { setBusy(false); mStatus->clear(); }
    });
    confirm->open();
  });
  worker->setFuture(QtConcurrent::run([workdir, id, selectedMode, name] {
    return git::ResetWorkflow::inspect(workdir, id, selectedMode, name);
  }));
}
void ResetDialog::apply(const git::ResetSnapshot &snapshot) {
  if (auto view = RepoView::parentView(this); view && view->nativeReplayActive()) {
    setBusy(false); hide(); view->routeNativeReplayOwner(tr("Reset")); return;
  }
  mStatus->setText(tr("Resetting…"));
  auto worker = new QFutureWatcher<git::ResetResult>(this);
  connect(worker, &QFutureWatcher<git::ResetResult>::finished, this, [this, worker] {
    const auto result = worker->result();
    worker->deleteLater();
    emit resetFinished(result.error, result.attempted);
    setBusy(false);
    if (result.ok()) accept();
    else mStatus->setText(result.error + (result.attempted
        ? '\n' + tr("Git may have applied part of the reset. Review the refreshed repository state.")
        : QString()));
  });
  worker->setFuture(QtConcurrent::run([snapshot] { return git::ResetWorkflow::apply(snapshot); }));
}
void ResetDialog::reject() { if (!mBusy) QDialog::reject(); }
void ResetDialog::closeEvent(QCloseEvent *event) {
  if (mBusy) event->ignore();
  else QDialog::closeEvent(event);
}
