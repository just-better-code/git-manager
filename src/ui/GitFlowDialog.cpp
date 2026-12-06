// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "GitFlowDialog.h"
#include "MainWindow.h"
#include "RepoView.h"
#include "BranchNameInput.h"
#include "Icons.h"
#include "git/Config.h"
#include "git/Index.h"
#include "git/GitFlowContext.h"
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
#include <QTabBar>
#include <QRadioButton>
#include <QListView>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QStringListModel>
#include <QGridLayout>

namespace {
class FlowPages : public QTabWidget {
public:
  explicit FlowPages(QWidget *parent = nullptr) : QTabWidget(parent) {
    connect(this, &QTabWidget::currentChanged, this, [this] {
      for (int index = 0; index < count(); ++index) {
        const auto policy = index == currentIndex() ? QSizePolicy::Preferred : QSizePolicy::Ignored;
        widget(index)->setSizePolicy(policy, policy);
      }
      if (currentWidget()) {
        auto stack = currentWidget()->parentWidget();
        if (stack->layout()) stack->layout()->invalidate();
        stack->updateGeometry();
      }
      updateGeometry();
    });
  }
  ~FlowPages() override { disconnect(this, nullptr, this, nullptr); }
  QSize sizeHint() const override { return currentWidget() ? currentWidget()->sizeHint() + QSize(8, 8) : QTabWidget::sizeHint(); }
  QSize minimumSizeHint() const override { return currentWidget() ? currentWidget()->minimumSizeHint() + QSize(8, 8) : QTabWidget::minimumSizeHint(); }
};
}

GitFlowDialog::GitFlowDialog(RepoView *view)
    : QDialog(view), mView(view), mFlow(view->repo().workdir().path(), this) {
  setObjectName("GitFlowDialog");
  setWindowTitle(tr("Git Flow"));
  setWindowModality(Qt::WindowModal);
  setAttribute(Qt::WA_DeleteOnClose);
  setMinimumWidth(520);
  resize(540, 340);
  auto layout = new QVBoxLayout(this);
  mHeading = new QLabel(this); mHeading->setObjectName("FlowHeading");
  auto headingFont = mHeading->font(); headingFont.setPointSizeF(headingFont.pointSizeF() * 1.35); mHeading->setFont(headingFont);
  mSummary = new QLabel(this); mSummary->setObjectName("FlowSummary"); mSummary->setWordWrap(true); mSummary->setTextFormat(Qt::PlainText);
  layout->addWidget(mHeading); layout->addWidget(mSummary);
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
    if (state.currentStep == "remote_cleanup") question = tr("The local finish is complete. Keep the remote branch and cancel only its pending deletion?");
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
  mPages = new FlowPages(mControls);
  mPages->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  mPages->setObjectName("FlowPages");
  controls->addWidget(mPages);
  mPages->tabBar()->hide(); mPages->setDocumentMode(true);
  auto init = new QGroupBox(this);
  init->setFlat(true);
  auto form = new QFormLayout(init);
  mConfigForm = form;
  mPreset = new QComboBox(init);
  mPreset->setObjectName("FlowPreset");
  mPreset->addItem(tr("Full — feature, release, hotfix and support branches"), "classic");
  mPreset->addItem(tr("Light — feature branches"), "github");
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
  mInitialize->setObjectName("InitializeGitFlow");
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
  mPages->addTab(init, tr("Configuration"));
  connect(mPreset, &QComboBox::currentIndexChanged, this, &GitFlowDialog::updateConfiguration);
  connect(mInitialize, &QPushButton::clicked, this, [this] {
    if (mView->routeNativeReplayOwner(tr("Configure Git Flow"))) return;
    if (mMain->text().trimmed().isEmpty() ||
        (mPreset->currentData() == "classic" &&
         (mDevelop->text().trimmed().isEmpty() || mMain->text() == mDevelop->text()))) {
      mStatus->setText(tr("Choose distinct, non-empty production and development branches."));
      mStatus->show();
      MainWindow::showOperationError(this, tr("Configure Git Flow"), mStatus->text(), mView->repo().workdir().path());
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
    mInitialize->setEnabled(false);
    if (!mFlow.run(args, mRemote->currentData().toString())) {
      reload();
      if (mFlow.recovery().error.isEmpty() && mFlow.configuration().error.isEmpty() && !git::GitFlow::version().isEmpty())
        MainWindow::showOperationError(this, tr("Configure Git Flow"),
            mOutput->toPlainText().trimmed().isEmpty() ? tr("Git Flow could not start. Review the repository state and try again.")
                                                     : mOutput->toPlainText().trimmed(), mView->repo().workdir().path());
    }
  });
  auto operations = new QGroupBox(this);
  operations->setFlat(true);
  // Qt 6.4 QFormLayout corrupts its geometry array when these operation
  // rows are repeatedly shown and hidden. A two-column grid retains the
  // label/field layout without that dynamic form-layout code path.
  auto opForm = new QGridLayout(operations);
  opForm->setContentsMargins(0, 0, 0, 0);
  opForm->setColumnStretch(1, 1);
  int opRow = 0;
  auto addField = [&](const QString &text, QWidget *field) {
    auto label = new QLabel(text, operations);
    label->setBuddy(field);
    mOperationLabels.insert(field, label);
    opForm->addWidget(label, opRow, 0, Qt::AlignLeft | Qt::AlignVCenter);
    opForm->addWidget(field, opRow++, 1);
  };
  auto addRow = [&](QWidget *field) {
    opForm->addWidget(field, opRow++, 0, 1, 2);
  };
  mTopic = new QComboBox(operations);
  mTopic->setObjectName("FlowTopic");
  mOperation = new QComboBox(operations);
  mOperation->setObjectName("FlowOperation");
  for (const auto &op : {"start", "finish", "update", "publish", "track"})
    mOperation->addItem(Icons::flow(op), QString::fromLatin1(op), op);
  mOperation->setItemText(mOperation->findData("update"), tr("Integrate parent branch"));
  mStartName = new QLineEdit(operations);
  mStartName->setObjectName("FlowStartName");
  mStartName->setPlaceholderText(tr("Name without the configured prefix"));
  mName = new QComboBox(operations);
  mName->setObjectName("FlowBranchName");
  mName->setEditable(true);
  mName->setInsertPolicy(QComboBox::NoInsert);
  mNameModel = new QStringListModel(mName);
  mName->setModel(mNameModel);
  mName->lineEdit()->setPlaceholderText(tr("Name without the configured prefix"));
  connect(mStartName, &QLineEdit::textChanged, this, [this] {
    BranchNameInput::normalize(mStartName);
    mSummary->setText(tr("Resulting branch: %1%2").arg(mStartName->property("flowPrefix").toString(), mStartName->text()));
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
  mDeleteLocal = new QCheckBox(tr("Delete local feature branch"), operations); mDeleteLocal->setObjectName("FlowDeleteLocal");
  connect(mDeleteLocal, &QCheckBox::toggled, this, [this](bool value) { mKeep->setChecked(!value); });
  connect(mKeep, &QCheckBox::toggled, this, [this](bool value) { QSignalBlocker guard(mDeleteLocal); mDeleteLocal->setChecked(!value); });
  mFinishStrategy = new QComboBox(operations);
  mFinishStrategy->setObjectName("FlowFinishStrategy");
  mFinishStrategy->addItem(tr("Repository configuration"), git::GitFlow::Options::ConfiguredStrategy);
  mFinishStrategy->addItem(tr("Merge commits"), git::GitFlow::Options::MergeStrategy);
  mFinishStrategy->addItem(tr("Rebase before merging"), git::GitFlow::Options::RebaseStrategy);
  mFinishStrategy->addItem(tr("Squash commits"), git::GitFlow::Options::SquashStrategy);
  mFinishStrategy->setItemText(1, tr("Create merge commit")); mFinishStrategy->setItemText(2, tr("Rebase onto the parent branch"));
  mFinishStrategy->setItemText(3, tr("Create simple commit (squash)"));
  if (auto list = qobject_cast<QListView *>(mFinishStrategy->view())) list->setRowHidden(0, true);
  mFinishStrategies = new QWidget(operations);
  auto finishStrategies = new QVBoxLayout(mFinishStrategies); finishStrategies->setContentsMargins(0, 0, 0, 0);
  mFinishMerge = new QRadioButton(tr("Create merge commit"), mFinishStrategies); mFinishMerge->setObjectName("FlowFinishMerge");
  mFinishSquash = new QRadioButton(tr("Create simple commit (squash)"), mFinishStrategies); mFinishSquash->setObjectName("FlowFinishSquash");
  mFinishRebase = new QRadioButton(tr("Rebase onto the parent branch"), mFinishStrategies); mFinishRebase->setObjectName("FlowFinishRebase");
  for (auto radio : {mFinishMerge, mFinishSquash, mFinishRebase}) finishStrategies->addWidget(radio);
  const auto selectStrategy = [this](QRadioButton *radio, git::GitFlow::Options::Strategy strategy) {
    connect(radio, &QRadioButton::toggled, this, [this, strategy](bool checked) {
      if (checked) mFinishStrategy->setCurrentIndex(mFinishStrategy->findData(strategy));
    });
  };
  selectStrategy(mFinishMerge, git::GitFlow::Options::MergeStrategy);
  selectStrategy(mFinishSquash, git::GitFlow::Options::SquashStrategy);
  selectStrategy(mFinishRebase, git::GitFlow::Options::RebaseStrategy);
  mRebase = new QCheckBox(tr("Rebase before merging"), operations);
  mIntegrateStrategy = new QWidget(operations); auto strategies = new QVBoxLayout(mIntegrateStrategy); strategies->setContentsMargins(0, 0, 0, 0);
  mIntegrateMerge = new QRadioButton(tr("Merge the parent branch"), mIntegrateStrategy); mIntegrateMerge->setObjectName("FlowIntegrateMerge");
  mIntegrateRebase = new QRadioButton(tr("Rebase the current branch"), mIntegrateStrategy); mIntegrateRebase->setObjectName("FlowIntegrateRebase");
  strategies->addWidget(mIntegrateMerge); strategies->addWidget(mIntegrateRebase); mIntegrateMerge->setChecked(true);
  connect(mIntegrateRebase, &QRadioButton::toggled, mRebase, &QCheckBox::setChecked);
  mFetch = new QCheckBox(tr("Fetch latest commits before integrating"), operations); mFetch->setObjectName("FlowFetch");
  mDeleteRemote = new QCheckBox(tr("Delete the remote feature branch after finishing"), operations); mDeleteRemote->setObjectName("FlowDeleteRemote");
  mCommitMessage = new QPlainTextEdit(operations); mCommitMessage->setObjectName("FlowCommitMessage"); mCommitMessage->setMaximumHeight(105);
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
  mFastForward->setItemText(0, tr("Strategy default"));
  mFastForward->addItem(tr("Allow fast-forward"), git::GitFlow::Options::AllowFastForward);
  mFastForward->addItem(tr("Always create a merge commit"), git::GitFlow::Options::MergeCommit);
  mFastForward->addItem(tr("Fast-forward only"), git::GitFlow::Options::FastForwardOnly);
  mFastForward->setToolTip(tr("Strategy default always creates a merge commit for Create merge commit; other strategies use repository configuration. Fast-forward only refuses to finish if the parent contains commits not included in the topic."));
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
  connect(mCommitMessage, &QPlainTextEdit::textChanged, this, [this] {
    const auto message = mCommitMessage->toPlainText();
    QSignalBlocker merge(mMergeMessage), squash(mSquashMessage); mMergeMessage->setText(message); mSquashMessage->setText(message);
  });
  for (auto field : {mMergeMessage, mSquashMessage}) connect(field, &QLineEdit::textChanged, this, [this, field](const QString &text) {
    const bool squash = mFinishStrategy->currentData().toInt() == git::GitFlow::Options::SquashStrategy;
    if ((field == mSquashMessage) != squash) return;
    QSignalBlocker guard(mCommitMessage); mCommitMessage->setPlainText(text);
  });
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
  addField(tr("Branch type"), mTopic);
  addField(tr("Operation"), mOperation);
  addField(tr("Name"), mName);
  mStartNameRow = new QWidget(operations);
  mStartNameRow->setObjectName("FlowStartNameRow");
  auto startNameLayout = new QVBoxLayout(mStartNameRow);
  startNameLayout->setContentsMargins(0, 0, 0, 0);
  startNameLayout->addWidget(new QLabel(tr("Name"), mStartNameRow));
  startNameLayout->addWidget(mStartName);
  addRow(mStartNameRow);
  addRow(mTrackHint);
  addField(tr("Start from"), mStartPoint);
  addField(tr("Before Start"), mStartFetch);
  addRow(mKeep);
  addRow(mFinishStrategies);
  mFinishStrategy->hide();
  addRow(mRebase);
  addRow(mIntegrateStrategy);
  addField(tr("Commit message"), mCommitMessage);
  addRow(mDeleteLocal);
  addRow(mFetch);
  addRow(mDeleteRemote);
  addField(tr("Tag message"), mMessage);
  addRow(mAdvancedFinish);
  addRow(mFinishOptions);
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
  mOutput->setMaximumHeight(160); mOutput->hide();
  mShowOutput = new QToolButton(this); mShowOutput->setObjectName("FlowShowOutput"); mShowOutput->setText(tr("Show output")); mShowOutput->setCheckable(true);
  connect(mShowOutput, &QToolButton::toggled, mOutput, &QWidget::setVisible);
  layout->addWidget(mShowOutput); layout->addWidget(mOutput);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  buttons->addButton(mInitialize, QDialogButtonBox::ActionRole); buttons->addButton(mRun, QDialogButtonBox::ActionRole);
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
    const auto pending = mFlow.recovery();
    if (success && !pending.active && pending.error.isEmpty()) {
      accept();
      return;
    }
    reload();
    if (!mFlow.recovery().active) {
      mStatus->setText(success ? tr("Git Flow completed. Repository refreshed.")
                               : tr("Git Flow stopped. Review the output for details."));
      mStatus->show();
    }
    if (!success) {
      mShowOutput->setChecked(true);
      if (pending.error.isEmpty() && mFlow.configuration().error.isEmpty() && !git::GitFlow::version().isEmpty())
        MainWindow::showOperationError(this, tr("Git Flow"),
            mOutput->toPlainText().trimmed().isEmpty() ? tr("Git Flow stopped before completing the operation.")
                                                     : mOutput->toPlainText().trimmed(), mView->repo().workdir().path());
    }
  });
  mReferenceUpdates = connect(mView->repo().notifier(), &git::RepositoryNotifier::referenceUpdated, this, [this] {
    if (!mFlow.isRunning() && mFlow.recovery().active) reload();
  });
  reload();
  const auto context = git::GitFlowContext::read(mView->repo().workdir().path());
  if (context.primary == git::GitFlowContext::Recover) selectRecovery();
  else if (!context.configuration.initialized || !context.error.isEmpty()) selectConfiguration();
  else if (context.primary == git::GitFlowContext::Integrate) selectOperation(context.topic, "update", context.name);
  else if (context.primary == git::GitFlowContext::Finish) selectOperation(context.topic, "finish", context.name);
  else selectOperation(context.configuration.topics.contains("feature") ? "feature" : context.configuration.topics.value(0), "start");
}

GitFlowDialog::~GitFlowDialog() {
  // QWidget teardown can still alter focus/current indexes of visible children.
  // Do not call back into the dialog after its derived state is destroyed.
  disconnect(mReferenceUpdates);
  disconnect(&mFlow, nullptr, this, nullptr);
  for (auto sender : findChildren<QObject *>())
    disconnect(sender, nullptr, this, nullptr);
}

void GitFlowDialog::reload() {
  auto config = mFlow.configuration();
  auto pending = mFlow.recovery();
  QString version = git::GitFlow::version();
  bool available = !version.isEmpty();
  mControls->setEnabled(!pending.active && pending.error.isEmpty());
  mControls->setVisible(!pending.active && pending.error.isEmpty());
  mPages->setCurrentIndex(mConfiguration || !config.initialized ? 0 : 1);
  mRecoveryBox->setVisible(pending.active || !pending.error.isEmpty());
  auto gitIndex = mView->repo().index();
  const bool ready = gitIndex.reload() && !gitIndex.hasConflicts();
  mContinue->setEnabled(available && pending.active && pending.error.isEmpty() && ready);
  mContinue->setToolTip(ready ? tr("Continue the pending Git Flow operation") : tr("Resolve and stage all conflicts before continuing"));
  mAbort->setEnabled(available && pending.active && pending.error.isEmpty());
  mContinue->setText(pending.currentStep == "remote_cleanup" ? tr("Retry Remote Deletion") : tr("Continue"));
  mAbort->setText(pending.currentStep == "remote_cleanup" ? tr("Keep Remote Branch") : tr("Abort"));
  if (!pending.error.isEmpty()) {
    mRecoveryStatus->setText(pending.error);
    MainWindow::showOperationError(this, tr("Read Git Flow recovery"), pending.error, mView->repo().workdir().path());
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
    if (pending.currentStep == "remote_cleanup") mRecoveryStatus->setText(tr("The local finish is complete. Remote branch cleanup is pending. Continue retries only that cleanup; Abort keeps the local finish and cancels remote deletion."));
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
  {
    QSignalBlocker topicChange(mTopic);
    mTopic->clear();
    for (const auto &type : {"feature", "release", "hotfix", "bugfix", "support"}) {
      if (config.topics.contains(type))
        mTopic->addItem(type, type);
    }
    int index = mTopic->findData(currentTopic);
    if (index >= 0)
      mTopic->setCurrentIndex(index);
  }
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
      ? tr("The Git Flow engine is unavailable. Reinstall the application to restore it.") : QString());
  mStatus->setVisible(!mStatus->text().isEmpty());
  if (!mStatus->text().isEmpty())
    MainWindow::showOperationError(this, tr("Read Git Flow configuration"), mStatus->text(), mView->repo().workdir().path());
  updateConfiguration();
  updateNames();
}

QString GitFlowDialog::parentBranch() const {
  const auto config = mFlow.configuration();
  const auto topic = mTopic->currentData().toString();
  const auto fallback = topic == "hotfix" || topic == "support" || !config.topics.contains("release") ? config.main : config.develop;
  return mView->repo().gitConfig().value<QString>("gitflow.branch." + topic + ".parent", fallback);
}

void GitFlowDialog::updateConfiguration() {
  const bool full = mPreset->currentData() == "classic";
  for (auto field : {mDevelop, mReleasePrefix, mHotfixPrefix, mSupportPrefix, mTagPrefix}) {
    field->setVisible(full); field->setEnabled(full);
    if (auto label = mConfigForm->labelForField(field)) label->setVisible(full);
  }
  if (auto label = qobject_cast<QLabel *>(mConfigForm->labelForField(mMain)))
    label->setText(full ? tr("Production branch") : tr("Main development branch"));
}

void GitFlowDialog::updatePresentation() {
  const bool recovery = !mRecoveryBox->isHidden();
  mPages->tabBar()->hide();
  mInitialize->setVisible(mConfiguration && !recovery);
  mRun->setVisible(!mConfiguration && !recovery);
  mInitialize->setDefault(mConfiguration && !recovery); mRun->setDefault(!mConfiguration && !recovery);
  mShowOutput->setVisible(!mOutput->toPlainText().isEmpty());
  if (recovery) {
    setWindowTitle(tr("Git Flow Recovery")); mHeading->setText(tr("Complete the pending operation"));
    mSummary->clear(); return;
  }
  if (mConfiguration) {
    setWindowTitle(tr("Configure Git Flow")); mHeading->setText(tr("Configure the branch naming scheme"));
    mSummary->setText(tr("Choose Light for feature branches, or Full for separate development and production branches."));
    mInitialize->setText(tr("Apply")); return;
  }
  const auto operation = mOperation->currentData().toString(), topic = mTopic->currentData().toString();
  const auto label = topic == "feature" ? tr("Feature") : topic == "release" ? tr("Release")
      : topic == "hotfix" ? tr("Hotfix") : topic == "support" ? tr("Support") : topic;
  const auto parent = parentBranch();
  const auto config = mFlow.configuration();
  QString prefix = mView->repo().gitConfig().value<QString>("gitflow.branch." + topic + ".prefix");
  if (prefix.isEmpty()) prefix = topic == "feature" ? config.featurePrefix : topic == "release" ? config.releasePrefix
      : topic == "hotfix" ? config.hotfixPrefix : config.supportPrefix;
  mName->setProperty("flowPrefix", prefix);
  mStartName->setProperty("flowPrefix", prefix);
  const auto branch = prefix + (operation == "start" ? mStartName->text() : mName->currentText());
  if (operation == "start") {
    setWindowTitle(tr("Start %1").arg(label)); mHeading->setText(tr("Start a new %1").arg(topic));
    mSummary->setText(tr("Resulting branch: %1").arg(branch)); mRun->setText(tr("Start"));
  } else if (operation == "update") {
    setWindowTitle(tr("Integrate %1").arg(parent)); mHeading->setText(tr("Integrate commits from '%1'").arg(parent));
    mSummary->setText(tr("Merge or rebase commits from %1 into %2. With Fetch enabled, first merge the current branch's fetched upstream to preserve remote commits. Continue Integration resumes both steps after resolving conflicts.").arg(parent, branch)); mRun->setText(tr("Integrate"));
    mIntegrateMerge->setText(tr("Merge from '%1'").arg(parent)); mIntegrateRebase->setText(tr("Rebase current %1 onto '%2'").arg(topic, parent));
  } else if (operation == "finish") {
    setWindowTitle(tr("Finish %1").arg(label)); mHeading->setText(tr("Finish current %1").arg(topic));
    mSummary->setText(tr("Choose how to integrate %1 into %2.").arg(branch, parent)); mRun->setText(tr("Finish"));
    mDeleteLocal->setText(tr("Delete local %1 branch").arg(topic)); mDeleteRemote->setText(tr("Delete the remote %1 branch after finishing").arg(topic));
    mFinishRebase->setText(tr("Rebase onto '%1'").arg(parent));
  } else {
    setWindowTitle(operation == "track" ? tr("Track %1").arg(label) : tr("Publish %1").arg(label));
    mHeading->setText(windowTitle()); mSummary->setText(branch); mRun->setText(operation == "track" ? tr("Track") : tr("Publish"));
  }
  mInitialize->hide();
}

void GitFlowDialog::updateNames() { refreshNames(); }

void GitFlowDialog::refreshNames(const QString &requestedName) {
  if (mRefreshingNames) return;
  QScopedValueRollback<bool> refreshing(mRefreshingNames, true);
  QString op = mOperation->currentData().toString();
  QString topic = mTopic->currentData().toString();
  // The reference keeps support branches long-lived; it has no Finish Support.
  auto model = qobject_cast<QStandardItemModel *>(mOperation->model());
  bool support = mTopic->currentData() == "support";
  if (model) {
    if (auto item = model->item(mOperation->findData("finish"))) item->setEnabled(!support);
  }
  if (support && op == "finish") {
    QSignalBlocker operationChange(mOperation);
    mOperation->setCurrentIndex(mOperation->findData("start"));
    op = "start";
  }
  mRun->setIcon(Icons::flow(op));
  QString name = mName->currentText();
  // Take an independent snapshot before changing the editable combo model;
  // Qt 6.4 CI exposed NUL characters after repeated clear/reinsert.
  name.detach();
  if (op == "track" && (mPreviousOperation != "track" || topic != mPreviousTopic)) name.clear();
  bool preserve = topic == mPreviousTopic;
  mPreviousTopic = topic;
  mPreviousOperation = op;
  const auto candidates = op == "track" ? mFlow.trackableBranches(topic)
      : op == "start" ? QStringList{} : mFlow.branches(topic);
  if (mNameModel->stringList() != candidates) {
    QSignalBlocker blocker(mName);
    // One reset keeps the completion model coherent instead of a sequence
    // of row removals/insertions against an active editable line.
    mName->hidePopup();
    mName->lineEdit()->deselect();
    mNameModel->setStringList(candidates);
  }
  const auto current = mFlow.currentName(topic);
  QString desired;
  if (!requestedName.isEmpty() && (op == "track" || candidates.contains(requestedName))) {
    desired = requestedName;
  } else if (op == "track") {
    // A Track draft may be a manually entered name not yet in the cached refs.
    desired = preserve && !name.isEmpty() ? name : candidates.value(0);
  } else if (preserve && !name.isEmpty() && mName->findText(name) >= 0)
    desired = name;
  else if (op != "start" && !current.isEmpty() && mName->findText(current) >= 0)
    desired = current;
  else
    desired = candidates.value(0);
  desired.detach();
  const auto desiredRow = mName->findText(desired);
  if (mName->currentIndex() != desiredRow)
    mName->setCurrentIndex(desiredRow);
  if (mName->currentText() != desired)
    mName->setEditText(desired);
  bool finish = op == "finish";
  mKeep->setEnabled(finish);
  mKeep->hide(); mDeleteLocal->setVisible(finish);
  mRebase->setEnabled(op == "update");
  mRebase->hide(); mIntegrateStrategy->setVisible(op == "update");
  mRebase->setText(tr("Force rebase"));
  mRebase->setToolTip(tr("When unchecked, use the repository's configured downstream strategy."));
  mFinishStrategy->setEnabled(finish);
  auto visibility = [this](QWidget *field, bool visible) {
    field->setVisible(visible);
    if (auto label = mOperationLabels.value(field)) label->setVisible(visible);
  };
  mFinishStrategy->hide();
  mFinishStrategies->setVisible(finish);
  const auto finishStrategy = mFinishStrategy->currentData().toInt();
  { QSignalBlocker merge(mFinishMerge), squash(mFinishSquash), rebase(mFinishRebase);
    mFinishMerge->setChecked(finishStrategy == git::GitFlow::Options::MergeStrategy || finishStrategy == git::GitFlow::Options::ConfiguredStrategy);
    mFinishSquash->setChecked(finishStrategy == git::GitFlow::Options::SquashStrategy);
    mFinishRebase->setChecked(finishStrategy == git::GitFlow::Options::RebaseStrategy);
  }
  visibility(mMessage, finish && topic != "feature");
  visibility(mTopic, false); visibility(mOperation, false);
  visibility(mName, op != "start" && (op == "track" || mFixedName.isEmpty()));
  mStartNameRow->setVisible(op == "start");
  visibility(mCommitMessage, finish);
  mFetch->setVisible(finish || op == "update"); mFetch->setText(finish ? tr("Fetch latest commits before finishing") : tr("Fetch latest commits before integrating"));
  mDeleteRemote->setVisible(finish);
  visibility(mStartPoint, op == "start");
  visibility(mStartFetch, op == "start");
  mTrackHint->setVisible(op == "track");
  mTrackHint->setText(tr("Cached remote-only branches from %1. Fetch to refresh this list, or enter a name without the configured prefix.")
                        .arg(mFlow.configuration().remote));
  mAdvancedFinish->setVisible(finish); mAdvancedFinish->setText(tr("Advanced options"));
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
  updatePresentation();
  const bool compactStart = !mConfiguration && mRecoveryBox->isHidden() && op == "start";
  setMinimumWidth(compactStart ? 300 : 520);
}

void GitFlowDialog::execute() {
  git::GitFlow::Options options;
  options.keep = mKeep->isChecked();
  options.startFetch = static_cast<git::GitFlow::Options::Choice>(mStartFetch->currentData().toInt());
  options.rebase = mOperation->currentData() == "update" && mRebase->isChecked();
  options.updateStrategy = mIntegrateRebase->isChecked() ? git::GitFlow::Options::RebaseStrategy : git::GitFlow::Options::MergeStrategy;
  options.updateFetch = options.finishFetch = mFetch->isChecked() ? git::GitFlow::Options::Enabled : git::GitFlow::Options::Disabled;
  options.deleteRemote = mDeleteRemote->isChecked();
  options.strategy = static_cast<git::GitFlow::Options::Strategy>(mFinishStrategy->currentData().toInt());
  options.fastForward = static_cast<git::GitFlow::Options::FastForward>(mFastForward->currentData().toInt());
  if (options.strategy == git::GitFlow::Options::MergeStrategy &&
      options.fastForward == git::GitFlow::Options::ConfiguredFastForward)
    options.fastForward = git::GitFlow::Options::MergeCommit;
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
  if (mOperation->currentData() == "finish") options.mergeMessage = options.squashMessage = mCommitMessage->toPlainText().trimmed();
  options.updateMessage = mUpdateMessage->text().trimmed();
  options.keepWorktree = mKeepWorktree->isChecked();
  options.skipHooks = mSkipHooks->isChecked();
  if (mStartPoint->isEnabled()) {
    int index = mStartPoint->currentIndex();
    options.startPoint = index >= 0 && mStartPoint->currentText() == mStartPoint->itemText(index)
        ? mStartPoint->itemData(index).toString() : mStartPoint->currentText().trimmed();
  }
  QString op = mOperation->currentData().toString();
  if (op == "start") BranchNameInput::normalize(mStartName);
  const auto name = op == "start" ? mStartName->text() : mName->currentText().trimmed();
  if (op == "start" && !git::Branch::isNameValid(name)) {
    mStatus->setText(tr("Enter a valid branch name."));
    mStatus->show();
    MainWindow::showOperationError(this, windowTitle(), mStatus->text(), mView->repo().workdir().path());
    return;
  }
  if (op == "finish") {
    const auto error = git::GitFlow::finishOptionsError(options);
    if (!error.isEmpty()) {
      mStatus->setText(error); mStatus->show();
      MainWindow::showOperationError(this, windowTitle(), error, mView->repo().workdir().path());
      return;
    }
  }
  auto args = git::GitFlow::operationArguments(mTopic->currentData().toString(), op,
                                               name, options);
  if (args.isEmpty()) {
    mStatus->setText(tr("Enter a valid branch name."));
    mStatus->show();
    MainWindow::showOperationError(this, windowTitle(), mStatus->text(), mView->repo().workdir().path());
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
    if (op == "finish" && options.deleteRemote) question += '\n' + tr("The remote topic branch will also be deleted after the local finish completes.");
    if (op == "finish" && options.skipHooks) question += '\n' + tr("Commit hooks will be skipped.");
    if (QMessageBox::question(this, tr("Git Flow"), question) != QMessageBox::Yes)
      return;
  }
  launch(args);
}

void GitFlowDialog::launch(const QStringList &args) {
  if (mView->nativeReplayActive() || mView->historicalChangesActive()) {
    hide();
    mView->routeNativeReplayOwner(tr("Git Flow"));
    return;
  }
  if (mView->routeNativeReplayOwner(tr("Git Flow"))) return;
  mControls->setEnabled(false);
  mRun->setEnabled(false); mInitialize->setEnabled(false);
  mContinue->setEnabled(false);
  mAbort->setEnabled(false);
  mStatus->setText(tr("Running %1…").arg(windowTitle())); mStatus->show();
  if (!mFlow.run(args)) {
    reload();
    const auto pending = mFlow.recovery();
    if (pending.error.isEmpty() && mFlow.configuration().error.isEmpty() && !git::GitFlow::version().isEmpty())
      MainWindow::showOperationError(this, windowTitle(),
          mOutput->toPlainText().trimmed().isEmpty() ? tr("Git Flow could not start. Review the repository state and try again.")
                                                   : mOutput->toPlainText().trimmed(), mView->repo().workdir().path());
  }
}

void GitFlowDialog::reject() {
  if (!mFlow.isRunning())
    QDialog::reject();
}

void GitFlowDialog::selectOperation(const QString &topic, const QString &operation, const QString &name) {
  // A programmatic operation switch is one transaction. In particular, do not
  // refresh while the topic/operation is only partially selected or rebuild
  // the editable name model again when setting the default finish strategy.
  QSignalBlocker topicChange(mTopic), operationChange(mOperation),
      strategyChange(mFinishStrategy);
  mConfiguration = false; mFixedName = operation == "start" ? QString() : name;
  int type = mTopic->findData(topic);
  if (type >= 0) mTopic->setCurrentIndex(type);
  int action = mOperation->findData(operation);
  if (action >= 0) mOperation->setCurrentIndex(action);
  mPages->setCurrentIndex(mTopic->count() ? 1 : 0);
  if (operation == "start") {
    auto base = mView->repo().gitConfig().value<QString>("gitflow.branch." + topic + ".startpoint", parentBranch());
    auto index = mStartPoint->findData(base); if (index < 0) index = mStartPoint->findData("refs/heads/" + base);
    if (index >= 0) mStartPoint->setCurrentIndex(index); else mStartPoint->setEditText(base);
  }
  if (operation == "finish") {
    if (mFinishStrategy->currentData().toInt() == git::GitFlow::Options::ConfiguredStrategy) {
      const auto strategy = mView->repo().gitConfig().value<QString>("gitflow.branch." + topic + ".upstreamstrategy", "merge");
      const auto value = strategy == "rebase" ? git::GitFlow::Options::RebaseStrategy : strategy == "squash" ? git::GitFlow::Options::SquashStrategy : git::GitFlow::Options::MergeStrategy;
      mFinishStrategy->setCurrentIndex(mFinishStrategy->findData(value));
    }
    mDeleteLocal->setChecked(true);
  }
  refreshNames(name);
  if (operation == "finish") {
    const auto message = tr("Finish %1%2").arg(mName->property("flowPrefix").toString(), mName->currentText());
    if (mCommitMessage->toPlainText().isEmpty() || mCommitMessage->toPlainText() == mDefaultMessage) mCommitMessage->setPlainText(message);
    mDefaultMessage = message;
  }
  adjustSize();
  if (operation == "start") resize(300, height());
}

void GitFlowDialog::selectConfiguration() {
  mConfiguration = true;
  mPages->setCurrentIndex(0);
  setMaximumWidth(QWIDGETSIZE_MAX);
  setMinimumWidth(520);
  updateConfiguration(); updatePresentation(); adjustSize();
}

void GitFlowDialog::selectRecovery(bool abort) {
  updatePresentation(); adjustSize();
  (abort ? mAbort : mContinue)->setFocus();
}
