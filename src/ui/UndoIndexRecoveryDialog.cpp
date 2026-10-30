// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "UndoIndexRecoveryDialog.h"
#include "MainWindow.h"
#include "git/Repository.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

UndoIndexRecoveryDialog::UndoIndexRecoveryDialog(const git::Repository &repo, QWidget *parent)
    : QDialog(parent), mWorkdir(repo.workdir().path()) {
  setObjectName("UndoIndexRecoveryDialog");
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("Recover Saved Staging"));
  setWindowModality(Qt::WindowModal);
  resize(920, 650);
  auto layout = new QVBoxLayout(this);
  auto description = new QLabel(tr("Undo Last Commit backups contain the entire previous Index, "
      "including committed content. Compare a backup with the current Index, then check the "
      "specific entries to restore. Working files, untracked files and history stay unchanged."), this);
  description->setWordWrap(true);
  layout->addWidget(description);
  mBackups = new QComboBox(this);
  mBackups->setObjectName("UndoIndexBackups");
  mBackups->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  layout->addWidget(mBackups);
  auto splitter = new QSplitter(Qt::Vertical, this);
  mPaths = new QTreeWidget(splitter);
  mPaths->setObjectName("UndoIndexPaths");
  mPaths->setHeaderLabels({tr("Index path — check to restore"), tr("Saved entry replaces current staging")});
  mPaths->setRootIsDecorated(false);
  mPaths->setSelectionMode(QAbstractItemView::SingleSelection);
  mPreview = new QPlainTextEdit(splitter);
  mPreview->setObjectName("UndoIndexPreview");
  mPreview->setReadOnly(true);
  mPreview->setLineWrapMode(QPlainTextEdit::NoWrap);
  mPreview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  splitter->setSizes({220, 320});
  layout->addWidget(splitter, 1);
  mStatus = new QLabel(this);
  mStatus->setObjectName("UndoIndexRecoveryStatus");
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  layout->addWidget(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  mReload = buttons->addButton(tr("Reload"), QDialogButtonBox::ActionRole);
  mReload->setObjectName("ReloadUndoIndexBackups");
  mRestore = buttons->addButton(tr("Restore Selected Staging"), QDialogButtonBox::ActionRole);
  mRestore->setObjectName("RestoreUndoIndexPaths");
  mRestore->setAutoDefault(false);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &UndoIndexRecoveryDialog::reject);
  connect(mReload, &QPushButton::clicked, this, &UndoIndexRecoveryDialog::reload);
  connect(mRestore, &QPushButton::clicked, this, &UndoIndexRecoveryDialog::confirm);
  connect(mBackups, &QComboBox::currentIndexChanged, this, &UndoIndexRecoveryDialog::inspect);
  connect(mPaths, &QTreeWidget::currentItemChanged, this, [this] { preview(); });
  connect(mPaths, &QTreeWidget::itemChanged, this, [this] {
    updateControls();
    if (!mBusy)
      mStatus->setText(tr("%1 differing entries; %2 selected to restore.")
          .arg(mSnapshot.entries.size()).arg(selectedPaths().size()));
  });
  reload();
}
UndoIndexRecoveryDialog::~UndoIndexRecoveryDialog() {
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
}
void UndoIndexRecoveryDialog::updateControls() {
  mBackups->setEnabled(!mBusy && mBackups->count());
  mPaths->setEnabled(!mBusy);
  mReload->setEnabled(!mBusy);
  const auto paths = selectedPaths();
  mRestore->setEnabled(!mBusy && !paths.isEmpty());
  mRestore->setText(paths.isEmpty() ? tr("Restore Selected Staging")
                                  : tr("Restore Selected Staging (%1)").arg(paths.size()));
  mRestore->setMinimumWidth(mRestore->sizeHint().width());
}
QStringList UndoIndexRecoveryDialog::selectedPaths() const {
  QStringList paths;
  for (int i = 0; i < mPaths->topLevelItemCount(); ++i) {
    const auto item = mPaths->topLevelItem(i);
    if (item->checkState(0) == Qt::Checked) paths << item->data(0, Qt::UserRole).toString();
  }
  return paths;
}
void UndoIndexRecoveryDialog::reload() {
  const auto generation = ++mGeneration;
  ++mPreviewGeneration;
  mBusy = true; mSnapshot = {};
  mPaths->clear(); mPreview->clear();
  mStatus->setText(tr("Looking for this worktree's saved Index backups…"));
  updateControls();
  const auto previous = mBackups->currentData().toString();
  const auto workdir = mWorkdir;
  auto worker = new QFutureWatcher<git::UndoIndexRecoveryResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker, generation, previous] {
    const auto result = worker->result(); worker->deleteLater();
    if (generation != mGeneration) return;
    {
      const QSignalBlocker block(mBackups);
      mBackups->clear();
      for (const auto &backup : result.backups)
        mBackups->addItem(tr("%1 — %2 (%3 bytes)").arg(backup.modified.toLocalTime().toString(Qt::ISODate),
            QFileInfo(backup.path).fileName()).arg(backup.size), backup.path);
      const int index = mBackups->findData(previous);
      if (index >= 0) mBackups->setCurrentIndex(index);
    }
    mBusy = false;
    if (!result.ok()) { mStatus->setText(result.error); updateControls(); MainWindow::showOperationError(this, tr("Read Saved Staging Backups"), result.error, mWorkdir); }
    else if (result.backups.isEmpty()) {
      mStatus->setText(tr("No saved Undo Last Commit Index backups exist for this worktree."));
      updateControls();
    } else inspect();
  });
  worker->setFuture(QtConcurrent::run([workdir] { return git::UndoIndexRecovery::list(workdir); }));
}
void UndoIndexRecoveryDialog::inspect() {
  if (mBackups->currentIndex() < 0) return;
  const auto generation = ++mGeneration;
  ++mPreviewGeneration;
  mBusy = true; mSnapshot = {};
  mPaths->clear(); mPreview->clear();
  mStatus->setText(tr("Comparing the saved and current Index…"));
  updateControls();
  const auto workdir = mWorkdir, path = mBackups->currentData().toString();
  auto worker = new QFutureWatcher<git::UndoIndexRecoveryResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker, generation] {
    const auto result = worker->result(); worker->deleteLater();
    if (generation != mGeneration) return;
    mBusy = false;
    if (!result.ok()) { mStatus->setText(result.error); MainWindow::showOperationError(this, tr("Compare Saved Staging"), result.error, mWorkdir); }
    else {
      mSnapshot = result.snapshot;
      const QSignalBlocker block(mPaths);
      for (const auto &entry : mSnapshot.entries) {
        const auto effect = !entry.savedExists ? tr("Remove from Index; keep working file")
            : !entry.currentExists ? tr("Restore into Index")
            : entry.savedId != entry.currentId ? tr("Replace staged content and saved flags")
                                              : tr("Restore saved mode or index flags");
        auto item = new QTreeWidgetItem(mPaths, {entry.path, effect});
        item->setData(0, Qt::UserRole, entry.path);
        item->setCheckState(0, Qt::Unchecked);
      }
      mPaths->resizeColumnToContents(0);
      mStatus->setText(mSnapshot.entries.isEmpty() ? tr("The saved Index matches current staging.")
          : tr("%1 differing entries. Nothing is selected for restore.").arg(mSnapshot.entries.size()));
    }
    updateControls();
    if (mPaths->topLevelItemCount()) mPaths->setCurrentItem(mPaths->topLevelItem(0));
  });
  worker->setFuture(QtConcurrent::run([workdir, path] { return git::UndoIndexRecovery::inspect(workdir, path); }));
}
void UndoIndexRecoveryDialog::preview() {
  const auto generation = ++mPreviewGeneration;
  const auto item = mPaths->currentItem();
  if (!item || mSnapshot.backupPath.isEmpty()) { mPreview->clear(); return; }
  const auto path = item->data(0, Qt::UserRole).toString();
  const auto snapshot = mSnapshot;
  mPreview->setPlainText(tr("Loading Index comparison…"));
  auto worker = new QFutureWatcher<git::UndoIndexRecoveryResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker, generation] {
    const auto result = worker->result(); worker->deleteLater();
    if (generation == mPreviewGeneration) {
      mPreview->setPlainText(result.ok() ? result.preview : result.error);
      if (!result.ok()) MainWindow::showOperationError(this, tr("Preview Saved Staging"), result.error, mWorkdir);
    }
  });
  worker->setFuture(QtConcurrent::run([snapshot, path] { return git::UndoIndexRecovery::preview(snapshot, path); }));
}
void UndoIndexRecoveryDialog::confirm() {
  const auto paths = selectedPaths();
  if (mBusy || paths.isEmpty()) return;
  const auto snapshot = mSnapshot;
  mBusy = true; updateControls();
  auto confirm = new QMessageBox(QMessageBox::Warning, tr("Recover Saved Staging"),
      tr("Replace current staging for %1 selected paths with the saved Index entries?").arg(paths.size()),
      QMessageBox::Cancel, this);
  confirm->setObjectName("UndoIndexRecoveryConfirmation");
  confirm->setAttribute(Qt::WA_DeleteOnClose);
  confirm->setDefaultButton(QMessageBox::Cancel);
  confirm->setInformativeText(tr("Entries absent from the backup will be removed from the Index. "
      "Other current staging is preserved. Working files, untracked files, HEAD and references "
      "are unchanged. The backup is retained."));
  confirm->setDetailedText(paths.join('\n'));
  auto restore = confirm->addButton(tr("Restore Selected Staging"), QMessageBox::AcceptRole);
  restore->setObjectName("ConfirmUndoIndexRecovery");
  connect(confirm, &QMessageBox::finished, this, [this, confirm, restore, snapshot, paths] {
    if (confirm->clickedButton() == restore) this->restore(snapshot, paths);
    else { mBusy = false; updateControls(); }
  });
  confirm->open();
}
void UndoIndexRecoveryDialog::restore(const git::UndoIndexRecoverySnapshot &snapshot, const QStringList &paths) {
  mWriting = true;
  mStatus->setText(tr("Restoring the selected Index entries…"));
  auto worker = new QFutureWatcher<git::UndoIndexRecoveryResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker] {
    const auto result = worker->result(); worker->deleteLater();
    mWriting = mBusy = false;
    if (result.ok() && result.changed) { emit stagingRestored(); accept(); }
    else { mStatus->setText(result.error); updateControls(); if (!result.ok()) MainWindow::showOperationError(this, tr("Restore Saved Staging"), result.error, mWorkdir); }
  });
  worker->setFuture(QtConcurrent::run([snapshot, paths] { return git::UndoIndexRecovery::restore(snapshot, paths); }));
}
void UndoIndexRecoveryDialog::reject() { if (!mWriting) QDialog::reject(); }
void UndoIndexRecoveryDialog::closeEvent(QCloseEvent *event) {
  if (mWriting) event->ignore();
  else QDialog::closeEvent(event);
}
