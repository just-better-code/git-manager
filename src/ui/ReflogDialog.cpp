// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ReflogDialog.h"
#include "RepoView.h"
#include "MainWindow.h"
#include "BranchNameInput.h"
#include "log/LogEntry.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

ReflogDialog::ReflogDialog(RepoView *owner) : QDialog(owner), mOwner(owner), mDirectory(owner->repo().workdir().path()) {
  setObjectName("ReflogRecoveryDialog"); setWindowTitle(tr("Reflog / Recover Commits"));
  setAttribute(Qt::WA_DeleteOnClose); resize(1040, 700);
  auto layout = new QVBoxLayout(this);
  auto description = new QLabel(tr("Find commits from branch and worktree HEAD reflogs, including commits removed by Reset or Undo. Recovery creates a new branch; working files and staging stay unchanged. Pruned objects cannot be recovered here."), this);
  description->setWordWrap(true); layout->addWidget(description);
  mSearch = new QLineEdit(this); mSearch->setObjectName("ReflogSearch"); mSearch->setPlaceholderText(tr("Search commit OID, source, action or author")); mSearch->setClearButtonEnabled(true); layout->addWidget(mSearch);
  auto splitter = new QSplitter(Qt::Vertical, this);
  mTree = new QTreeWidget(splitter); mTree->setObjectName("ReflogEntries");
  mTree->installEventFilter(this);
  mTree->setRootIsDecorated(false); mTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mTree->setHeaderLabels({tr("Commit"), tr("Source"), tr("Action"), tr("Time"), tr("State")});
  mTree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
  mTree->setColumnWidth(0, 115); mTree->setColumnWidth(1, 220); mTree->setColumnWidth(3, 150);
  mDetails = new QPlainTextEdit(splitter); mDetails->setObjectName("ReflogCommitDetails"); mDetails->setReadOnly(true);
  splitter->setSizes({400, 180}); layout->addWidget(splitter, 1);
  mStatus = new QLabel(this); mStatus->setObjectName("ReflogStatus"); mStatus->setWordWrap(true); layout->addWidget(mStatus);
  auto row = new QHBoxLayout;
  mOpen = new QPushButton(tr("Open in Journal"), this); mOpen->setObjectName("OpenReflogCommit");
  mRecover = new QPushButton(tr("Recover on New Branch…"), this); mRecover->setObjectName("RecoverReflogCommit");
  mCopy = new QPushButton(tr("Copy OID"), this); mCopy->setObjectName("CopyReflogOid");
  mRefresh = new QPushButton(tr("Refresh"), this); mOlder = new QPushButton(tr("Load Older"), this);
  for (auto button : {mOpen, mRecover, mCopy, mRefresh, mOlder}) row->addWidget(button);
  row->addStretch(); layout->addLayout(row);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this); layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &ReflogDialog::reject);
  connect(mSearch, &QLineEdit::textChanged, this, &ReflogDialog::filter);
  connect(mTree, &QTreeWidget::itemSelectionChanged, this, &ReflogDialog::selectionChanged);
  connect(mTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *, int) { openCommit(); });
  connect(mOpen, &QPushButton::clicked, this, &ReflogDialog::openCommit);
  connect(mRecover, &QPushButton::clicked, this, &ReflogDialog::recover);
  connect(mCopy, &QPushButton::clicked, this, &ReflogDialog::copy);
  connect(mRefresh, &QPushButton::clicked, this, &ReflogDialog::reload);
  connect(mOlder, &QPushButton::clicked, this, [this] { mLimit = qMin(32000, mLimit * 4); reload(); });
  reload();
}
bool ReflogDialog::eventFilter(QObject *watched, QEvent *event) {
  if (watched == mTree && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
    auto key = static_cast<QKeyEvent *>(event);
    const bool copyKey = key->matches(QKeySequence::Copy), allKey = key->matches(QKeySequence::SelectAll);
    const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    if (copyKey || allKey || enter) {
      if (event->type() == QEvent::KeyPress && !mBusy) {
        if (copyKey) copy(); else if (allKey) mTree->selectAll(); else openCommit();
      }
      event->accept(); return true;
    }
  }
  return QDialog::eventFilter(watched, event);
}
const git::ReflogEntry *ReflogDialog::selected() const {
  const auto items = mTree->selectedItems();
  if (items.size() != 1) return nullptr;
  const auto row = items.first()->data(0, Qt::UserRole).toInt();
  return row >= 0 && row < mSnapshot.entries.size() ? &mSnapshot.entries[row] : nullptr;
}
void ReflogDialog::busy(bool value) {
  mBusy = value; mRefresh->setEnabled(!value); mOlder->setEnabled(!value && mSnapshot.truncated && mLimit < 32000);
  mSearch->setEnabled(!value); mTree->setEnabled(!value);
  const auto entry = selected();
  mRecover->setEnabled(!value && entry && entry->available); mOpen->setEnabled(!value && entry && entry->available && mOwner);
  mCopy->setEnabled(!value && !mTree->selectedItems().isEmpty());
}
void ReflogDialog::reload() {
  if (mBusy) return;
  ++mGeneration; busy(true); mStatus->setText(tr("Reading recovery entries…"));
  auto worker = new QFutureWatcher<git::ReflogSnapshot>(this);
  connect(worker, &QFutureWatcher<git::ReflogSnapshot>::finished, this, [this, worker] {
    mSnapshot = worker->result(); worker->deleteLater(); mTree->clear();
    for (int i = 0; i < mSnapshot.entries.size(); ++i) {
      const auto &entry = mSnapshot.entries[i];
      auto item = new QTreeWidgetItem(mTree, {entry.oid.left(12), LogEntry::sanitizedText(entry.source), LogEntry::sanitizedText(entry.action), entry.time.isValid() ? entry.time.toLocalTime().toString("yyyy-MM-dd HH:mm:ss") : QString(), entry.available ? tr("Available") : tr("Unavailable / pruned")});
      item->setData(0, Qt::UserRole, i); item->setToolTip(0, entry.oid);
    }
    busy(false); filter();
    mStatus->setText(mSnapshot.error.isEmpty() ? tr("%n recovery entries. Select a commit to inspect it.", nullptr, mSnapshot.entries.size()) : tr("Recovery inspection failed."));
    if (mSnapshot.truncated) mStatus->setText(mStatus->text() + ' ' + tr("Older records are omitted; use Load Older. The total list is limited to 20,000 entries."));
    if (!mSnapshot.warning.isEmpty()) mStatus->setText(mStatus->text() + ' ' + mSnapshot.warning);
    if (!mSnapshot.error.isEmpty()) MainWindow::showOperationError(this, tr("Read Reflog"), mSnapshot.error, mDirectory);
  });
  const auto directory = mDirectory; const auto limit = mLimit;
  worker->setFuture(QtConcurrent::run([directory, limit] { return git::ReflogRecovery::inspect(directory, limit); }));
}
void ReflogDialog::filter() {
  const auto query = mSearch->text().trimmed();
  for (int i = 0; i < mTree->topLevelItemCount(); ++i) {
    auto item = mTree->topLevelItem(i); const auto &entry = mSnapshot.entries[item->data(0, Qt::UserRole).toInt()];
    const bool visible = query.isEmpty() || (entry.oid + '\n' + entry.source + '\n' + entry.action + '\n' + entry.actor).contains(query, Qt::CaseInsensitive);
    item->setHidden(!visible); if (!visible) item->setSelected(false);
  }
}
void ReflogDialog::selectionChanged() {
  const int generation = ++mGeneration; mDetails->clear(); busy(mBusy);
  const auto entry = selected(); if (!entry) return;
  if (!entry->available) { mDetails->setPlainText(tr("Commit %1 is unavailable or was pruned. Its reflog record remains, but this object cannot be opened or recovered.").arg(entry->oid)); return; }
  mDetails->setPlainText(tr("Loading commit %1…").arg(entry->oid));
  const auto directory = mDirectory, oid = entry->oid;
  auto worker = new QFutureWatcher<QPair<QString, QString>>(this);
  connect(worker, &QFutureWatcher<QPair<QString, QString>>::finished, this, [this, worker, generation] {
    const auto result = worker->result(); worker->deleteLater(); if (generation != mGeneration) return;
    mDetails->setPlainText(LogEntry::sanitizedText(result.first));
    if (!result.second.isEmpty()) {
      mDetails->setPlainText(tr("The commit is no longer available. Refresh recovery entries."));
      mOpen->setEnabled(false); mRecover->setEnabled(false);
      MainWindow::showOperationError(this, tr("Read Recovery Commit"), result.second, mDirectory);
    }
  });
  worker->setFuture(QtConcurrent::run([directory, oid] { QString error; const auto details = git::ReflogRecovery::details(directory, oid, error); return qMakePair(details, error); }));
}
void ReflogDialog::copy() {
  QStringList ids;
  for (int i = 0; i < mTree->topLevelItemCount(); ++i) {
    const auto item = mTree->topLevelItem(i);
    if (item->isSelected() && !item->isHidden()) { const auto oid = mSnapshot.entries[item->data(0, Qt::UserRole).toInt()].oid; if (!ids.contains(oid)) ids << oid; }
  }
  if (!ids.isEmpty()) QApplication::clipboard()->setText(ids.join('\n'));
}
void ReflogDialog::openCommit() {
  const auto entry = selected(); if (mBusy || !mOwner || !entry || !entry->available) return;
  if (mOwner->openRecoveredCommit(entry->oid)) { mOwner->window()->show(); mOwner->window()->raise(); mOwner->window()->activateWindow(); }
}
void ReflogDialog::recover() {
  const auto entry = selected(); if (mBusy || !entry || !entry->available) return;
  const auto reviewed = *entry;
  auto dialog = new QDialog(this); dialog->setObjectName("RecoverCommitBranchDialog"); dialog->setWindowTitle(tr("Recover on New Branch")); dialog->setAttribute(Qt::WA_DeleteOnClose);
  auto layout = new QVBoxLayout(dialog);
  auto info = new QLabel(tr("Create a new local branch at this exact commit?\n%1\n\nWorking files and staging will remain unchanged.").arg(reviewed.oid), dialog); info->setTextFormat(Qt::PlainText); info->setWordWrap(true); layout->addWidget(info);
  auto branch = new QLineEdit(dialog); branch->setObjectName("RecoveryBranchName"); auto form = new QFormLayout; form->addRow(tr("New branch:"), branch); layout->addLayout(form);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog); layout->addWidget(buttons);
  auto save = buttons->button(QDialogButtonBox::Save); save->setText(tr("Create Recovery Branch")); save->setEnabled(false);
  connect(branch, &QLineEdit::textEdited, dialog, [branch] { BranchNameInput::normalize(branch); });
  connect(branch, &QLineEdit::textChanged, dialog, [save](const QString &name) { save->setEnabled(git::Branch::isNameValid(name)); });
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, branch, reviewed] {
    if (mBusy) return;
    const auto name = branch->text(), directory = mDirectory; dialog->accept(); busy(true);
    auto worker = new QFutureWatcher<git::ReflogResult>(this);
    connect(worker, &QFutureWatcher<git::ReflogResult>::finished, this, [this, worker, name] {
      const auto result = worker->result(); worker->deleteLater(); busy(false);
      if (!result.error.isEmpty()) MainWindow::showOperationError(this, tr("Recover Commit"), result.error, mDirectory);
      else mStatus->setText(tr("Recovered on branch '%1'. Working files and staging were unchanged.").arg(name));
    });
    worker->setFuture(QtConcurrent::run([directory, reviewed, name] { return git::ReflogRecovery::recover(directory, reviewed, name); }));
  }); dialog->open(); branch->setFocus();
}
void ReflogDialog::reject() { if (!mBusy) QDialog::reject(); }
void ReflogDialog::closeEvent(QCloseEvent *event) { if (mBusy) event->ignore(); else QDialog::closeEvent(event); }
