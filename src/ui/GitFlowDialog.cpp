// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "GitFlowDialog.h"
#include "RepoView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QFontDatabase>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QStandardItemModel>
#include <QTabWidget>

GitFlowDialog::GitFlowDialog(RepoView *view)
    : QDialog(view), mView(view), mFlow(view->repo().workdir().path(), this) {
  setObjectName("GitFlowDialog");
  setWindowTitle(tr("Git Flow"));
  setWindowModality(Qt::WindowModal);
  setAttribute(Qt::WA_DeleteOnClose);
  resize(720, 650);
  auto layout = new QVBoxLayout(this);
  mStatus = new QLabel(this);
  mStatus->setObjectName("FlowStatus");
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  layout->addWidget(mStatus);
  auto recoveryBox = new QGroupBox(tr("Pending Git Flow operation"), this);
  recoveryBox->setObjectName("FlowRecovery");
  mRecoveryBox = recoveryBox;
  auto recoveryLayout = new QVBoxLayout(recoveryBox);
  mRecoveryStatus = new QLabel(recoveryBox);
  mRecoveryStatus->setObjectName("FlowRecoveryStatus");
  mRecoveryStatus->setTextFormat(Qt::PlainText);
  mRecoveryStatus->setWordWrap(true);
  recoveryLayout->addWidget(mRecoveryStatus);
  auto recoveryButtons = new QHBoxLayout;
  mContinue = new QPushButton(tr("Continue"), recoveryBox);
  mContinue->setObjectName("ContinueGitFlow");
  mAbort = new QPushButton(tr("Abort"), recoveryBox);
  mAbort->setObjectName("AbortGitFlow");
  recoveryButtons->addWidget(mContinue);
  recoveryButtons->addWidget(mAbort);
  recoveryButtons->addStretch();
  recoveryLayout->addLayout(recoveryButtons);
  layout->addWidget(recoveryBox);
  connect(mContinue, &QPushButton::clicked, this, [this] {
    launch(mFlow.recoveryArguments());
  });
  connect(mAbort, &QPushButton::clicked, this, [this] {
    auto state = mFlow.recovery();
    if (QMessageBox::question(this, tr("Abort Git Flow"),
        tr("Abort the pending %1 of %2 and restore its pre-operation state?")
            .arg(state.action, state.branch)) == QMessageBox::Yes)
      launch(mFlow.recoveryArguments(true));
  });
  mControls = new QWidget(this);
  mControls->setObjectName("FlowControls");
  auto controls = new QVBoxLayout(mControls);
  controls->setContentsMargins(0, 0, 0, 0);
  mPages = new QTabWidget(mControls);
  mPages->setObjectName("FlowPages");
  controls->addWidget(mPages);
  auto init = new QGroupBox(tr("Workflow configuration"), this);
  auto form = new QFormLayout(init);
  mPreset = new QComboBox(init);
  mPreset->setObjectName("FlowPreset");
  mPreset->addItem(tr("Full Git Flow — main, develop, feature, release, hotfix, support"), "classic");
  mPreset->addItem(tr("Simplified — main and feature branches"), "github");
  mMain = new QLineEdit("main", init);
  mMain->setObjectName("FlowMainBranch");
  mDevelop = new QLineEdit("develop", init);
  mDevelop->setObjectName("FlowDevelopBranch");
  mFeaturePrefix = new QLineEdit("feature/", init);
  mFeaturePrefix->setObjectName("FlowFeaturePrefix");
  mReleasePrefix = new QLineEdit("release/", init);
  mHotfixPrefix = new QLineEdit("hotfix/", init);
  mSupportPrefix = new QLineEdit("support/", init);
  mTagPrefix = new QLineEdit(init);
  mRemote = new QComboBox(init);
  mRemote->addItem(tr("Default remote"), QString());
  for (const auto &name : mFlow.remotes()) mRemote->addItem(name, name);
  mInitialize = new QPushButton(tr("Initialize workflow"), init);
  form->addRow(tr("Model"), mPreset);
  form->addRow(tr("Production branch"), mMain);
  form->addRow(tr("Development branch"), mDevelop);
  form->addRow(tr("Feature prefix"), mFeaturePrefix);
  form->addRow(tr("Release prefix"), mReleasePrefix);
  form->addRow(tr("Hotfix prefix"), mHotfixPrefix);
  form->addRow(tr("Support prefix"), mSupportPrefix);
  form->addRow(tr("Version tag prefix"), mTagPrefix);
  form->addRow(tr("Remote"), mRemote);
  form->addRow(mInitialize);
  mPages->addTab(init, tr("Configuration"));
  connect(mPreset, &QComboBox::currentIndexChanged, this, [this] {
    for (auto field : {mDevelop, mReleasePrefix, mHotfixPrefix, mSupportPrefix})
      field->setEnabled(mPreset->currentData() == "classic");
  });
  connect(mInitialize, &QPushButton::clicked, this, [this] {
    if (mMain->text().trimmed().isEmpty() ||
        (mPreset->currentData() == "classic" &&
         (mDevelop->text().trimmed().isEmpty() || mMain->text() == mDevelop->text()))) {
      mStatus->setText(tr("Choose distinct, non-empty production and development branches."));
      return;
    }
    auto naming = mFlow.configuration();
    if (naming.initialized && QMessageBox::question(this, tr("Reconfigure Git Flow"),
        tr("Replace this repository's Git Flow configuration with the selected model and names?")) != QMessageBox::Yes)
      return;
    naming.featurePrefix = mFeaturePrefix->text().trimmed();
    naming.releasePrefix = mReleasePrefix->text().trimmed();
    naming.hotfixPrefix = mHotfixPrefix->text().trimmed();
    naming.supportPrefix = mSupportPrefix->text().trimmed();
    naming.tagPrefix = mTagPrefix->text().trimmed();
    auto args = git::GitFlow::initializeArguments(mPreset->currentData() == "github",
        mMain->text().trimmed(), mDevelop->text().trimmed(), naming, naming.initialized);
    mControls->setEnabled(false);
    if (!mFlow.run(args, mRemote->currentData().toString())) reload();
  });
  auto operations = new QGroupBox(tr("Branch operations"), this);
  auto opForm = new QFormLayout(operations);
  mTopic = new QComboBox(operations);
  mTopic->setObjectName("FlowTopic");
  mOperation = new QComboBox(operations);
  mOperation->setObjectName("FlowOperation");
  for (const auto &op : {"start", "finish", "update", "publish", "track"})
    mOperation->addItem(QString::fromLatin1(op), op);
  mOperation->setItemText(mOperation->findData("update"), tr("Integrate parent branch"));
  mName = new QComboBox(operations);
  mName->setObjectName("FlowBranchName");
  mName->setEditable(true);
  mName->lineEdit()->setPlaceholderText(tr("Name without the configured prefix"));
  mStartPoint = new QComboBox(operations);
  mStartPoint->setObjectName("FlowStartPoint");
  mStartPoint->setEditable(true);
  mStartPoint->lineEdit()->setPlaceholderText(tr("Configured default, branch, tag or commit"));
  mKeep = new QCheckBox(tr("Keep local branch after finish"), operations);
  mKeep->setChecked(true);
  mSquash = new QCheckBox(tr("Squash commits"), operations);
  mRebase = new QCheckBox(tr("Rebase before merging"), operations);
  mMessage = new QLineEdit(operations);
  mMessage->setPlaceholderText(tr("Tag or squash commit message"));
  mRun = new QPushButton(tr("Run Git Flow"), operations);
  mRun->setObjectName("RunGitFlow");
  opForm->addRow(tr("Branch type"), mTopic);
  opForm->addRow(tr("Operation"), mOperation);
  opForm->addRow(tr("Name"), mName);
  opForm->addRow(tr("Start from"), mStartPoint);
  opForm->addRow(mKeep);
  opForm->addRow(mSquash);
  opForm->addRow(mRebase);
  opForm->addRow(tr("Message"), mMessage);
  opForm->addRow(mRun);
  mPages->addTab(operations, tr("Branch operations"));
  layout->addWidget(mControls);
  connect(mTopic, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mOperation, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mRun, &QPushButton::clicked, this, &GitFlowDialog::execute);
  mOutput = new QPlainTextEdit(this);
  mOutput->setObjectName("FlowOutput");
  mOutput->setReadOnly(true);
  mOutput->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  mOutput->setMaximumBlockCount(10000);
  layout->addWidget(mOutput, 1);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &GitFlowDialog::reject);
  layout->addWidget(buttons);
  connect(&mFlow, &git::GitFlow::output, this, [this](const QString &text) {
    mOutput->moveCursor(QTextCursor::End);
    mOutput->insertPlainText(text);
    mOutput->ensureCursorVisible();
  });
  connect(&mFlow, &git::GitFlow::finished, this, [this](bool success) {
    mControls->setEnabled(true);
    mView->refresh();
    emit mView->repo().notifier()->stateChanged();
    reload();
    if (!mFlow.recovery().active)
      mStatus->setText(success ? tr("Git Flow completed. Repository refreshed.")
                               : tr("Git Flow stopped. Review the output for details."));
  });
  reload();
}

void GitFlowDialog::reload() {
  auto config = mFlow.configuration();
  auto pending = mFlow.recovery();
  QString version = git::GitFlow::version();
  bool available = !version.isEmpty();
  mControls->setEnabled(!pending.active && pending.error.isEmpty());
  mControls->setVisible(!pending.active && pending.error.isEmpty());
  mPages->setCurrentIndex(config.initialized ? 1 : 0);
  mRecoveryBox->setVisible(pending.active || !pending.error.isEmpty());
  mContinue->setEnabled(available && pending.active && pending.error.isEmpty());
  mAbort->setEnabled(mContinue->isEnabled());
  if (!pending.error.isEmpty()) {
    mRecoveryStatus->setText(pending.error);
  } else if (pending.active) {
    QString label = pending.action == "update" ? tr("Integration") : tr("Finish");
    QString source = pending.action == "update" ? pending.parent : pending.branch;
    QString target = pending.action == "update" ? pending.branch : pending.parent;
    QString description = tr("%1: %2 → %3 (%4). Close this dialog to resolve and stage the conflicted files, "
                              "then reopen Git Flow and continue, or abort this operation.")
        .arg(label, source, target, pending.strategy);
    if (pending.action == "finish" && !pending.savedOptions)
      description += tr(" Original finish options are unavailable; the local branch will be kept.");
    mRecoveryStatus->setText(description);
  }
  mInitialize->setEnabled(available && config.error.isEmpty());
  mInitialize->setText(config.initialized ? tr("Reconfigure workflow") : tr("Initialize workflow"));
  if (config.initialized) {
    mMain->setText(config.main);
    mDevelop->setText(config.develop);
    mPreset->setCurrentIndex(config.topics.contains("release") ? 0 : 1);
    mFeaturePrefix->setText(config.featurePrefix);
    mReleasePrefix->setText(config.releasePrefix);
    mHotfixPrefix->setText(config.hotfixPrefix);
    mSupportPrefix->setText(config.supportPrefix);
    mTagPrefix->setText(config.tagPrefix);
    int remote = mRemote->findData(config.remote);
    if (remote >= 0) mRemote->setCurrentIndex(remote);
  } else {
    QString head = mFlow.currentBranch();
    if (head == "master" || head == "main")
      mMain->setText(head);
  }
  int remote = mRemote->findData(config.remote);
  if (remote >= 0) mRemote->setCurrentIndex(remote);
  for (auto field : {mDevelop, mReleasePrefix, mHotfixPrefix, mSupportPrefix})
    field->setEnabled(mPreset->currentData() == "classic");
  QString currentTopic = mTopic->currentData().toString();
  mTopic->clear();
  for (const auto &type : {"feature", "release", "hotfix", "bugfix", "support"}) {
    if (config.topics.contains(type))
      mTopic->addItem(type, type);
  }
  int index = mTopic->findData(currentTopic);
  if (index >= 0)
    mTopic->setCurrentIndex(index);
  QString start = mStartPoint->currentText();
  mStartPoint->clear();
  mStartPoint->addItem(QString(), QString());
  mStartPoint->addItem("HEAD", "HEAD");
  for (const auto &ref : mFlow.startPoints()) {
    bool tag = ref.startsWith("refs/tags/");
    mStartPoint->addItem(tag ? tr("Tag: %1").arg(ref.mid(10)) : tr("Branch: %1").arg(ref.mid(11)), ref);
  }
  mStartPoint->setCurrentText(start);
  mRun->setEnabled(available && config.initialized && mTopic->count() > 0 && config.error.isEmpty());
  mStatus->setText(!config.error.isEmpty() ? config.error : !available
      ? tr("Install git-flow-next with scripts/setup-git-flow.sh. "
           "Its path can be overridden using GIT_MANAGER_GIT_FLOW.")
      : tr("%1 · %2 · Current branch: %3").arg(version,
          config.initialized ? tr("Workflow initialized") : tr("Choose a workflow to initialize"),
          mFlow.currentBranch().isEmpty() ? tr("detached HEAD") : mFlow.currentBranch()));
  updateNames();
}

void GitFlowDialog::updateNames() {
  QString op = mOperation->currentData().toString();
  QString topic = mTopic->currentData().toString();
  // The reference keeps support branches long-lived; it has no Finish Support.
  auto model = qobject_cast<QStandardItemModel *>(mOperation->model());
  bool support = mTopic->currentData() == "support";
  if (model) model->item(mOperation->findData("finish"))->setEnabled(!support);
  if (support && op == "finish") {
    mOperation->setCurrentIndex(mOperation->findData("start"));
    return;
  }
  QString name = mName->currentText();
  if (op == "start" && mPreviousOperation != "start") name.clear();
  bool preserve = topic == mPreviousTopic;
  mPreviousTopic = topic;
  mPreviousOperation = op;
  mName->clear();
  if (op != "start")
    mName->addItems(mFlow.branches(topic));
  QString current = mFlow.currentName(topic);
  if (preserve && !name.isEmpty() && mName->findText(name) >= 0)
    mName->setCurrentText(name);
  else if (op != "start" && !current.isEmpty() && mName->findText(current) >= 0)
    mName->setCurrentText(current);
  else if (op == "start" || op == "track")
    mName->setEditText(name);
  bool finish = op == "finish";
  mKeep->setEnabled(finish);
  mSquash->setEnabled(finish);
  mRebase->setEnabled(finish || op == "update");
  mRebase->setText(op == "update" ? tr("Force rebase") : tr("Rebase before merging"));
  mRebase->setToolTip(op == "update" ? tr("When unchecked, use the repository's configured downstream strategy.") : QString());
  mMessage->setEnabled(finish);
  mStartPoint->setEnabled(op == "start");
  mName->setEnabled(true);
}

void GitFlowDialog::execute() {
  git::GitFlow::Options options;
  options.keep = mKeep->isChecked();
  options.squash = mSquash->isChecked();
  options.rebase = mRebase->isChecked();
  options.message = mMessage->text().trimmed();
  if (mStartPoint->isEnabled()) {
    int index = mStartPoint->currentIndex();
    options.startPoint = index >= 0 && mStartPoint->currentText() == mStartPoint->itemText(index)
        ? mStartPoint->itemData(index).toString() : mStartPoint->currentText().trimmed();
  }
  QString op = mOperation->currentData().toString();
  auto args = git::GitFlow::operationArguments(mTopic->currentData().toString(), op,
                                               mName->currentText().trimmed(), options);
  if (args.isEmpty()) {
    mStatus->setText(tr("Enter a valid branch name."));
    return;
  }
  if (op == "finish" || op == "abort" || op == "publish") {
    QString question = op == "publish"
        ? tr("Publish %1 %2 to remote %3?").arg(mTopic->currentData().toString(),
            mName->currentText().trimmed(), mFlow.configuration().remote)
        : op == "abort" ? tr("Abort the pending Git Flow finish?")
                         : tr("Finish %1 %2 by merging it into its configured parent branch(es)?")
                               .arg(mTopic->currentData().toString(), mName->currentText().trimmed());
    if (QMessageBox::question(this, tr("Git Flow"), question) != QMessageBox::Yes)
      return;
  }
  launch(args);
}

void GitFlowDialog::launch(const QStringList &args) {
  mControls->setEnabled(false);
  mContinue->setEnabled(false);
  mAbort->setEnabled(false);
  if (!mFlow.run(args)) reload();
}

void GitFlowDialog::reject() {
  if (!mFlow.isRunning())
    QDialog::reject();
}

void GitFlowDialog::selectOperation(const QString &topic, const QString &operation, const QString &name) {
  int type = mTopic->findData(topic);
  if (type >= 0) mTopic->setCurrentIndex(type);
  int action = mOperation->findData(operation);
  if (action >= 0) mOperation->setCurrentIndex(action);
  if (!name.isEmpty() && operation != "start") mName->setCurrentText(name);
  mPages->setCurrentIndex(mTopic->count() ? 1 : 0);
}

void GitFlowDialog::selectConfiguration() {
  mPages->setCurrentIndex(0);
}

void GitFlowDialog::selectRecovery(bool abort) {
  (abort ? mAbort : mContinue)->setFocus();
}
