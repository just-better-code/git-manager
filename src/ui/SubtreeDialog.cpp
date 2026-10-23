// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SubtreeDialog.h"
#include "git/Repository.h"
#include "git/Remote.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QtConcurrent>

SubtreeDialog::SubtreeDialog(const git::Repository &repo, git::SubtreeWorkflow::Action action,
    const git::SubtreeWorkflow::Record &record, QWidget *parent)
    : QDialog(parent), mWorkdir(repo.workdir().path()), mAction(action) {
  using Workflow = git::SubtreeWorkflow;
  setObjectName("SubtreeDialog"); setAttribute(Qt::WA_DeleteOnClose);
  setWindowModality(Qt::WindowModal);
  const QStringList names{tr("Add Subtree"), tr("Pull Subtree"), tr("Split Subtree"), tr("Push Subtree")};
  setWindowTitle(names[action]); resize(720, 610);
  auto layout = new QFormLayout(this);
  auto description = new QLabel(action == Workflow::Push
      ? tr("Split the committed subtree and push it to the explicit remote branch below. No force push; local branches and working files are kept.")
      : tr("Git subtree uses committed history. Commit or stash tracked changes first. Untracked files outside the subtree are kept. Add/Pull and Rejoin create commits; conflicts remain available for normal Git resolution."), this);
  description->setWordWrap(true); layout->addRow(description);
  mPrefix = new QComboBox(this); mPrefix->setObjectName("SubtreePrefix"); mPrefix->setEditable(action == Workflow::Add);
  const auto selected = record;
  if (!record.prefix.isEmpty()) mRecords << record;
  if (!selected.prefix.isEmpty() && mPrefix->findText(selected.prefix) < 0) mPrefix->addItem(selected.prefix);
  if (!selected.prefix.isEmpty()) mPrefix->setCurrentText(selected.prefix);
  if (action == Workflow::Add) mPrefix->setEditText({});
  layout->addRow(tr("Relative folder"), mPrefix);
  mRemote = new QComboBox(this); mRemote->setObjectName("SubtreeRemote"); mRemote->setEditable(true);
  mRemote->addItem({}); for (const auto &remote : repo.remotes()) mRemote->addItem(remote.name());
  mRemote->setCurrentText(selected.remote);
  layout->addRow(action == Workflow::Add ? tr("Remote name (existing or new)") : tr("Remote name"), mRemote);
  mRepository = new QLineEdit(this); mRepository->setObjectName("SubtreeRepository");
  mRepository->setPlaceholderText(tr("Repository URL or local path; required for a new remote"));
  layout->addRow(tr("Repository"), mRepository);
  mBranch = new QLineEdit(selected.branch.isEmpty() ? "main" : selected.branch, this); mBranch->setObjectName("SubtreeRemoteBranch");
  layout->addRow(tr("Remote branch"), mBranch);
  mLocalBranch = new QLineEdit(selected.localBranch, this); mLocalBranch->setObjectName("SubtreeLocalBranch");
  mLocalBranch->setPlaceholderText(action == Workflow::Add ? tr("Optional new branch for advanced operations") : tr("Local branch to create or fast-forward"));
  layout->addRow(tr("Local subtree branch"), mLocalBranch);
  mSquash = new QCheckBox(tr("Squash subtree history"), this); mSquash->setObjectName("SubtreeSquash"); mSquash->setChecked(selected.squash);
  layout->addRow(mSquash);
  mRejoin = new QCheckBox(tr("Rejoin generated history (creates a merge commit)"), this); mRejoin->setObjectName("SubtreeRejoin"); mRejoin->setChecked(true);
  layout->addRow(mRejoin);
  mAnnotate = new QLineEdit(selected.annotate, this); mAnnotate->setObjectName("SubtreeAnnotate");
  mAnnotate->setPlaceholderText(tr("Optional commit-message prefix; keep it consistent for future splits"));
  layout->addRow(tr("Annotate generated history"), mAnnotate);
  mRemote->setEnabled(action != Workflow::Split); mRepository->setEnabled(action != Workflow::Split); mBranch->setEnabled(action != Workflow::Split);
  mLocalBranch->setReadOnly(action == Workflow::Pull || action == Workflow::Push);
  mSquash->setEnabled(action != Workflow::Push); mRejoin->setEnabled(action == Workflow::Split);
  mAnnotate->setEnabled(action == Workflow::Split || action == Workflow::Push);
  mStatus = new QLabel(tr("Discovering subtree imports…"), this); mStatus->setObjectName("SubtreeStatus"); mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText);
  layout->addRow(mStatus);
  mOutput = new QPlainTextEdit(this); mOutput->setObjectName("SubtreeOutput"); mOutput->setReadOnly(true);
  layout->addRow(mOutput);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  mRun = buttons->addButton(names[action] + QChar(0x2026), QDialogButtonBox::ActionRole); mRun->setObjectName("RunSubtree");
  layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &SubtreeDialog::reject);
  connect(mRun, &QPushButton::clicked, this, &SubtreeDialog::review);
  const auto updateRemote = [this, repo] {
    const auto remote = repo.lookupRemote(mRemote->currentText());
    if (remote.isValid()) mRepository->setText(remote.url());
    mRepository->setReadOnly(remote.isValid());
  };
  connect(mRemote, &QComboBox::currentTextChanged, this, updateRemote); updateRemote();
  const auto selectPrefix = [this, updateRemote](const QString &prefix) {
    if (mAction == Workflow::Add) return;
    for (const auto &r : mRecords) if (r.prefix == prefix) {
      mRemote->setCurrentText(r.remote); mBranch->setText(r.branch.isEmpty() ? "main" : r.branch);
      mLocalBranch->setText(r.localBranch); mSquash->setChecked(r.squash); mAnnotate->setText(r.annotate); updateRemote(); break;
    }
  };
  connect(mPrefix, &QComboBox::currentTextChanged, this, selectPrefix);
  connect(mPrefix, &QComboBox::currentTextChanged, this, [this] { updateControls(); });
  connect(&mDiscovery, &QFutureWatcher<Discovery>::finished, this, [this, selectPrefix] {
    auto result = mDiscovery.result();
    const auto previous = mPrefix->currentText();
    for (const auto &r : mRecords) {
      bool found = false; for (const auto &entry : result.records) found |= entry.prefix == r.prefix;
      if (!found) result.records << r;
    }
    mRecords = result.records;
    {
      const QSignalBlocker blocked(mPrefix); mPrefix->clear();
      for (const auto &r : mRecords) mPrefix->addItem(r.prefix);
      if (mAction == Workflow::Add) mPrefix->setEditText(previous);
      else if (mPrefix->findText(previous) >= 0) mPrefix->setCurrentText(previous);
    }
    selectPrefix(mPrefix->currentText()); mDiscovering = false;
    mStatus->setText(result.error.isEmpty() ? tr("Choose the operation's exact folder, repository and branches, then review it before running.") : result.error);
    updateControls();
  });
  connect(&mWatcher, &QFutureWatcher<Workflow::Result>::finished, this, [this] {
    const auto result = mWatcher.result(); mBusy = false;
    if (mWriting) {
      mWriting = false; mOutput->setPlainText(result.output);
      mStatus->setText(result.ok() ? tr("Subtree operation completed. Review the resulting history before continuing.") : result.error);
      if (result.changed || result.ok()) emit repositoryChanged();
      if (!result.ok()) {
        auto error = new QMessageBox(QMessageBox::Warning, tr("Subtree operation failed"), result.error, QMessageBox::Ok, this);
        error->setObjectName("SubtreeErrorDialog"); error->setTextFormat(Qt::PlainText); error->setDetailedText(result.output);
        error->setAttribute(Qt::WA_DeleteOnClose); error->open();
      }
      updateControls(); return;
    }
    if (!result.ok()) { mStatus->setText(result.error); updateControls(); return; }
    const auto &s = result.snapshot; const auto &o = s.options;
    auto question = new QMessageBox(QMessageBox::Question, tr("Confirm Subtree Operation"),
        tr("Folder: %1\nRemote: %2\nRepository: %3\nRemote target: refs/heads/%4\nLocal subtree branch: %5\n\n%6")
          .arg(o.prefix, o.remote, s.remoteUrl, o.branch, o.localBranch,
               mAction == Workflow::Push ? tr("Push the split commit to this branch without force? No local branch will be moved.")
                                        : tr("Run this operation on the current branch? Add/Pull/Rejoin can create commits. Working changes must remain clean."))
          + tr("\nHistory: %1\nRejoin: %2\nAnnotation: %3").arg(o.squash ? tr("Squash") : tr("Full"),
              o.action == Workflow::Split && o.rejoin ? tr("Yes") : tr("No"), o.annotate),
        QMessageBox::Cancel, this);
    question->setObjectName("ConfirmSubtreeOperation"); question->setTextFormat(Qt::PlainText); question->setAttribute(Qt::WA_DeleteOnClose);
    auto apply = question->addButton(tr("Run"), QMessageBox::AcceptRole); apply->setObjectName("ConfirmRunSubtree");
    connect(apply, &QPushButton::clicked, this, [this, snapshot = s] { execute(snapshot); });
    question->open(); updateControls();
  });
  updateControls();
  const auto root = mWorkdir;
  mDiscovery.setFuture(QtConcurrent::run([root] { Discovery d; d.records = Workflow::list(root, &d.error); return d; }));
}
SubtreeDialog::~SubtreeDialog() {
  if (mWriting) mWatcher.waitForFinished();
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
}
git::SubtreeWorkflow::Options SubtreeDialog::options() const {
  git::SubtreeWorkflow::Options o; o.action = mAction; o.prefix = mPrefix->currentText();
  o.remote = mRemote->currentText(); o.repository = mRepository->text(); o.branch = mBranch->text();
  o.localBranch = mLocalBranch->text(); o.annotate = mAnnotate->text(); o.squash = mSquash->isChecked(); o.rejoin = mRejoin->isChecked(); return o;
}
void SubtreeDialog::review() {
  if (mBusy || mDiscovering) return;
  mBusy = true; mWriting = false; mStatus->setText(tr("Checking repository, branch and subtree…")); updateControls();
  const auto root = mWorkdir; const auto o = options();
  mWatcher.setFuture(QtConcurrent::run([root, o] { return git::SubtreeWorkflow::inspect(root, o); }));
}
void SubtreeDialog::execute(const git::SubtreeWorkflow::Snapshot &snapshot) {
  if (mBusy) return;
  mBusy = mWriting = true; mStatus->setText(tr("Running native git subtree…")); updateControls();
  mWatcher.setFuture(QtConcurrent::run([snapshot] { return git::SubtreeWorkflow::execute(snapshot); }));
}
void SubtreeDialog::updateControls() {
  mRun->setEnabled(!mBusy && !mDiscovering && !mPrefix->currentText().isEmpty());
  mPrefix->setEnabled(!mBusy && !mDiscovering); mRemote->setEnabled(!mBusy && mAction != git::SubtreeWorkflow::Split);
  mRepository->setEnabled(!mBusy && mAction != git::SubtreeWorkflow::Split); mBranch->setEnabled(!mBusy && mAction != git::SubtreeWorkflow::Split);
  mLocalBranch->setEnabled(!mBusy); mSquash->setEnabled(!mBusy && mAction != git::SubtreeWorkflow::Push);
  mRejoin->setEnabled(!mBusy && mAction == git::SubtreeWorkflow::Split);
  mAnnotate->setEnabled(!mBusy && (mAction == git::SubtreeWorkflow::Split || mAction == git::SubtreeWorkflow::Push));
}
void SubtreeDialog::reject() { if (!mWriting) QDialog::reject(); }
