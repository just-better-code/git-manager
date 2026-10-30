// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "RemoteHistoryDialog.h"
#include "MainWindow.h"
#include "RepoView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidget>
#include <climits>

RemoteHistoryDialog::RemoteHistoryDialog(Mode mode, RepoView *view)
    : QDialog(view), mMode(mode), mView(view), mRepo(view->repo()) {
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName(mode == SetDepth ? "SetDepthDialog" : "FetchMoreDialog");
  setWindowTitle(mode == SetDepth ? tr("Set History Depth") : tr("Fetch More Branches"));
  resize(620, mode == SetDepth ? 230 : 430);
  auto layout = new QFormLayout(this);
  auto explanation = new QLabel(mode == SetDepth
      ? tr("Fetch an absolute number of commits from each remote branch tip. This may deepen or shorten visible history; working files, staging and local branches are kept.")
      : tr("Choose additional remote branches to fetch. Selected branches are also included in future Fetch operations. Local branches and working files are kept."), this);
  explanation->setWordWrap(true);
  layout->addRow(explanation);
  mRemotes = new QComboBox(this);
  mRemotes->setObjectName("HistoryRemote");
  for (const auto &remote : mRepo.remotes()) mRemotes->addItem(remote.name());
  if (const auto remote = mRepo.defaultRemote(); remote.isValid()) mRemotes->setCurrentText(remote.name());
  layout->addRow(tr("Remote"), mRemotes);
  mComplete = new QCheckBox(mode == SetDepth ? tr("Fetch complete history (unshallow)")
      : tr("Also fetch complete history for existing branches (unshallow)"), this);
  mComplete->setObjectName("HistoryComplete");
  if (mode == SetDepth) {
    mDepth = new QSpinBox(this);
    mDepth->setObjectName("HistoryDepth");
    mDepth->setRange(1, INT_MAX - 1);
    mDepth->setValue(100);
    layout->addRow(tr("Commits per remote branch"), mDepth);
  } else {
    mBranches = new QTreeWidget(this);
    mBranches->setObjectName("FetchMoreBranches");
    mBranches->setHeaderLabels({tr("Remote branch"), tr("Local availability")});
    mBranches->setRootIsDecorated(false);
    mBranches->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addRow(mBranches);
    mReload = new QPushButton(tr("Reload remote branches"), this);
    mReload->setObjectName("ReloadRemoteBranches");
    layout->addRow(mReload);
    connect(mReload, &QPushButton::clicked, this, &RemoteHistoryDialog::loadHeads);
    connect(mBranches, &QTreeWidget::itemChanged, this, &RemoteHistoryDialog::updateControls);
  }
  layout->addRow(mComplete);
  mStatus = new QLabel(this);
  mStatus->setObjectName("RemoteHistoryStatus");
  mStatus->setWordWrap(true);
  mStatus->setTextFormat(Qt::PlainText);
  layout->addRow(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  mSubmit = buttons->button(QDialogButtonBox::Ok);
  mSubmit->setText(mode == SetDepth ? tr("Set Depth") : tr("Fetch"));
  mSubmit->setObjectName("ApplyRemoteHistory");
  layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, this, &RemoteHistoryDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(mRemotes, &QComboBox::currentTextChanged, this, &RemoteHistoryDialog::selectRemote);
  connect(mComplete, &QCheckBox::toggled, this, &RemoteHistoryDialog::updateControls);
  selectRemote();
}

void RemoteHistoryDialog::selectRemote() {
  mRemote = mRepo.lookupRemote(mRemotes->currentText());
  mRemoteUrl = mRemote.isValid() ? mRemote.url() : QString();
  mFetchRefspecs = mRemote.isValid() ? mRemote.fetchRefspecs() : QStringList();
  mComplete->setChecked(false);
  mComplete->setEnabled(mRemote.isShallow() && git::Remote::supportsFetchDepth());
  mStatus->setText(!mRemote.isValid() ? tr("Configure a remote before fetching history.")
      : mRemote.isShallow() ? tr("This repository has shallow history.") : tr("This repository currently has complete history."));
  if (mBranches) {
    mBranches->clear();
    QTimer::singleShot(0, this, &RemoteHistoryDialog::loadHeads);
  }
  updateControls();
}

void RemoteHistoryDialog::loadHeads() {
  if (mLoading || !mRemote.isValid()) return;
  mLoading = true;
  mBranches->clear();
  mStatus->setText(tr("Reading remote branches…"));
  updateControls();
  QPointer<RemoteHistoryDialog> self(this);
  mView->queryRemoteHeads(mRemote, [self](git::Result result, const QList<git::Remote::Head> &heads) {
    if (!self) return;
    self->mLoading = false;
    if (!result) {
      self->mStatus->setText(result.errorString(tr("Could not read remote branches. Try again after the current operation finishes.")));
      // Asynchronous failures already have an Error log entry, presented by
      // the common handler. The busy/unavailable preflight has no log entry.
      if (result.error() == GIT_ELOCKED)
        MainWindow::showOperationError(self, tr("Read Remote Branches"), self->mStatus->text(), self->mRepo.workdir().path());
      self->updateControls();
      return;
    }
    for (const auto &head : heads) {
      const auto destination = "refs/remotes/" + self->mRemotes->currentText() + '/' + head.name;
      if (!git::Reference::isNameValid(destination)) continue;
      auto item = new QTreeWidgetItem(self->mBranches, {head.name,
          self->mRepo.lookupRef(destination).isValid() ? tr("Available locally") : tr("Not fetched")});
      item->setData(0, Qt::UserRole, "refs/heads/" + head.name);
      item->setCheckState(0, Qt::Unchecked);
      item->setToolTip(0, head.target.toString());
    }
    self->mStatus->setText(heads.isEmpty() ? tr("The remote advertises no branches.")
        : tr("Select the branches to fetch. Nothing changes until Fetch is pressed."));
    self->updateControls();
  });
}

void RemoteHistoryDialog::updateControls() {
  mRemotes->setEnabled(!mLoading);
  if (mReload) mReload->setEnabled(!mLoading && mRemote.isValid());
  if (mDepth) mDepth->setEnabled(!mComplete->isChecked() && git::Remote::supportsFetchDepth());
  bool selected = false;
  if (mBranches)
    for (int row = 0; row < mBranches->topLevelItemCount(); ++row)
      selected |= mBranches->topLevelItem(row)->checkState(0) == Qt::Checked;
  mSubmit->setEnabled(!mLoading && mRemote.isValid() &&
      (mMode == SetDepth ? git::Remote::supportsFetchDepth() : selected || mComplete->isChecked()));
}

void RemoteHistoryDialog::accept() {
  if (!mSubmit->isEnabled()) return;
  const auto current = mRepo.lookupRemote(mRemotes->currentText());
  if (!current.isValid() || current.url() != mRemoteUrl || current.fetchRefspecs() != mFetchRefspecs) {
    QMessageBox::warning(this, tr("Remote changed"),
        tr("The remote or its fetch configuration changed. Reload the remote selection before fetching."));
    return;
  }
  QStringList additions;
  if (mBranches) {
    for (int row = 0; row < mBranches->topLevelItemCount(); ++row) {
      const auto item = mBranches->topLevelItem(row);
      if (item->checkState(0) != Qt::Checked) continue;
      const auto source = item->data(0, Qt::UserRole).toString();
      const auto destination = "refs/remotes/" + mRemotes->currentText() + '/' + source.mid(11);
      additions << '+' + source + ':' + destination;
    }
  }
  auto refspecs = additions;
  if (mMode == SetDepth || mComplete->isChecked()) {
    // History operations update canonical remote-tracking branches, even if
    // an ordinary Fetch has custom mappings into local branches or tags.
    for (const auto &configured : mRemote.historyRefspecs())
      if (!refspecs.contains(configured)) refspecs << configured;
    if (refspecs.isEmpty()) {
      QMessageBox::warning(this, tr("No branch fetch configuration"),
          tr("Use Fetch More to select remote branches before setting their history depth."));
      return;
    }
  }
  mView->fetch(mRemote, false, true, nullptr, nullptr, false,
      mComplete->isChecked() ? INT_MAX : mDepth ? mDepth->value() : 0, refspecs, additions);
  QDialog::accept();
}
