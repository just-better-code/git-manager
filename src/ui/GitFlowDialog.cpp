// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "GitFlowDialog.h"
#include "RepoView.h"
#include "BranchNameInput.h"
#include "Icons.h"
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
#include <QToolButton>
#include <QScrollArea>

GitFlowDialog::GitFlowDialog(RepoView *view)
    : QDialog(view), mView(view), mFlow(view->repo().workdir().path(), this) {
  setObjectName("GitFlowDialog");
  setWindowTitle(tr("Git Flow"));
  setWindowIcon(Icons::flow("start"));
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
  mContinue->setIcon(Icons::flow("continue"));
  mContinue->setObjectName("ContinueGitFlow");
  mAbort = new QPushButton(tr("Abort"), recoveryBox);
  mAbort->setIcon(Icons::flow("abort"));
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
    auto question = tr("Abort the pending %1 of %2?").arg(state.action, state.branch);
    if (!state.completedBranches.isEmpty())
      question += tr("\n\nAlready completed: %1. Only the current unfinished step will be aborted; "
                     "completed merges and any tags are kept.").arg(state.completedBranches.join(", "));
    if (QMessageBox::question(this, tr("Abort Git Flow"),
        question) == QMessageBox::Yes)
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
  mInitialize->setIcon(Icons::flow("configure"));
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
    mOperation->addItem(Icons::flow(op), QString::fromLatin1(op), op);
  mOperation->setItemText(mOperation->findData("update"), tr("Integrate parent branch"));
  mName = new QComboBox(operations);
  mName->setObjectName("FlowBranchName");
  mName->setEditable(true);
  mName->lineEdit()->setPlaceholderText(tr("Name without the configured prefix"));
  connect(mName->lineEdit(), &QLineEdit::textChanged, this, [this] {
    if (mOperation->currentData() == "start") BranchNameInput::normalize(mName->lineEdit());
  });
  mStartPoint = new QComboBox(operations);
  mStartPoint->setObjectName("FlowStartPoint");
  mStartPoint->setEditable(true);
  mStartPoint->lineEdit()->setPlaceholderText(tr("Configured default, branch, tag or commit"));
  mStartFetch = new QComboBox(operations);
  mStartFetch->setObjectName("FlowStartFetch");
  mStartFetch->addItem(tr("Use configuration"), git::GitFlow::Options::Configured);
  mStartFetch->addItem(tr("Fetch before starting"), git::GitFlow::Options::Enabled);
  mStartFetch->addItem(tr("No fetch — start locally"), git::GitFlow::Options::Disabled);
  mStartFetch->setToolTip(tr("Override fetching only for this Start. Repository configuration and finish behavior are kept."));
  mTrackHint = new QLabel(operations);
  mTrackHint->setObjectName("FlowTrackHint");
  mTrackHint->setTextFormat(Qt::PlainText);
  mTrackHint->setWordWrap(true);
  mKeep = new QCheckBox(tr("Keep local branch after finish"), operations);
  mKeep->setChecked(true);
  mFinishStrategy = new QComboBox(operations);
  mFinishStrategy->setObjectName("FlowFinishStrategy");
  mFinishStrategy->addItem(tr("Repository configuration"), git::GitFlow::Options::ConfiguredStrategy);
  mFinishStrategy->addItem(tr("Merge commits"), git::GitFlow::Options::MergeStrategy);
  mFinishStrategy->addItem(tr("Rebase before merging"), git::GitFlow::Options::RebaseStrategy);
  mFinishStrategy->addItem(tr("Squash commits"), git::GitFlow::Options::SquashStrategy);
  mRebase = new QCheckBox(tr("Rebase before merging"), operations);
  mMessage = new QLineEdit(operations);
  mMessage->setObjectName("FlowTagMessage");
  mMessage->setPlaceholderText(tr("Optional tag message; empty uses configuration"));
  mAdvancedFinish = new QToolButton(operations);
  mAdvancedFinish->setObjectName("AdvancedFlowFinish");
  mAdvancedFinish->setText(tr("Advanced finish options"));
  mAdvancedFinish->setIcon(Icons::flow("configure"));
  mAdvancedFinish->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  mAdvancedFinish->setArrowType(Qt::RightArrow);
  mAdvancedFinish->setCheckable(true);
  auto advanced = new QWidget(operations);
  auto advancedForm = new QFormLayout(advanced);
  auto choice = [advanced](const char *name, const QString &yes, const QString &no) {
    auto combo = new QComboBox(advanced);
    combo->setObjectName(name);
    combo->addItem(tr("Repository configuration"), git::GitFlow::Options::Configured);
    combo->addItem(yes, git::GitFlow::Options::Enabled);
    combo->addItem(no, git::GitFlow::Options::Disabled);
    return combo;
  };
  mFastForward = new QComboBox(advanced);
  mFastForward->setObjectName("FlowFastForward");
  mFastForward->addItem(tr("Repository configuration"), git::GitFlow::Options::ConfiguredFastForward);
  mFastForward->addItem(tr("Allow fast-forward"), git::GitFlow::Options::AllowFastForward);
  mFastForward->addItem(tr("Always create a merge commit"), git::GitFlow::Options::MergeCommit);
  mFastForward->addItem(tr("Fast-forward only"), git::GitFlow::Options::FastForwardOnly);
  mFastForward->setToolTip(tr("Fast-forward only refuses to finish if the parent contains commits not included in the topic."));
  mPreserveMerges = choice("FlowPreserveMerges", tr("Preserve merges during rebase"), tr("Flatten merges during rebase"));
  mCreateTag = choice("FlowCreateTag", tr("Create a tag"), tr("Do not create a tag"));
  mTagName = new QLineEdit(advanced);
  mTagName->setObjectName("FlowFinishTagName");
  mTagName->setPlaceholderText(tr("Configured tag prefix and branch name"));
  mSignTag = choice("FlowSignTag", tr("Sign tag"), tr("Do not sign tag"));
  mSigningKey = new QLineEdit(advanced);
  mSigningKey->setObjectName("FlowSigningKey");
  mSigningKey->setPlaceholderText(tr("Configured GPG signing key"));
  mSquashMessage = new QLineEdit(advanced);
  mSquashMessage->setObjectName("FlowSquashMessage");
  mMergeMessage = new QLineEdit(advanced);
  mMergeMessage->setObjectName("FlowMergeMessage");
  mUpdateMessage = new QLineEdit(advanced);
  mUpdateMessage->setObjectName("FlowUpdateMessage");
  for (auto field : {mSquashMessage, mMergeMessage, mUpdateMessage})
    field->setPlaceholderText(tr("Empty uses the repository configuration"));
  for (auto field : {mMergeMessage, mUpdateMessage})
    field->setToolTip(tr("Use %b for the branch name, %p for its parent, and %% for a literal percent sign."));
  mKeepWorktree = new QCheckBox(tr("Keep the branch's worktree when deleting its local branch"), advanced);
  mKeepWorktree->setObjectName("FlowKeepWorktree");
  mKeepWorktree->setChecked(true);
  mKeepWorktree->setToolTip(tr("Keep files in a linked worktree; detach it instead of removing its directory."));
  mSkipHooks = new QCheckBox(tr("Skip commit hooks for this finish"), advanced);
  mSkipHooks->setObjectName("FlowSkipHooks");
  mSkipHooks->setToolTip(tr("When unchecked, the configured hook policy is used."));
  advancedForm->addRow(tr("Fast-forward"), mFastForward);
  advancedForm->addRow(tr("Rebase history"), mPreserveMerges);
  advancedForm->addRow(tr("Tag creation"), mCreateTag);
  advancedForm->addRow(tr("Tag name"), mTagName);
  advancedForm->addRow(tr("Tag signing"), mSignTag);
  advancedForm->addRow(tr("Signing key"), mSigningKey);
  advancedForm->addRow(tr("Squash message"), mSquashMessage);
  advancedForm->addRow(tr("Merge message"), mMergeMessage);
  advancedForm->addRow(tr("Child update message"), mUpdateMessage);
  advancedForm->addRow(mKeepWorktree);
  advancedForm->addRow(mSkipHooks);
  auto scroll = new QScrollArea(operations);
  scroll->setObjectName("FlowAdvancedFinishOptions");
  scroll->setWidget(advanced);
  scroll->setWidgetResizable(true);
  scroll->setMaximumHeight(250);
  scroll->setMinimumHeight(180);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  mFinishOptions = scroll;
  scroll->hide();
  mRun = new QPushButton(tr("Run Git Flow"), operations);
  mRun->setObjectName("RunGitFlow");
  opForm->addRow(tr("Branch type"), mTopic);
  opForm->addRow(tr("Operation"), mOperation);
  opForm->addRow(tr("Name"), mName);
  opForm->addRow(mTrackHint);
  opForm->addRow(tr("Start from"), mStartPoint);
  opForm->addRow(tr("Before Start"), mStartFetch);
  opForm->addRow(mKeep);
  opForm->addRow(tr("Finish strategy"), mFinishStrategy);
  opForm->addRow(mRebase);
  opForm->addRow(tr("Tag message"), mMessage);
  opForm->addRow(mAdvancedFinish);
  opForm->addRow(mFinishOptions);
  opForm->addRow(mRun);
  mPages->addTab(operations, tr("Branch operations"));
  layout->addWidget(mControls);
  connect(mTopic, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mOperation, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mFinishStrategy, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mCreateTag, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mSignTag, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateNames);
  connect(mAdvancedFinish, &QToolButton::toggled, this, [this](bool expanded) {
    mAdvancedFinish->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    mFinishOptions->setVisible(expanded && mOperation->currentData() == "finish");
  });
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
    QString label = pending.action == "update" ? tr("Integration") : tr("Finish %1").arg(pending.branch);
    QString description = tr("%1: %2 → %3 (%4). Close this dialog to resolve and stage the conflicted files, "
                              "then reopen Git Flow and continue, or abort this operation.")
        .arg(label, pending.source, pending.target, pending.strategy);
    if (!pending.completedBranches.isEmpty())
      description += tr(" Already completed: %1. Aborting cancels only the current unfinished step; "
                        "completed merges and any tags are kept.").arg(pending.completedBranches.join(", "));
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
  mRun->setIcon(Icons::flow(op));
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
  if (op == "track" && (mPreviousOperation != "track" || topic != mPreviousTopic)) name.clear();
  bool preserve = topic == mPreviousTopic;
  mPreviousTopic = topic;
  mPreviousOperation = op;
  mName->clear();
  if (op == "track")
    mName->addItems(mFlow.trackableBranches(topic));
  else if (op != "start")
    mName->addItems(mFlow.branches(topic));
  QString current = mFlow.currentName(topic);
  if (op == "track") {
    if (preserve && !name.isEmpty()) mName->setCurrentText(name);
    else if (mName->count()) mName->setCurrentIndex(0);
    else mName->setEditText(QString());
  } else if (preserve && !name.isEmpty() && mName->findText(name) >= 0)
    mName->setCurrentText(name);
  else if (op != "start" && !current.isEmpty() && mName->findText(current) >= 0)
    mName->setCurrentText(current);
  else if (op == "start" || op == "track")
    mName->setEditText(name);
  bool finish = op == "finish";
  mKeep->setEnabled(finish);
  mKeep->setVisible(finish);
  mRebase->setEnabled(op == "update");
  mRebase->setVisible(op == "update");
  mRebase->setText(tr("Force rebase"));
  mRebase->setToolTip(tr("When unchecked, use the repository's configured downstream strategy."));
  mFinishStrategy->setEnabled(finish);
  auto form = static_cast<QFormLayout *>(mFinishStrategy->parentWidget()->layout());
  auto visibility = [form](QWidget *field, bool visible) {
    field->setVisible(visible);
    if (auto label = form->labelForField(field)) label->setVisible(visible);
  };
  visibility(mFinishStrategy, finish);
  visibility(mMessage, finish);
  visibility(mStartPoint, op == "start");
  visibility(mStartFetch, op == "start");
  mTrackHint->setVisible(op == "track");
  mTrackHint->setText(tr("Cached remote-only branches from %1. Fetch to refresh this list, or enter a name without the configured prefix.")
                        .arg(mFlow.configuration().remote));
  mAdvancedFinish->setVisible(finish);
  mFinishOptions->setVisible(finish && mAdvancedFinish->isChecked());
  const auto strategy = mFinishStrategy->currentData().toInt();
  mPreserveMerges->setEnabled(finish && (strategy == git::GitFlow::Options::ConfiguredStrategy ||
                                      strategy == git::GitFlow::Options::RebaseStrategy));
  const bool tag = mCreateTag->currentData().toInt() != git::GitFlow::Options::Disabled;
  mMessage->setEnabled(finish && tag);
  mTagName->setEnabled(finish && tag);
  mSignTag->setEnabled(finish && tag);
  mSigningKey->setEnabled(finish && tag && mSignTag->currentData().toInt() != git::GitFlow::Options::Disabled);
  mStartPoint->setEnabled(op == "start");
  mStartFetch->setEnabled(op == "start");
  mName->setEnabled(true);
}

void GitFlowDialog::execute() {
  git::GitFlow::Options options;
  options.keep = mKeep->isChecked();
  options.startFetch = static_cast<git::GitFlow::Options::Choice>(mStartFetch->currentData().toInt());
  options.rebase = mOperation->currentData() == "update" && mRebase->isChecked();
  options.strategy = static_cast<git::GitFlow::Options::Strategy>(mFinishStrategy->currentData().toInt());
  options.fastForward = static_cast<git::GitFlow::Options::FastForward>(mFastForward->currentData().toInt());
  options.tag = static_cast<git::GitFlow::Options::Choice>(mCreateTag->currentData().toInt());
  options.sign = mSignTag->isEnabled()
      ? static_cast<git::GitFlow::Options::Choice>(mSignTag->currentData().toInt()) : git::GitFlow::Options::Configured;
  options.preserveMerges = mPreserveMerges->isEnabled()
      ? static_cast<git::GitFlow::Options::Choice>(mPreserveMerges->currentData().toInt()) : git::GitFlow::Options::Configured;
  if (mTagName->isEnabled()) options.tagName = mTagName->text().trimmed();
  if (mSigningKey->isEnabled()) options.signingKey = mSigningKey->text().trimmed();
  if (mMessage->isEnabled()) options.tagMessage = mMessage->text().trimmed();
  options.squashMessage = mSquashMessage->text().trimmed();
  options.mergeMessage = mMergeMessage->text().trimmed();
  options.updateMessage = mUpdateMessage->text().trimmed();
  options.keepWorktree = mKeepWorktree->isChecked();
  options.skipHooks = mSkipHooks->isChecked();
  if (mStartPoint->isEnabled()) {
    int index = mStartPoint->currentIndex();
    options.startPoint = index >= 0 && mStartPoint->currentText() == mStartPoint->itemText(index)
        ? mStartPoint->itemData(index).toString() : mStartPoint->currentText().trimmed();
  }
  QString op = mOperation->currentData().toString();
  if (op == "start") BranchNameInput::normalize(mName->lineEdit());
  const auto name = op == "start" ? mName->currentText() : mName->currentText().trimmed();
  if (op == "start" && !git::Branch::isNameValid(name)) {
    mStatus->setText(tr("Enter a valid branch name."));
    return;
  }
  if (op == "finish") {
    const auto error = git::GitFlow::finishOptionsError(options);
    if (!error.isEmpty()) { mStatus->setText(error); return; }
  }
  auto args = git::GitFlow::operationArguments(mTopic->currentData().toString(), op,
                                               name, options);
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
    if (op == "finish" && !options.keep) question += '\n' + tr("The local topic branch will be deleted after finishing.");
    if (op == "finish" && options.skipHooks) question += '\n' + tr("Commit hooks will be skipped.");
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
