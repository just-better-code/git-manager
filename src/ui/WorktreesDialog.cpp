// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "WorktreesDialog.h"
#include "MainWindow.h"
#include "RepoView.h"
#include "BranchNameInput.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

WorktreesDialog::WorktreesDialog(const QString &directory, QWidget *parent)
    : QDialog(parent), mDirectory(directory) {
  setObjectName("WorktreesDialog"); setWindowTitle(tr("Worktrees"));
  setAttribute(Qt::WA_DeleteOnClose); resize(880, 570);
  auto layout = new QVBoxLayout(this);
  auto explanation = new QLabel(tr("Each worktree has its own working files and staging. Removing a worktree keeps its branch and commits. Dirty, locked, main and current worktrees are protected."), this);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  mTree = new QTreeWidget(this); mTree->setObjectName("WorktreesList");
  mTree->installEventFilter(this);
  mTree->setHeaderLabels({tr("Branch / commit"), tr("Directory"), tr("State")});
  mTree->setColumnWidth(0, 170);
  mTree->setRootIsDecorated(false); mTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mTree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  layout->addWidget(mTree, 1);
  auto actions = new QHBoxLayout;
  mOpen = new QPushButton(tr("Open"), this); mOpen->setObjectName("OpenWorktree");
  mRemove = new QPushButton(tr("Remove…"), this); mRemove->setObjectName("RemoveWorktree");
  mPrune = new QPushButton(tr("Prune Obsolete…"), this); mPrune->setObjectName("PruneWorktrees");
  mRefresh = new QPushButton(tr("Refresh"), this); mRefresh->setObjectName("RefreshWorktrees");
  mKeep = new QPushButton(tr("Keep Commit as Branch…"), this); mKeep->setObjectName("KeepWorktreeCommit");
  for (auto button : {mOpen, mRemove, mPrune, mKeep, mRefresh}) actions->addWidget(button);
  actions->addStretch(); layout->addLayout(actions);
  auto form = new QFormLayout;
  mMode = new QComboBox(this); mMode->setObjectName("WorktreeCreateMode");
  mMode->addItems({tr("Existing branch"), tr("New branch"), tr("Detached commit")});
  mBranch = new QComboBox(this); mBranch->setObjectName("WorktreeBranch");
  mStart = new QLineEdit("HEAD", this); mStart->setObjectName("WorktreeStart");
  mStart->setPlaceholderText(tr("Branch, tag or commit"));
  mPath = new QLineEdit(this); mPath->setObjectName("WorktreePath");
  mPath->setPlaceholderText(tr("Absolute path to a new directory"));
  mBrowse = new QPushButton(tr("Browse…"), this);
  auto destination = new QHBoxLayout; destination->addWidget(mPath); destination->addWidget(mBrowse);
  form->addRow(tr("Create worktree:"), mMode); form->addRow(tr("Branch:"), mBranch);
  form->addRow(tr("Start at:"), mStart); form->addRow(tr("Directory:"), destination);
  layout->addLayout(form);
  mCreate = new QPushButton(tr("Create Worktree"), this); mCreate->setObjectName("CreateWorktree");
  layout->addWidget(mCreate, 0, Qt::AlignRight);
  mStatus = new QLabel(this); mStatus->setObjectName("WorktreesStatus"); mStatus->setWordWrap(true); layout->addWidget(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  layout->addWidget(buttons); connect(buttons, &QDialogButtonBox::rejected, this, &WorktreesDialog::reject);
  connect(mTree, &QTreeWidget::itemSelectionChanged, this, &WorktreesDialog::updateActions);
  connect(mRefresh, &QPushButton::clicked, this, [this] { reload(selectedPath()); });
  connect(mMode, &QComboBox::currentIndexChanged, this, [this] {
    const bool fresh = mMode->currentIndex() == git::Worktrees::NewBranch;
    mBranch->setEditable(fresh);
    if (fresh && mBranch->lineEdit()) {
      connect(mBranch->lineEdit(), &QLineEdit::textEdited, this, [this] { BranchNameInput::normalize(mBranch->lineEdit()); });
      mBranch->setEditText({});
    }
    updateActions();
  });
  connect(mPath, &QLineEdit::textChanged, this, &WorktreesDialog::updateActions);
  connect(mBranch, &QComboBox::currentTextChanged, this, &WorktreesDialog::updateActions);
  connect(mStart, &QLineEdit::textChanged, this, &WorktreesDialog::updateActions);
  connect(mBrowse, &QPushButton::clicked, this, [this] {
    const auto parent = QFileDialog::getExistingDirectory(this, tr("Choose Parent Directory"), QFileInfo(mDirectory).absolutePath());
    if (!parent.isEmpty()) mPath->setText(QDir(parent).filePath(mBranch->currentText().section('/', -1).isEmpty() ? "worktree" : mBranch->currentText().section('/', -1)));
  });
  connect(mCreate, &QPushButton::clicked, this, &WorktreesDialog::createWorktree);
  connect(mRemove, &QPushButton::clicked, this, &WorktreesDialog::removeWorktree);
  connect(mPrune, &QPushButton::clicked, this, &WorktreesDialog::pruneWorktrees);
  connect(mKeep, &QPushButton::clicked, this, &WorktreesDialog::keepCommit);
  connect(mOpen, &QPushButton::clicked, this, &WorktreesDialog::openWorktree);
  connect(mTree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *, int) { openWorktree(); });
  reload();
}

QString WorktreesDialog::selectedPath() const {
  const auto items = mTree->selectedItems();
  return items.size() == 1 ? items.first()->data(0, Qt::UserRole).toString() : QString();
}
void WorktreesDialog::openWorktree() {
  const auto path = selectedPath();
  if (!mBusy && mOpen->isEnabled() && !path.isEmpty()) MainWindow::open(path);
}
void WorktreesDialog::copyDirectories() {
  QStringList paths;
  for (int i = 0; i < mTree->topLevelItemCount(); ++i) {
    const auto item = mTree->topLevelItem(i);
    if (item->isSelected()) paths << item->data(0, Qt::UserRole).toString();
  }
  if (!paths.isEmpty()) QApplication::clipboard()->setText(paths.join('\n'));
}
bool WorktreesDialog::eventFilter(QObject *watched, QEvent *event) {
  if (watched == mTree && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
    auto key = static_cast<QKeyEvent *>(event);
    const bool copy = key->matches(QKeySequence::Copy), all = key->matches(QKeySequence::SelectAll);
    const bool open = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    const bool remove = key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier;
    if (copy || all || open || remove) {
      if (event->type() == QEvent::KeyPress && !mBusy) {
        if (copy) copyDirectories(); else if (all) mTree->selectAll();
        else if (open) openWorktree(); else if (mRemove->isEnabled()) removeWorktree();
      }
      event->accept(); return true;
    }
  }
  return QDialog::eventFilter(watched, event);
}
void WorktreesDialog::report(const QString &operation, const QString &error) {
  if (!error.isEmpty()) MainWindow::showOperationError(this, operation, error, mDirectory);
}
void WorktreesDialog::setBusy(bool busy) {
  mBusy = busy; updateActions();
}
void WorktreesDialog::updateActions() {
  const auto path = selectedPath();
  QString protection;
  bool exists = false;
  for (const auto &entry : mListing.entries) if (entry.path == path) {
    exists = !entry.bare && QFileInfo(path).isDir();
    if (entry.main) protection = tr("The main worktree cannot be removed.");
    else if (entry.current) protection = tr("The current worktree cannot be removed. Open another repository worktree first.");
    else if (!entry.locked.isEmpty()) protection = tr("Locked worktree: %1").arg(entry.locked);
    else if (!entry.prunable.isEmpty() || !exists) protection = tr("Unavailable worktree: use Prune Obsolete to review its metadata.");
    break;
  }
  mTree->setEnabled(!mBusy); mRefresh->setEnabled(!mBusy); mPrune->setEnabled(!mBusy && mListing.error.isEmpty());
  mOpen->setEnabled(!mBusy && exists); mRemove->setEnabled(!mBusy && !path.isEmpty() && protection.isEmpty());
  mKeep->setEnabled(!mBusy && mListing.error.isEmpty());
  mRemove->setToolTip(protection);
  mMode->setEnabled(!mBusy); mPath->setEnabled(!mBusy); mBrowse->setEnabled(!mBusy);
  mBranch->setEnabled(!mBusy && mMode->currentIndex() != git::Worktrees::Detached);
  mStart->setEnabled(!mBusy && mMode->currentIndex() != git::Worktrees::ExistingBranch);
  mCreate->setEnabled(!mBusy && mListing.error.isEmpty() && QDir::isAbsolutePath(mPath->text()) &&
      (mMode->currentIndex() == git::Worktrees::Detached || !mBranch->currentText().isEmpty()) &&
      (mMode->currentIndex() == git::Worktrees::ExistingBranch || !mStart->text().isEmpty()));
  if (mBusy) mStatus->setText(tr("Working… Please wait before closing this window."));
  else if (!protection.isEmpty()) mStatus->setText(protection);
}
void WorktreesDialog::reload(const QString &select) {
  if (mBusy) return;
  setBusy(true);
  auto worker = new QFutureWatcher<git::WorktreeList>(this);
  connect(worker, &QFutureWatcher<git::WorktreeList>::finished, this, [this, worker, select] {
    mListing = worker->result(); worker->deleteLater();
    mTree->clear();
    const auto branch = mBranch->currentText(); mBranch->clear(); mBranch->addItems(mListing.branches.keys());
    if (mBranch->isEditable()) mBranch->setEditText(branch);
    else if (mBranch->findText(branch) >= 0) mBranch->setCurrentText(branch);
    for (const auto &entry : mListing.entries) {
      QStringList states;
      if (entry.main) states << tr("Main");
      if (entry.current) states << tr("Current");
      if (entry.bare) states << tr("Bare");
      if (!entry.locked.isEmpty()) states << tr("Locked: %1").arg(entry.locked);
      if (!entry.prunable.isEmpty()) states << tr("Obsolete: %1").arg(entry.prunable);
      auto item = new QTreeWidgetItem(mTree, {entry.branch.isEmpty() ? tr("Detached: %1").arg(entry.oid.left(12)) : entry.branch.mid(11), entry.path, states.join(", ")});
      item->setData(0, Qt::UserRole, entry.path);
      if (entry.path == select || (select.isEmpty() && entry.current)) mTree->setCurrentItem(item);
    }
    mStatus->clear(); setBusy(false); report(tr("Read Worktrees"), mListing.error);
  });
  const auto directory = mDirectory;
  worker->setFuture(QtConcurrent::run([directory] { return git::Worktrees::list(directory); }));
}
void WorktreesDialog::createWorktree() {
  if (mBusy) return;
  const auto directory = mDirectory, path = mPath->text(), branch = mBranch->currentText(), start = mStart->text();
  const auto mode = git::Worktrees::CreateMode(mMode->currentIndex());
  setBusy(true);
  auto worker = new QFutureWatcher<git::WorktreeResult>(this);
  connect(worker, &QFutureWatcher<git::WorktreeResult>::finished, this, [this, worker] {
    const auto result = worker->result(); worker->deleteLater(); setBusy(false);
    report(tr("Create Worktree"), result.error); reload(result.path);
  });
  worker->setFuture(QtConcurrent::run([directory, path, branch, start, mode] { return git::Worktrees::create(directory, path, mode, branch, start); }));
}
void WorktreesDialog::removeWorktree() {
  if (mBusy || selectedPath().isEmpty()) return;
  for (auto widget : QApplication::topLevelWidgets()) {
    auto window = qobject_cast<MainWindow *>(widget);
    if (!window) continue;
    for (auto view : window->findChildren<RepoView *>())
      if (QFileInfo(view->repo().workdir().path()).canonicalFilePath() == QFileInfo(selectedPath()).canonicalFilePath()) {
        report(tr("Remove Worktree"), tr("Close this worktree in Git Manager before removing it. Its branch and files are unchanged.")); return;
      }
  }
  const auto directory = mDirectory, path = selectedPath(); setBusy(true);
  auto inspection = new QFutureWatcher<git::WorktreeReview>(this);
  connect(inspection, &QFutureWatcher<git::WorktreeReview>::finished, this, [this, inspection, directory] {
    const auto review = inspection->result(); inspection->deleteLater(); setBusy(false);
    if (!review.error.isEmpty()) { report(tr("Remove Worktree"), review.error); return; }
    auto confirm = new QMessageBox(QMessageBox::Question, tr("Remove Worktree?"),
        tr("Remove '%1'? Its branch and commits will be kept.").arg(review.entry.path), QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm->setDefaultButton(QMessageBox::Cancel); confirm->setAttribute(Qt::WA_DeleteOnClose);
    connect(confirm, &QDialog::finished, this, [this, directory, review](int answer) {
      if (answer != QMessageBox::Yes || mBusy) return;
      setBusy(true); auto worker = new QFutureWatcher<git::WorktreeResult>(this);
      connect(worker, &QFutureWatcher<git::WorktreeResult>::finished, this, [this, worker] {
        const auto result = worker->result(); worker->deleteLater(); setBusy(false); report(tr("Remove Worktree"), result.error); reload();
      });
      worker->setFuture(QtConcurrent::run([directory, review] { return git::Worktrees::remove(directory, review); }));
    }); confirm->open();
  });
  inspection->setFuture(QtConcurrent::run([directory, path] { return git::Worktrees::inspectRemoval(directory, path); }));
}
void WorktreesDialog::pruneWorktrees() {
  if (mBusy) return;
  const auto directory = mDirectory; setBusy(true);
  auto inspection = new QFutureWatcher<git::WorktreePruneReview>(this);
  connect(inspection, &QFutureWatcher<git::WorktreePruneReview>::finished, this, [this, inspection, directory] {
    const auto review = inspection->result(); inspection->deleteLater(); setBusy(false);
    if (!review.error.isEmpty()) { report(tr("Prune Worktrees"), review.error); return; }
    if (review.preview.isEmpty()) { mStatus->setText(tr("No obsolete worktrees. Locked records are kept.")); return; }
    auto confirm = new QMessageBox(QMessageBox::Question, tr("Prune Obsolete Worktrees?"),
        tr("Remove the obsolete worktree metadata listed in Details? Existing working directories, branches and locked records are kept."), QMessageBox::Yes | QMessageBox::Cancel, this);
    confirm->setDetailedText(QString::fromUtf8(review.preview)); confirm->setDefaultButton(QMessageBox::Cancel); confirm->setAttribute(Qt::WA_DeleteOnClose);
    connect(confirm, &QDialog::finished, this, [this, directory, review](int answer) {
      if (answer != QMessageBox::Yes || mBusy) return;
      setBusy(true); auto worker = new QFutureWatcher<git::WorktreeResult>(this);
      connect(worker, &QFutureWatcher<git::WorktreeResult>::finished, this, [this, worker] {
        const auto result = worker->result(); worker->deleteLater(); setBusy(false); report(tr("Prune Worktrees"), result.error); reload();
      });
      worker->setFuture(QtConcurrent::run([directory, review] { return git::Worktrees::prune(directory, review); }));
    }); confirm->open();
  });
  inspection->setFuture(QtConcurrent::run([directory] { return git::Worktrees::inspectPrune(directory); }));
}
void WorktreesDialog::keepCommit() {
  if (mBusy) return;
  QString commit;
  for (const auto &entry : mListing.entries) if (entry.path == selectedPath()) commit = entry.oid;
  auto dialog = new QDialog(this); dialog->setObjectName("KeepWorktreeCommitDialog");
  dialog->setWindowTitle(tr("Keep Commit as Branch")); dialog->setAttribute(Qt::WA_DeleteOnClose);
  auto layout = new QVBoxLayout(dialog);
  auto explanation = new QLabel(tr("Create a local branch to keep this commit and its ancestors. For an older reflog commit, paste the commit shown in the removal error. Working files and staging stay unchanged."), dialog);
  explanation->setWordWrap(true); layout->addWidget(explanation);
  auto form = new QFormLayout;
  auto target = new QLineEdit(commit, dialog); target->setObjectName("KeepWorktreeCommitId");
  auto branch = new QLineEdit(dialog); branch->setObjectName("KeepWorktreeBranchName");
  connect(branch, &QLineEdit::textEdited, dialog, [branch] { BranchNameInput::normalize(branch); });
  form->addRow(tr("Commit:"), target); form->addRow(tr("New branch:"), branch); layout->addLayout(form);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, dialog);
  buttons->button(QDialogButtonBox::Save)->setText(tr("Keep Commit")); layout->addWidget(buttons);
  buttons->button(QDialogButtonBox::Save)->setEnabled(false);
  const auto validate = [buttons, branch, target] {
    buttons->button(QDialogButtonBox::Save)->setEnabled(!branch->text().isEmpty() && !target->text().isEmpty());
  };
  connect(branch, &QLineEdit::textChanged, dialog, validate); connect(target, &QLineEdit::textChanged, dialog, validate);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, branch, target] {
    if (mBusy) return;
    const auto directory = mDirectory, name = branch->text(), commit = target->text(), selection = selectedPath();
    dialog->accept(); setBusy(true); auto worker = new QFutureWatcher<git::WorktreeResult>(this);
    connect(worker, &QFutureWatcher<git::WorktreeResult>::finished, this, [this, worker, selection] {
      const auto result = worker->result(); worker->deleteLater(); setBusy(false);
      report(tr("Keep Commit as Branch"), result.error); reload(selection);
    });
    worker->setFuture(QtConcurrent::run([directory, name, commit] { return git::Worktrees::keepCommit(directory, commit, name); }));
  });
  dialog->open(); branch->setFocus();
}
void WorktreesDialog::reject() { if (!mBusy) QDialog::reject(); }
void WorktreesDialog::closeEvent(QCloseEvent *event) { if (mBusy) event->ignore(); else QDialog::closeEvent(event); }
