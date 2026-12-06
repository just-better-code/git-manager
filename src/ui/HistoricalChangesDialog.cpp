// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "HistoricalChangesDialog.h"
#include "ConflictSolverDialog.h"
#include "DialogParent.h"
#include "MainWindow.h"
#include "RepoView.h"
#include "git/Index.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {
QString quoted(const QString &value) {
  return QString::fromUtf8(QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact));
}
QString statePreview(const git::HistoricalChangesPending &p, bool includeOriginal = false) {
  auto branch = p.targetBranch;
  if (branch.startsWith("refs/heads/")) branch.remove(0, 11);
  QString text = HistoricalChangesDialog::tr("Commit: %1\nBranch: %2\nSelected files: %3\n\n")
      .arg(p.source.left(12), branch).arg(p.paths.size());
  const auto appendFiles = [&text](const QList<git::HistoricalPathState> &files) {
    for (const auto &file : files) {
      text += quoted(file.path) + '\n';
      if (!file.exists) text += HistoricalChangesDialog::tr("File deleted\n");
      else if (file.symbolicLink) text += HistoricalChangesDialog::tr("Symbolic link to: %1\n").arg(QString::fromUtf8(file.bytes));
      else {
        constexpr int previewLimit = 256 * 1024;
        const auto preview = file.bytes.left(previewLimit);
        if (preview.contains('\0') || QString::fromUtf8(preview).toUtf8() != preview)
          text += HistoricalChangesDialog::tr("Binary file (%1 bytes)\n").arg(file.bytes.size());
        else text += QString::fromUtf8(preview) + '\n';
        if (file.bytes.size() > previewLimit)
          text += HistoricalChangesDialog::tr("Preview shortened. The complete file is retained.\n");
      }
      text += '\n';
    }
  };
  text += HistoricalChangesDialog::tr("Current working result\n\n");
  appendFiles(p.current);
  if (includeOriginal) {
    text += HistoricalChangesDialog::tr("Original files to restore\n\n");
    appendFiles(p.original);
  }
  return text;
}
bool conflicted(const git::HistoricalPathState &file) {
  for (const auto &record : file.indexRecords.split('\0')) {
    if (record.isEmpty()) continue;
    const auto fields = record.left(record.indexOf('\t')).split(' ');
    if (fields.size() == 4 && fields[3] != "0") return true;
  }
  return false;
}
}

HistoricalChangesDialog::HistoricalChangesDialog(RepoView *view, const QString &source,
    const QStringList &paths, QWidget *parent)
    : QDialog(parent ? parent : operationDialogParent(view)), mView(view), mRoot(view->repo().workdir().path()),
      mSource(source), mPaths(paths) {
  setObjectName("HistoricalChangesDialog"); setWindowTitle(tr("Cherry-pick Selected Changes"));
  setAttribute(Qt::WA_DeleteOnClose); resize(800, 600);
  auto layout = new QVBoxLayout(this);
  mSummary = new QLabel(this); mSummary->setTextFormat(Qt::PlainText); mSummary->setWordWrap(true); layout->addWidget(mSummary);
  mMainline = new QComboBox(this); mMainline->setObjectName("HistoricalMainline"); mMainline->hide(); layout->addWidget(mMainline);
  mPreview = new QPlainTextEdit(this); mPreview->setObjectName("HistoricalChangesPreview"); mPreview->setReadOnly(true); layout->addWidget(mPreview);
  auto buttons = new QDialogButtonBox(this);
  mStart = buttons->addButton(tr("Apply Selected Changes"), QDialogButtonBox::ActionRole); mStart->setObjectName("HistoricalStart");
  mResolve = buttons->addButton(tr("Resolve Next Conflict…"), QDialogButtonBox::ActionRole); mResolve->setObjectName("HistoricalResolve");
  mComplete = buttons->addButton(tr("Complete"), QDialogButtonBox::ActionRole); mComplete->setObjectName("HistoricalComplete");
  mAbort = buttons->addButton(tr("Abort…"), QDialogButtonBox::DestructiveRole); mAbort->setObjectName("HistoricalAbort");
  mRefresh = buttons->addButton(tr("Refresh"), QDialogButtonBox::ActionRole); mRefresh->setObjectName("HistoricalRefresh");
  mClose = buttons->addButton(QDialogButtonBox::Close); layout->addWidget(buttons);
  connect(mRefresh, &QPushButton::clicked, this, [this] { if (mBusy) return; if (git::HistoricalChanges::pending(mRoot).active) showRecovery(); else inspect(); });
  connect(mClose, &QPushButton::clicked, this, &QDialog::reject);
  connect(mMainline, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { inspect(); });
  connect(mStart, &QPushButton::clicked, this, [this] { const auto reviewed = mReview; run([reviewed] { return git::HistoricalChanges::apply(reviewed); }); });
  connect(mResolve, &QPushButton::clicked, this, [this] {
    if (!mView || mBusy || mView->isRepositoryOperationRunning()) return;
    const auto p = git::HistoricalChanges::pending(mRoot);
    if (!p.ok()) { MainWindow::showOperationError(this, tr("Historical changes"), p.error, mRoot); return; }
    for (const auto &file : p.current) if (conflicted(file)) {
      auto solver = new ConflictSolverDialog(mView->repo(), file.path, this);
      solver->setAttribute(Qt::WA_DeleteOnClose);
      connect(solver, &QDialog::finished, this, [this] { showRecovery(); emit repositoryChanged(); });
      solver->open(); return;
    }
    showRecovery();
  });
  connect(mComplete, &QPushButton::clicked, this, [this] {
    const auto reviewed = git::HistoricalChanges::pending(mRoot);
    run([reviewed] { return git::HistoricalChanges::complete(reviewed); });
  });
  connect(mAbort, &QPushButton::clicked, this, [this] {
    const auto reviewed = git::HistoricalChanges::pending(mRoot);
    if (!reviewed.ok()) { MainWindow::showOperationError(this, tr("Abort historical changes"), reviewed.error, mRoot); return; }
    auto confirmation = new QDialog(this); confirmation->setObjectName("HistoricalAbortConfirmation");
    confirmation->setWindowTitle(tr("Abort Selected Historical Changes")); confirmation->setAttribute(Qt::WA_DeleteOnClose);
    auto contents = new QVBoxLayout(confirmation);
    auto explanation = new QLabel(tr("Restore the original versions and staging of ONLY the paths below? This discards their current edits, including manual conflict resolutions. Other files and staging are kept. The current owned state was captured for this confirmation and will be checked again before restoring."), confirmation);
    explanation->setWordWrap(true); contents->addWidget(explanation);
    auto current = new QPlainTextEdit(confirmation); current->setObjectName("HistoricalAbortOwnedState"); current->setReadOnly(true); current->setPlainText(statePreview(reviewed, true)); contents->addWidget(current);
    auto controls = new QDialogButtonBox(QDialogButtonBox::Discard | QDialogButtonBox::Cancel, confirmation);
    controls->button(QDialogButtonBox::Discard)->setText(tr("Restore Original Selected Files")); contents->addWidget(controls);
    controls->button(QDialogButtonBox::Discard)->setObjectName("HistoricalAbortConfirm");
    connect(controls->button(QDialogButtonBox::Discard), &QPushButton::clicked, confirmation, &QDialog::accept);
    connect(controls, &QDialogButtonBox::rejected, confirmation, &QDialog::reject);
    connect(confirmation, &QDialog::accepted, this, [this, reviewed] { run([reviewed] { return git::HistoricalChanges::abort(reviewed); }); });
    confirmation->resize(760, 560); confirmation->open();
  });
  if (view->isRepositoryOperationRunning()) {
    mSummary->setText(tr("Wait for the current repository operation to finish, then reopen this dialog."));
    for (auto button : {mStart, mResolve, mComplete, mAbort}) button->setEnabled(false);
  } else if (git::HistoricalChanges::pending(mRoot).active || source.isEmpty()) showRecovery();
  else inspect();
}

void HistoricalChangesDialog::inspect() {
  if (mBusy || !mView) return;
  mBusy = true; mSummary->setText(tr("Preparing the exact selected parent-to-commit changes…"));
  for (auto button : {mStart, mResolve, mComplete, mAbort}) button->setEnabled(false);
  mMainline->setEnabled(false);
  const auto root = mRoot, source = mSource; const auto paths = mPaths; const int parent = mMainline->currentData().toInt();
  auto watcher = new QFutureWatcher<git::HistoricalChangesReview>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
    mReview = watcher->result(); watcher->deleteLater(); mBusy = false; mMainline->setEnabled(true);
    mResolve->hide(); mComplete->hide(); mAbort->hide(); mStart->show();
    if (mReview.parents.size() > 1) {
      QSignalBlocker block(mMainline);
      if (mMainline->count() == 0) {
        mMainline->addItem(tr("Choose the merge mainline parent…"), 0);
        for (int i = 0; i < mReview.parents.size(); ++i) mMainline->addItem(tr("Parent %1 — %2").arg(i + 1).arg(mReview.parents[i]), i + 1);
      }
      mMainline->show();
    }
    mStart->setEnabled(mReview.ok() && !mReview.patch.isEmpty());
    mSummary->setText(!mReview.ok() ? mReview.error : mReview.patch.isEmpty() ? tr("The selected source has no changes for these paths.") :
        tr("Apply the selected delta into Index and Working without creating a commit. Selected target files must be clean; other local changes are kept.\nSource: %1\nBase: %2\nTarget: %3 at %4\nPaths:\n%5")
          .arg(mReview.source, mReview.base, mReview.targetBranch, mReview.targetHead, mReview.paths.join('\n')));
    mPreview->setPlainText(QString::fromUtf8(mReview.patch));
    if (!mReview.ok() && !(mReview.parents.size() > 1 && mMainline->currentData().toInt() == 0))
      MainWindow::showOperationError(this, tr("Cherry-pick Selected Changes"), mReview.error, mRoot);
  });
  watcher->setFuture(QtConcurrent::run([root, source, paths, parent] { return git::HistoricalChanges::inspect(root, source, paths, parent); }));
}

void HistoricalChangesDialog::showRecovery() {
  const auto p = git::HistoricalChanges::pending(mRoot);
  mStart->hide(); mMainline->hide(); mResolve->show(); mComplete->show(); mAbort->show();
  mResolve->setEnabled(p.active && p.ok() && p.hasConflicts);
  mComplete->setEnabled(p.active && p.ok() && !p.hasConflicts);
  mAbort->setEnabled(p.active && p.ok());
  mComplete->setText(p.phase == "partial" || p.phase == "prepared" ? tr("Keep Current Staged Result") : tr("Complete"));
  mSummary->setText(!p.ok() ? p.error : !p.active ? tr("No historical-changes recovery is active.") : p.hasConflicts
      ? tr("Selected changes have conflicts. Resolve and stage them, then Complete. Abort restores only the reviewed owned paths; closing keeps recovery available.")
      : p.phase == "partial" || p.phase == "prepared" ? tr("The operation stopped before completion. Some source changes may not have been applied. Review the current selected result below. Keep Current Staged Result explicitly retains that result without creating a commit; Abort restores the original owned files. Closing keeps recovery available.")
      : tr("The selected result is available in Index and Working. Complete keeps it without creating a commit. Abort restores only the owned paths. Closing keeps recovery available."));
  mPreview->setPlainText(p.active && p.ok() ? statePreview(p) : QString());
}

void HistoricalChangesDialog::run(const std::function<git::HistoricalChangesResult()> &operation) {
  if (mBusy || !mView) return;
  if (mView->isRepositoryOperationRunning()) {
    MainWindow::showOperationError(this, tr("Historical changes"), tr("Wait for the current repository operation to finish."), mRoot); return;
  }
  mBusy = true; setWindowModality(Qt::WindowModal);
  for (auto button : {mStart, mResolve, mComplete, mAbort, mClose, mRefresh}) button->setEnabled(false);
  auto watcher = new QFutureWatcher<git::HistoricalChangesResult>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
    const auto result = watcher->result(); watcher->deleteLater(); mBusy = false; setWindowModality(Qt::NonModal); mClose->setEnabled(true); mRefresh->setEnabled(true); finish(result);
  });
  watcher->setFuture(QtConcurrent::run(operation));
}
void HistoricalChangesDialog::finish(const git::HistoricalChangesResult &result) {
  if (mView && result.changed) {
    mView->repo().index().reload();
    emit mView->repo().notifier()->indexChanged(result.paths, false);
    emit mView->repo().notifier()->workdirChanged();
  }
  emit repositoryChanged();
  if (!result.ok()) MainWindow::showOperationError(this, tr("Historical changes"), result.error +
      (result.recovery.active ? tr("\nThe original selected files and staging remain available in recovery.") : QString()), mRoot);
  if (result.status == git::HistoricalChangesResult::Completed || result.status == git::HistoricalChangesResult::Aborted) { accept(); return; }
  if (git::HistoricalChanges::pending(mRoot).active) showRecovery(); else inspect();
}
void HistoricalChangesDialog::reject() { if (!mBusy) QDialog::reject(); }
void HistoricalChangesDialog::closeEvent(QCloseEvent *event) { if (mBusy) event->ignore(); else QDialog::closeEvent(event); }
