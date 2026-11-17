//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "RepoView.h"
#include "BlameEditor.h"
#include "CommitList.h"
#include "CommitEditor.h"
#include "CommitToolBar.h"
#include "DetailView.h"
#include "EditorWindow.h"
#include "History.h"
#include "MainWindow.h"
#include "MenuBar.h"
#include "PathspecWidget.h"
#include "qtsupport.h"
#include "ReferenceWidget.h"
#include "RemoteCallbacks.h"
#include "RemoteHistoryDialog.h"
#include "UndoIndexRecoveryDialog.h"
#include "InteractiveRebaseDialog.h"
#include "GitFlowDialog.h"
#include "git/GitFlow.h"
#include "BisectDialog.h"
#include "SubtreeDialog.h"
#include "SearchField.h"
#include "DoubleTreeWidget.h"
#include "FileContextMenu.h"
#include "TreeView.h"
#include "IndexEditorDialog.h"
#include "git/UndoLastCommit.h"
#include "git/SelectiveStash.h"
#include "git/CommitScope.h"
#include "git/PullRebase.h"
#include "ToolBar.h"
#include "Debug.h"
#include "app/Application.h"
#include "conf/Settings.h"
#include "dialogs/AmendDialog.h"
#include "git/DiscardWorkflow.h"
#include "dialogs/CheckoutDialog.h"
#include "dialogs/CommitDialog.h"
#include "dialogs/DeleteBranchDialog.h"
#include "dialogs/DeleteTagDialog.h"
#include "dialogs/NewBranchDialog.h"
#include "dialogs/RemoteDialog.h"
#include "dialogs/ResetDialog.h"
#include "dialogs/RenameBranchDialog.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/TagDialog.h"
#include "editor/TextEditor.h"
#include "git/Config.h"
#include "git/Index.h"
#include "git/Rebase.h"
#include "git/RevWalk.h"
#include "git/Signature.h"
#include "git/TagRef.h"
#include "git/Tree.h"
#include "git/Signature.h"
#include "git2/merge.h"
#include "git2/config.h"
#include "git2/repository.h"
#include "git2/transaction.h"
#include "git2/sys/errors.h"
#include "host/Accounts.h"
#include "index/Index.h"
#include "log/LogEntry.h"
#include "log/LogView.h"
#include "tools/ShowTool.h"
#include "watcher/RepositoryWatcher.h"
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QMessageBox>
#include <QtNetwork>
#include <QPushButton>
#include <QSettings>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QLabel>
#include <QApplication>
#include <QAbstractItemView>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QTextDocumentFragment>
#include <QtConcurrent>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QComboBox>
#include <QSpinBox>
#include <QRadioButton>
#include <QLabel>
#include <climits>

#if defined(Q_OS_WIN)
#include <Windows.h>
#include <memory>
#endif

namespace {

const QString kMsgFmt = "%1 - <span style='color: gray'>%2</span>";

QString msg(const git::Commit &commit) {
  QString summary = commit.summary(git::Commit::SubstituteEmoji);
  return kMsgFmt.arg(commit.link(), summary);
}

QByteArray checkoutGit(const QString &root, const QStringList &arguments, bool *ok = nullptr) {
  QProcess process; process.setWorkingDirectory(root);
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0");
  process.setProcessEnvironment(env);
  process.start("git", arguments); process.closeWriteChannel();
  const bool success = process.waitForFinished(10000) && process.exitStatus() == QProcess::NormalExit && !process.exitCode();
  if (ok) *ok = success;
  return success ? process.readAllStandardOutput() : process.readAllStandardError();
}

QByteArray checkoutHeadKey(const QString &root) {
  bool ok = false;
  const auto head = checkoutGit(root, {"rev-parse", "--verify", "HEAD"}, &ok).trimmed();
  if (!ok) return {};
  return checkoutGit(root, {"symbolic-ref", "-q", "HEAD"}).trimmed() + '\0' + head;
}

git::SelectiveStashResult checkoutStashSnapshot(const QString &root) {
  QStringList paths;
  for (const auto &args : {QStringList{"diff", "--cached", "--name-only", "--no-renames", "-z", "HEAD", "--"},
                           QStringList{"diff", "--name-only", "--no-renames", "-z", "--"},
                           QStringList{"ls-files", "--others", "--exclude-standard", "-z"}}) {
    bool ok = false; const auto bytes = checkoutGit(root, args, &ok);
    if (!ok) { git::SelectiveStashResult result; result.error = QString::fromUtf8(bytes); return result; }
    for (const auto &path : bytes.split('\0')) if (!path.isEmpty()) {
      if (QString::fromUtf8(path).toUtf8() != path) {
        git::SelectiveStashResult result; result.error = RepoView::tr("A local filename cannot be represented safely as UTF-8."); return result;
      }
      paths << QString::fromUtf8(path);
    }
  }
  paths.removeDuplicates();
  return git::SelectiveStash::inspect(root, paths);
}

QString workspaceHeadRef(const git::Repository &repo) {
  const auto head = repo.head();
  if (!head.isValid()) return {};
  return head.qualifiedName() + (head.isLocalBranch() || !head.target().isValid() ? QString() : ':' + head.target().id().toString());
}

class CheckoutCallbacks : public QObject,
                          public git::Repository::CheckoutCallbacks {
  Q_OBJECT

public:
  CheckoutCallbacks(LogEntry *log, int flags, QObject *parent = nullptr)
      : QObject(parent), mLog(log), mFlags(flags) {
    // Connect with automatic type.
    connect(this, &CheckoutCallbacks::queueNotify, this,
            &CheckoutCallbacks::notifyImpl);
  }

  QStringList conflicts() const { return mConflicts; }

  int flags() const override { return mFlags | GIT_CHECKOUT_NOTIFY_CONFLICT; }

  bool notify(char status, const QString &path) override {
    emit queueNotify(status, path);
    return true;
  }

  void progress(const QString &path, int current, int total) override {
    Q_UNUSED(path)

    // Add entries all at once.
    if (current == total && !mEntries.isEmpty())
      mLog->addEntries(mEntries);
  }

signals:
  void queueNotify(char status, const QString &path);

private:
  void notifyImpl(char status, const QString &path) {
    LogEntry *entry = new LogEntry(LogEntry::File, path, QString());
    entry->setStatus(status);
    mEntries.append(entry);

    if (status == '!')
      mConflicts.append(path);
  }

  LogEntry *mLog;
  int mFlags;

  QStringList mConflicts;
  QList<LogEntry *> mEntries;
};

class ScopedCollapse {
public:
  ScopedCollapse(LogView *view) : mView(view) {
    mView->setCollapseEnabled(false);
  }

  ~ScopedCollapse() { mView->setCollapseEnabled(true); }

private:
  LogView *mView;
};

} // namespace

RepoView::RepoView(const git::Repository &repo, MainWindow *parent)
    : QSplitter(Qt::Vertical, parent), mRepo(repo) {
  setHandleWidth(0);
  setAttribute(Qt::WA_DeleteOnClose);

  // Start (or restart) indexing after any reference is updated.
  git::RepositoryNotifier *notifier = repo.notifier();
  connect(notifier, &git::RepositoryNotifier::referenceUpdated, this,
          &RepoView::startIndexing);

  MenuBar *menuBar = MenuBar::instance(parent);
  connect(this, &RepoView::statusChanged, menuBar, &MenuBar::updateStash);
  connect(notifier, &git::RepositoryNotifier::stateChanged, menuBar,
          &MenuBar::updateBranch);
  connect(notifier, &git::RepositoryNotifier::rebaseInitError, this,
          &RepoView::rebaseInitError);
  connect(notifier, &git::RepositoryNotifier::rebaseAboutToRebase, this,
          &RepoView::rebaseAboutToRebase);
  connect(notifier, &git::RepositoryNotifier::rebaseCommitInvalid, this,
          &RepoView::rebaseCommitInvalid);
  connect(notifier, &git::RepositoryNotifier::rebaseFinished, this,
          &RepoView::rebaseFinished);
  connect(notifier, &git::RepositoryNotifier::rebaseCommitSuccess, this,
          &RepoView::rebaseCommitSuccess);
  connect(notifier, &git::RepositoryNotifier::rebaseConflict, this,
          &RepoView::rebaseConflict);

  ToolBar *toolBar = parent->toolBar();
  connect(this, &RepoView::statusChanged, toolBar, &ToolBar::updateStash);

  // Initialize index.
  mIndex = new Index(repo, this);
  SearchField *searchField = toolBar->searchField();
  connect(&mIndexer, &QProcess::started, this, [searchField] {
    searchField->setPlaceholderText(tr("Indexing..."));
  });
  using Signal = void (QProcess::*)(int, QProcess::ExitStatus);
  auto signal = static_cast<Signal>(&QProcess::finished);
  connect(&mIndexer, signal, this,
          [this, searchField](int code, QProcess::ExitStatus status) {
            Q_UNUSED(code)

            searchField->setPlaceholderText(tr("Search"));
            if (status == QProcess::CrashExit) {
              QString text =
                  tr("The indexer worker process crashed. If this problem "
                     "persists please contact us at <TODO: "
                     "replace.support@gitahead.com>.");
              addLogEntry(text, tr("Indexer Crashed"));
            }

            if (mRestartIndexer) {
              mRestartIndexer = false;
              startIndexing();
            }
          });

  // Forward indexer stderr. Read from stdout.
  mIndexer.setProcessChannelMode(QProcess::ForwardedErrorChannel);
  connect(&mIndexer, &QProcess::readyReadStandardOutput, this, [this] {
    mIndexer.readAllStandardOutput();
    mIndex->reset();
  });

  // Initialize history.
  mHistory = new History(this);
  connect(mHistory, &History::changed, toolBar, &ToolBar::updateHistory);
  connect(mHistory, &History::changed, menuBar, &MenuBar::updateHistory);
  connect(this, &RepoView::statusChanged, [this](bool dirty) {
    if (!dirty)
      mHistory->clean();
  });

  mSideBar = new QWidget(this);
  QVBoxLayout *sidebarLayout = new QVBoxLayout(mSideBar);
  sidebarLayout->setContentsMargins(0, 0, 0, 0);
  sidebarLayout->setSpacing(0);

  QWidget *header = new QWidget(mSideBar);
  mNavigation = header;
  header->setObjectName("BranchesPanel");
  header->setProperty("repositoryView", QVariant::fromValue(static_cast<QObject *>(this)));
  QVBoxLayout *headerLayout = new QVBoxLayout(header);
  headerLayout->setContentsMargins(4, 4, 4, 4);
  headerLayout->setSpacing(4);

  // Create header tool bar.
  auto graphHeader = new QWidget(mSideBar);
  graphHeader->setObjectName("JournalHeader");
  auto graphHeaderLayout = new QHBoxLayout(graphHeader);
  graphHeaderLayout->setContentsMargins(0, 0, 0, 0);
  graphHeaderLayout->setSpacing(8);
  auto graphTitle = new QLabel(tr("Journal / Commit Graph"), graphHeader);
  graphHeaderLayout->addWidget(graphTitle);
  CommitToolBar *commitToolBar = new CommitToolBar(graphHeader);
  graphHeaderLayout->addWidget(commitToolBar, 1);
  sidebarLayout->addWidget(graphHeader);

  // Create reference list.
  mRefs = new ReferenceWidget(repo, ReferenceView::AllRefs, header);
  headerLayout->addWidget(mRefs);
  mRefs->setPersistent(true);

  connect(mRefs, &ReferenceWidget::referenceChanged, menuBar,
          &MenuBar::updateBranch);

  // Select HEAD branch when it changes.
  connect(notifier, &git::RepositoryNotifier::referenceUpdated, this,
          [this](const git::Reference &ref) {
            const auto currentHead = workspaceHeadRef(mRepo);
            if (mCommits && !mSpecialNavigationContext && currentHead != mWorkspaceHeadRef) {
              mWorkspaceHeadRef = currentHead;
              mCommits->setReference(mRepo.head());
            }
            if (ref.isValid() && ref.isHead()) {
              mCommits->suppressResetWalker(true);
              if (!mRefs->currentStash().isValid()) mRefs->select(ref, false);
              mCommits->suppressResetWalker(false);
              // Invalidate submodule cache when the HEAD changes.
              mRepo.invalidateSubmoduleCache();
            }
          });

  // Create pathspec chooser.
  mPathspec = new PathspecWidget(repo, header);
  headerLayout->addWidget(mPathspec);

  // Create commit list.
  if (!Settings::instance()->value(Setting::Id::ShowCommitsInCompactMode).isValid())
    Settings::instance()->setValue(Setting::Id::ShowCommitsInCompactMode, true);
  mCommits = new CommitList(mIndex, mSideBar);
  mWorkspaceHeadRef = workspaceHeadRef(mRepo);
  connect(mCommits, &CommitList::historySelectionChanged, menuBar, &MenuBar::updateBranch);
  mSideBar->setObjectName("JournalPanel");
  mCommits->setObjectName("CommitGraph");
  sidebarLayout->addWidget(mCommits);

  connect(commitToolBar, &CommitToolBar::settingsChanged, mCommits,
          &CommitList::resetSettings);
  connect(mRefs, &ReferenceWidget::referenceChanged, this, [this](const git::Reference &ref) {
    Q_UNUSED(ref)
    if (!mSpecialNavigationContext) return;
    clearSubtreePathFilter();
    mSpecialNavigationContext = false;
    mCommits->setReference(mRepo.head());
  });
  connect(mRefs, &ReferenceWidget::subtreeOperationRequested, this,
      [this](git::SubtreeWorkflow::Action action, const git::SubtreeWorkflow::Record &record) {
    openSubtree(action, record);
  });
  connect(mRefs, &ReferenceWidget::subtreeRootsChanged, mCommits, &CommitList::setSubtreeRoots);
  connect(mRefs, &ReferenceWidget::subtreeSelected, this, [this](const git::SubtreeWorkflow::Record &record) {
    mSpecialNavigationContext = true;
    if (mSubtreePathFilter.isEmpty()) mBeforeSubtreePathspec = mPathspec->pathspec();
    mSubtreePathFilter = record.prefix;
    mCommits->setReference(mRepo.head());
    setPathspec(record.prefix);
  });
  connect(mRefs, &ReferenceWidget::stashSelected, this, [this](const git::Commit &stash) {
    mSpecialNavigationContext = true;
    clearSubtreePathFilter();
    mCommits->setReference(mRepo.stashRef());
    mCommits->selectRange(stash.id().toString());
  });
  connect(mCommits, &CommitList::statusChanged, this, &RepoView::statusChanged);
  connect(mCommits, &CommitList::loadingChanged, this,
          &RepoView::loadingChanged);

  // Respond to pathspec change.
  connect(mPathspec, &PathspecWidget::pathspecChanged, this,
          [this](const QString &pathspec) {
            git::Config config = mRepo.appConfig();
            mCommits->setPathspec(pathspec,
                                  config.value<bool>("index.enable", true));
          });

  // Respond to search query change.
  connect(searchField, &SearchField::textChanged, mCommits,
          &CommitList::setFilter);
  connect(mIndex, &Index::indexReset, this,
          [this, searchField] { mCommits->setFilter(searchField->text()); });

  mDetails = new DetailView(repo, this);
  mDetails->setObjectName("FilesAndCommitPanel");
  mRecoveryBar = new QWidget(mDetails);
  mRecoveryBar->setObjectName("WorkspaceRecovery");
  auto recoveryLayout = new QHBoxLayout(mRecoveryBar);
  recoveryLayout->setContentsMargins(6, 3, 6, 3);
  mRecoveryLabel = new QLabel(mRecoveryBar); mRecoveryLabel->setWordWrap(true);
  mRecoveryLabel->setObjectName("WorkspaceRecoveryStatus");
  recoveryLayout->addWidget(mRecoveryLabel, 1);
  mRecoveryContinue = new QPushButton(tr("Continue"), mRecoveryBar);
  mRecoveryContinue->setObjectName("WorkspaceContinue");
  mRecoveryAbort = new QPushButton(tr("Abort"), mRecoveryBar);
  mRecoveryAbort->setObjectName("WorkspaceAbort");
  recoveryLayout->addWidget(mRecoveryContinue); recoveryLayout->addWidget(mRecoveryAbort);
  qobject_cast<QVBoxLayout *>(mDetails->layout())->insertWidget(0, mRecoveryBar);
  connect(mRecoveryContinue, &QPushButton::clicked, this, [this] { recoverOperation(false); });
  connect(mRecoveryAbort, &QPushButton::clicked, this, [this] { recoverOperation(true); });
  connect(notifier, &git::RepositoryNotifier::stateChanged, this, &RepoView::updateRecoveryBar);
  connect(notifier, &git::RepositoryNotifier::referenceUpdated, this, &RepoView::updateRecoveryBar);
  connect(mCommits, &CommitList::statusChanged, this, &RepoView::updateRecoveryBar);
  updateRecoveryBar();
  connect(mCommits, &CommitList::statusChanged, mDetails,
          &DetailView::updateCommitDialog);
  connect(mDetails->findChild<QDialog *>("WorkspaceCommitDialog"), &QDialog::finished,
          this, [this] { mFocusCommitRequested = false; });
  mChanges = mDetails->findChild<DoubleTreeWidget *>()->filePanel();
  mDetails->findChild<DoubleTreeWidget *>()->setObjectName("FilesPanel");
  for (auto tree : mDetails->findChild<DoubleTreeWidget *>()->findChildren<TreeView *>())
    connect(tree, &TreeView::filesSelected, parent->toolBar(), &ToolBar::updateRepository, Qt::QueuedConnection);

  // Respond to commit list selection change.
  connect(mCommits, &CommitList::diffSelected, this, &RepoView::diffSelected,
          Qt::ConnectionType::DirectConnection);
  connect(mCommits, &CommitList::diffLoading, mDetails,
          &DetailView::setLoading);

  // Refresh the diff when a whole directory is added to the index.
  // FIXME: This is a workaround.
  connect(notifier, &git::RepositoryNotifier::directoryStaged, this,
          QOverload<>::of(&RepoView::refresh), Qt::QueuedConnection);
  connect(notifier, &git::RepositoryNotifier::directoryAboutToBeStaged, this,
          [this](const QString &dir, int count, bool &allow) {
            if (!Settings::instance()->prompt(Prompt::Kind::Directories))
              return;

            QString title = tr("Stage Directory?");
            QString text = tr("Are you sure you want to stage '%1'?");
            QString info = tr("This will result in the addition of %1 files.");
            QString arg =
                (count < 0) ? tr("more than 100") : QString::number(count);
            QMessageBox dialog(QMessageBox::Question, title, text.arg(dir),
                               QMessageBox::Cancel, this);
            dialog.setInformativeText(info.arg(arg));
            QPushButton *button = dialog.addButton(tr("Stage Directory"),
                                                   QMessageBox::AcceptRole);

            QString cbText = tr("Stop prompting to stage directories");
            QCheckBox *cb = new QCheckBox(cbText, &dialog);
            dialog.setCheckBox(cb);

            dialog.exec();
            allow = (dialog.clickedButton() == button);
            if (cb->isChecked())
              Settings::instance()->setPrompt(Prompt::Kind::Directories, false);
          });

  // large file size warning
  connect(notifier, &git::RepositoryNotifier::largeFileAboutToBeStaged, this,
          [this](const QString &file, int size, bool &allow) {
            if (!Settings::instance()->prompt(Prompt::Kind::LargeFiles))
              return;

            QString title = tr("Stage Large File?");
            QString fmt =
                tr("Are you sure you want to stage '%1' with a size of %2?");
            QString text = fmt.arg(file, locale().formattedDataSize(size));
            QMessageBox dialog(QMessageBox::Question, title, text,
                               QMessageBox::Cancel, this);
            QPushButton *stage =
                dialog.addButton(tr("Stage"), QMessageBox::AcceptRole);

            QPushButton *track = nullptr;
            if (this->repo().lfsIsInitialized()) {
              track = dialog.addButton(tr("Track with LFS"),
                                       QMessageBox::RejectRole);
              dialog.setInformativeText(
                  tr("This repository has LFS enabled. Do you "
                     "want to track the file with LFS instead?"));
            }

            QString cbText = tr("Stop prompting to stage large files");
            QCheckBox *cb = new QCheckBox(cbText, &dialog);
            dialog.setCheckBox(cb);

            dialog.exec();
            allow = (dialog.clickedButton() == stage);
            if (cb->isChecked())
              Settings::instance()->setPrompt(Prompt::Kind::LargeFiles, false);

            if (dialog.clickedButton() == track)
              configureSettings(ConfigDialog::Lfs);
          });

  // Refresh when the workdir changes.
  RepositoryWatcher *watcher = RepositoryWatcher::create(repo, this);
  connect(notifier, &git::RepositoryNotifier::referenceUpdated, watcher,
          &RepositoryWatcher::cancelPendingNotification);

  mDetailSplitter = new QSplitter(Qt::Horizontal, this);
  mDetailSplitter->setObjectName("WorkspaceDetailsSplitter");
  mDetailSplitter->setChildrenCollapsible(false);
  mDetailSplitter->setHandleWidth(5);
  mDetailSplitter->addWidget(mSideBar);
  mDetailSplitter->addWidget(mDetails);
  mDetailSplitter->setStretchFactor(0, 1);
  mDetailSplitter->setStretchFactor(1, 1);
  connect(mDetailSplitter, &QSplitter::splitterMoved, this, [this] {
    saveWorkspaceState();
  });

  // Create log.
  mLogRoot = new LogEntry(this);
  if (auto main = qobject_cast<MainWindow *>(window()))
    main->observeOperationLog(mLogRoot, mRepo, this);
  connect(mLogRoot, &LogEntry::errorInserted, this, &RepoView::suspendLogTimer);

  mLogView = new LogView(mLogRoot, this);
  mLogView->setObjectName("OutputPanel");
  connect(mLogView, &LogView::linkActivated, this, &RepoView::visitLink);
  connect(mLogView, &LogView::operationCanceled, this,
          &RepoView::cancelRemoteTransfer);

  mLogTimer.setSingleShot(true);
  connect(&mLogTimer, &QTimer::timeout, this, [this] { setLogVisible(false); });

  QShortcut *esc = new QShortcut(tr("Esc"), mLogView);
  esc->setContext(Qt::WidgetWithChildrenShortcut);
  connect(esc, &QShortcut::activated, mLogView,
          [this] { setLogVisible(false); });

  connect(notifier, &git::RepositoryNotifier::indexStageError, this,
          [this] { error(mLogRoot, tr("stage")); });

  QObject *context = new QObject(this);
  connect(notifier, &git::RepositoryNotifier::lfsNotFound, context,
          [this, context] {
            QString text = tr("Git LFS was not found on the PATH. "
                              "<a href='https://git-lfs.github.com'>"
                              "Install Git LFS</a> to use LFS integration.");
            mLogRoot->addEntry(LogEntry::Error, text);
            delete context; // Disconnect after the first error.
          });

  addWidget(mDetailSplitter);
  addWidget(mChanges);
  addWidget(mLogView);
  setCollapsible(0, false);
  setStretchFactor(0, 1);
  setSizes({1, 0});

  connect(this, &QSplitter::splitterMoved,
          this, [this] {
    mIsLogVisible = (sizes().last() > 0);
    saveWorkspaceState();
  });

  // Restore splitter state.
  setWorkspaceLayout(static_cast<WorkspaceLayout>(
      QSettings().value("workspace/layout", int(WorkingTreeLayout)).toInt()));

  // Connect automatic fetch timer.
  connect(&mFetchTimer, &QTimer::timeout, this,
          [this] {
            const bool prune = Settings::instance()->value(Setting::Id::PruneAfterFetch).toBool();
            fetch(git::Remote(), false, false, nullptr, nullptr,
                  mRepo.appConfig().value<bool>("autoprune.enable", prune), 0, {}, {}, true);
          });
  // Workspace history follows the checked-out HEAD from its first load.
  // Navigation selection is independent and must not supply this initial ref.
  mCommits->setReference(mRepo.head());
}

void RepoView::diffSelected(const git::Diff diff, const QString &file,
                            bool spontaneous) {
  git::Diff diff2 = diff;
  mHistory->update(diff.isValid() ? location() : Location(),
                   spontaneous); // TODO: why this changes diff?
  mDetails->setDiff(diff2, file, mPathspec->pathspec());
  if (mFocusCommitRequested && commits().isEmpty()) {
    mFocusCommitRequested = false;
    mDetails->focusCommitEditor();
  }
}

RepoView::~RepoView() {
  setProperty("closing", true);
  for (auto tracked : mTrackedWindows) disconnect(tracked, nullptr, this, nullptr);
  if (auto focus = QApplication::focusWidget(); focus && isAncestorOf(focus)) focus->clearFocus();
  // Work around crash caused by clearing focus from the commit list
  // when it's destroyed. If it gets destroyed after the detail view
  // then the focus change may trigger the menu bar to query the mode
  // index from the already destroyed detail view.
  mCommits->clearFocus();
  delete mNavigation.data();
}

void RepoView::setWorkspaceLayout(WorkspaceLayout layout) {
  if (auto main = qobject_cast<MainWindow *>(window())) main->setPanelMaximized(false);
  emit workspaceLayoutAboutToChange();
  saveWorkspaceState();
  mWorkspaceReady = false;
  mWorkspaceLayout = layout == HistoryLayout ? HistoryLayout : WorkingTreeLayout;
  setHandleWidth(5);
  mSideBar->show();
  mDetails->show();
  mChanges->show();
  if (mWorkspaceLayout == HistoryLayout) {
    mDetailSplitter->insertWidget(0, mSideBar);
    mDetailSplitter->insertWidget(1, mDetails);
    mDetailSplitter->setSizes({800, 440});
    insertWidget(1, mChanges);
    setSizes({560, 300, 0});
  } else {
    mDetailSplitter->insertWidget(0, mDetails);
    insertWidget(1, mChanges);
    insertWidget(2, mSideBar);
    setSizes({310, 330, 170, 0});
    mDetailSplitter->setSizes({1});
  }
  setChildrenCollapsible(false);
  setCollapsible(count() - 1, true); // operation log is optional
  for (int i = 0; i < count(); ++i)
    setStretchFactor(i, i + 1 == count() ? 0 : 1);
  auto saved = QSettings().value(QString("workspace/%1/splitter").arg(int(mWorkspaceLayout))).toByteArray();
  if (!saved.isEmpty()) restoreState(saved);
  auto detail = QSettings().value(QString("workspace/%1/detailSplitter").arg(int(mWorkspaceLayout))).toByteArray();
  if (!detail.isEmpty()) mDetailSplitter->restoreState(detail);
  mIsLogVisible = sizes().last() > 0;
  mWorkspaceReady = true;
  QSettings().setValue("workspace/layout", int(mWorkspaceLayout));
  emit workspaceLayoutChanged();
}

void RepoView::saveWorkspaceState() const {
  if (!mWorkspaceReady) return;
  auto main = qobject_cast<MainWindow *>(window());
  if (main && main->isPanelMaximized()) return;
  QSettings settings;
  auto key = QString("workspace/%1/").arg(int(mWorkspaceLayout));
  settings.setValue(key + "splitter", saveState());
  settings.setValue(key + "detailSplitter", mDetailSplitter->saveState());
}

void RepoView::resetWorkspaceLayout() {
  if (auto main = qobject_cast<MainWindow *>(window())) main->setPanelMaximized(false);
  QSettings settings;
  auto key = QString("workspace/%1/").arg(int(mWorkspaceLayout));
  settings.remove(key + "splitter");
  settings.remove(key + "detailSplitter");
  mWorkspaceReady = false; // Do not overwrite the reset with the old geometry.
  setWorkspaceLayout(mWorkspaceLayout);
}

QWidget *RepoView::panelWidget(WorkspacePanel panel) const {
  switch (panel) {
    case BranchesPanel: return mNavigation;
    case FilesPanel: return mDetails->findChild<DoubleTreeWidget *>();
    case ChangesPanel: return mChanges;
    case JournalPanel: return mSideBar;
    case CommitPanel: return mDetails->findChild<CommitEditor *>();
    case OutputPanel: return mLogView;
  }
  return nullptr;
}

void RepoView::focusPanel(WorkspacePanel panel) {
  auto main = qobject_cast<MainWindow *>(window());
  if (main) {
    main->setPanelMaximized(false);
    if (panel == BranchesPanel) main->setSideBarVisible(true);
  }
  if (panel == OutputPanel) {
    setLogVisible(true);
    mLogTimer.stop();
  }
  if (panel == CommitPanel) {
    if (nativeInteractiveRebaseActive()) {
      openInteractiveRebase();
      return;
    }
    QStringList selected;
    if (commits().isEmpty() && mRepo.state() == GIT_REPOSITORY_STATE_NONE)
      if (auto files = mDetails->findChild<DoubleTreeWidget *>()) selected = files->selectedFiles();
    if (!mDetails->beginSelectedCommit(selected)) return;
    mFocusCommitRequested = !commits().isEmpty();
    if (!mCommits->selectRange("status", QString(), true)) mFocusCommitRequested = false;
    mDetails->focusCommitEditor();
    return;
  }
  auto root = panelWidget(panel);
  if (!root) return;
  if (main) main->revealPanel(root);
  if (root->focusPolicy() != Qt::NoFocus) {
    root->setFocus(Qt::ShortcutFocusReason);
    return;
  }
  for (auto child : root->findChildren<QWidget *>()) {
    if (child->isVisible() && child->isEnabled() &&
        (qobject_cast<QAbstractItemView *>(child) || qobject_cast<QPlainTextEdit *>(child) ||
         qobject_cast<TextEditor *>(child))) {
      child->setFocus(Qt::ShortcutFocusReason);
      return;
    }
  }
}

void RepoView::navigateChange(bool previous) {
  if (auto files = mDetails->findChild<DoubleTreeWidget *>())
    files->navigateChange(previous);
}

void RepoView::stageSelection(bool staged) {
  if (auto files = mDetails->findChild<DoubleTreeWidget *>())
    files->stageSelection(staged);
}

bool RepoView::isDiscardSelectionEnabled() const {
  if (mDiscardBusy || mRepo.isBare() || !commits().isEmpty()) return false;
  auto panel = mDetails->findChild<DoubleTreeWidget *>();
  const auto selected = panel ? panel->selectedFiles() : QStringList();
  if (selected.isEmpty()) return false;
  const auto status = mCommits->status();
  if (!status.isValid()) return false;
  for (int index = 0; index < status.count(); ++index) {
    if (status.status(index) == GIT_DELTA_UNMODIFIED || status.status(index) == GIT_DELTA_IGNORED) continue;
    const auto path = status.name(index);
    for (const auto &selection : selected)
      if (path == selection || path.startsWith(selection + '/')) return true;
  }
  return false;
}

void RepoView::discardSelection() {
  if (!isDiscardSelectionEnabled()) return;
  auto panel = mDetails->findChild<DoubleTreeWidget *>();
  const auto paths = panel ? panel->selectedFiles() : QStringList();
  if (paths.isEmpty()) return;
  promptToDiscardFiles(paths);
}

void RepoView::promptToDiscardFiles(const QStringList &inputPaths) {
  if (mDiscardBusy || inputPaths.isEmpty() || mRepo.isBare()) return;
  if (auto existing = findChild<QMessageBox *>("DiscardSelectionConfirmation")) {
    existing->raise(); existing->activateWindow(); return;
  }
  QStringList paths = inputPaths;
  // A renamed row selects both endpoints. Native status does not pair an
  // unstaged deletion with its untracked destination; include both before
  // the worker captures the exact files for confirmation and stale checks.
  const auto status = mCommits->status();
  if (status.isValid()) {
    for (int i = 0; i < status.count(); ++i) {
      if (status.status(i) != GIT_DELTA_RENAMED) continue;
      const auto endpoints = status.paths(i);
      for (const auto &prefix : inputPaths) {
        if (endpoints.first() == prefix || endpoints.first().startsWith(prefix + '/') ||
            endpoints.last() == prefix || endpoints.last().startsWith(prefix + '/')) {
          paths.append(endpoints);
          break;
        }
      }
    }
  }
  paths.removeDuplicates();
  const auto root = mRepo.workdir().path();
  auto report = [this](const QString &text) {
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Unable to discard changes"), text, QMessageBox::Ok, this);
    dialog->setObjectName("DiscardErrorDialog"); dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->open();
  };
  QStringList submodulePaths;
  for (const auto &submodule : mRepo.submodules())
    if (paths.contains(submodule.path())) submodulePaths << submodule.path();
  if (!submodulePaths.isEmpty()) {
    if (submodulePaths.size() != paths.size()) {
      report(tr("Discard submodules separately from ordinary files so their nested changes can be reviewed."));
      return;
    }
    // Keep the existing explicit submodule recovery path. Ordinary files use
    // the snapshot-checked native restore below.
    auto menu = new FileContextMenu(this, paths, mRepo.index(), this);
    for (auto action : menu->actions())
      if (action->objectName() == "file.discard" && action->isEnabled()) { action->trigger(); break; }
    menu->deleteLater();
    return;
  }
  mDiscardBusy = true;
  auto worker = new QFutureWatcher<git::DiscardSnapshot>(this);
  connect(worker, &QFutureWatcher<git::DiscardSnapshot>::finished, this, [this, worker, report] {
    const auto snapshot = worker->result(); worker->deleteLater(); mDiscardBusy = false;
    if (!snapshot.error.isEmpty()) { report(snapshot.error); return; }
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Discard Changes?"),
        tr("Discard changes in %n selected file(s)?", nullptr, snapshot.paths.size()), QMessageBox::Cancel, this);
    dialog->setObjectName("DiscardSelectionConfirmation");
    dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setTextFormat(Qt::PlainText);
    dialog->setInformativeText(tr("Discard staged and working changes in the listed files, restoring their HEAD version. "
        "Selected new files will be deleted. Other files and their staging are kept. This action cannot be undone."));
    dialog->setDetailedText(snapshot.paths.join('\n'));
    auto discard = dialog->addButton(tr("Discard Changes"), QMessageBox::DestructiveRole);
    discard->setObjectName("DiscardButton");
    connect(discard, &QPushButton::clicked, this, [this, snapshot, report] {
      if (mDiscardBusy) return;
      mDiscardBusy = true;
      auto apply = new QFutureWatcher<QString>(this);
      connect(apply, &QFutureWatcher<QString>::finished, this, [this, apply, report] {
        auto error = apply->result(); apply->deleteLater(); mDiscardBusy = false;
        // Native Git wrote through a separate handle; discard the cached index.
        if (!mRepo.index().reload() && error.isEmpty())
          error = tr("Discard completed, but the index could not be reloaded. Reopen the repository to refresh its state.");
        refresh();
        if (!error.isEmpty()) report(error);
      });
      apply->setFuture(QtConcurrent::run([snapshot] { return git::DiscardWorkflow::apply(snapshot); }));
    });
    dialog->open();
  });
  worker->setFuture(QtConcurrent::run([root, paths] { return git::DiscardWorkflow::inspect(root, paths); }));
}

void RepoView::trackDiffWindow(QWidget *window) {
  mTrackedWindows.append(window);
  connect(window, &QObject::destroyed, this,
          [this, window] { mTrackedWindows.removeAll(window); });
}

void RepoView::openIndexEditor(const QString &selectedPath) {
  if (mRepo.isBare()) return;
  QString path = selectedPath;
  if (path.isEmpty()) {
    const auto files = mDetails->findChild<DoubleTreeWidget *>();
    const auto indexes = files ? files->selectedIndices() : QModelIndexList();
    if (indexes.size() == 1) path = indexes.first().data(Qt::EditRole).toString();
  }
  if (path.isEmpty()) {
    auto message = new QMessageBox(QMessageBox::Information, tr("Index Editor"),
        tr("Select one working-tree file to edit its index content."), QMessageBox::Ok, this);
    message->setAttribute(Qt::WA_DeleteOnClose);
    message->open();
    return;
  }
  auto dialog = new IndexEditorDialog(mRepo, path, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  connect(dialog, &IndexEditorDialog::fileSaved, this, [this] { refresh(); });
  dialog->show();
}

void RepoView::undoLastCommit() {
  if (mUndoLastCommitBusy || mRepo.isBare() || (mWatcher && mWatcher->isRunning()))
    return;
  mUndoLastCommitBusy = true;
  const auto workdir = mRepo.workdir().path();
  auto inspected = new QFutureWatcher<git::UndoLastCommitResult>(this);
  connect(inspected, &QFutureWatcher<git::UndoLastCommitResult>::finished,
          this, [this, inspected] {
    const auto result = inspected->result();
    inspected->deleteLater();
    if (!result.ok()) {
      mUndoLastCommitBusy = false;
      auto message = new QMessageBox(QMessageBox::Warning, tr("Undo Last Commit"),
                                    result.error, QMessageBox::Ok, this);
      message->setAttribute(Qt::WA_DeleteOnClose);
      message->open();
      return;
    }
    const auto snapshot = result.snapshot;
    const auto target = snapshot.parent.isEmpty()
        ? tr("The branch will have no commits after this operation.")
        : snapshot.merge
            ? tr("This is a merge commit. The branch will return to its first parent, %1.")
                  .arg(QString::fromLatin1(snapshot.parent.left(12)))
            : tr("The branch will return to %1.").arg(QString::fromLatin1(snapshot.parent.left(12)));
    auto confirm = new QMessageBox(QMessageBox::Warning, tr("Undo Last Commit"),
        tr("Remove the last local commit from %1?\n\n%2")
            .arg(snapshot.branch.mid(11), snapshot.summary), QMessageBox::Cancel, this);
    confirm->setObjectName("UndoLastCommitConfirmation");
    confirm->setAttribute(Qt::WA_DeleteOnClose);
    confirm->setInformativeText(target + "\n\n" +
        tr("The index will be reset to the new HEAD, clearing current staging. "
           "Working files and untracked files will keep their exact current content. "
           "The removed commit's content will be compared with those working files. "
           "Any current staging will be kept in a separate recovery backup. "
           "No remote will be changed."));
    auto undo = confirm->addButton(tr("Undo Last Commit"), QMessageBox::AcceptRole);
    undo->setObjectName("ConfirmUndoLastCommit");
    confirm->setDefaultButton(QMessageBox::Cancel);
    connect(confirm, &QMessageBox::finished, this, [this, confirm, undo, snapshot] {
      if (confirm->clickedButton() != undo) {
        mUndoLastCommitBusy = false;
        return;
      }
      auto applied = new QFutureWatcher<git::UndoLastCommitResult>(this);
      connect(applied, &QFutureWatcher<git::UndoLastCommitResult>::finished,
              this, [this, applied] {
        const auto result = applied->result();
        applied->deleteLater();
        mUndoLastCommitBusy = false;
        refresh();
        if (result.ok() && result.changed) {
          if (auto editor = mDetails->findChild<CommitEditor *>())
            editor->offerUndoneMessage(result.snapshot.message);
        }
        if (!result.ok()) {
          auto message = new QMessageBox(QMessageBox::Warning, tr("Undo Last Commit"),
                                        result.error, QMessageBox::Ok, this);
          message->setAttribute(Qt::WA_DeleteOnClose);
          message->open();
        } else if (!result.recoveryPath.isEmpty()) {
          auto message = new QMessageBox(QMessageBox::Information, tr("Undo Last Commit"),
              tr("The commit was removed and staging was cleared. Working files were unchanged. "
                 "A backup keeps your previous staged content; see Details for its location."),
              QMessageBox::Ok, this);
          message->setObjectName("UndoLastCommitStagingBackup");
          message->setDetailedText(result.recoveryPath);
          message->setAttribute(Qt::WA_DeleteOnClose);
          message->open();
        }
      });
      applied->setFuture(QtConcurrent::run([snapshot] { return git::UndoLastCommit::apply(snapshot); }));
    });
    confirm->open();
  });
  inspected->setFuture(QtConcurrent::run([workdir] { return git::UndoLastCommit::inspect(workdir); }));
}

void RepoView::clean(const QStringList &untracked) {
  QString singular = tr("untracked file");
  QString plural = tr("untracked files");
  QString phrase = (untracked.count() == 1) ? singular : plural;
  QMessageBox *mb = new QMessageBox(
      QMessageBox::Warning, tr("Remove Untracked Files"),
      tr("Remove %1 %2?").arg(QString::number(untracked.count()), phrase),
      QMessageBox::Cancel, this);
  mb->setAttribute(Qt::WA_DeleteOnClose);
  mb->setInformativeText(tr("This action cannot be undone."));
  mb->setDetailedText(untracked.join('\n'));

  QPushButton *remove = mb->addButton(tr("Remove"), QMessageBox::AcceptRole);
  remove->setObjectName("RemoveButton");
  mb->setDefaultButton(remove);

  connect(remove, &QPushButton::clicked, [this, untracked] {
    for (const QString &name : untracked)
      repo().clean(name);
  });

  mb->show();
}

void RepoView::selectHead() { mRefs->select(mRepo.head()); }

void RepoView::selectFirstCommit() { mCommits->selectFirstCommit(); }

void RepoView::commit(bool force) { Q_UNUSED(force) focusPanel(CommitPanel); }

bool RepoView::isCommitEnabled() const { return mDetails->isCommitEnabled(); }

void RepoView::stage() { mDetails->stage(); }

bool RepoView::isStageEnabled() const { return mDetails->isStageEnabled(); }

void RepoView::unstage() { mDetails->unstage(); }

bool RepoView::isUnstageEnabled() const { return mDetails->isUnstageEnabled(); }

bool RepoView::isLoading() const { return mCommits->isLoading(); }

bool RepoView::isWorkingDirectoryDirty() const {
  git::Diff status = mCommits->status();
  if (!status.isValid())
    return false;

  // FIXME: Add option to stash untracked files?
  int count = status.count();
  for (int i = 0; i < count; ++i) {
    if (status.status(i) != GIT_DELTA_UNTRACKED)
      return true;
  }

  return false;
}

git::Reference RepoView::reference() const { return mRefs->currentReference(); }

void RepoView::selectReference(const git::Reference &ref) {
  mRefs->select(ref);
}

QList<git::Commit> RepoView::commits() const {
  return mCommits->selectedCommits();
}

git::Diff RepoView::diff() const { return mCommits->selectedDiff(); }

git::Diff RepoView::workingTreeDiff() const {
  auto diff = mCommits->status();
  if (diff.isValid() || mCommits->isLoading()) return diff;
  // Native status deliberately returns an invalid Diff for a clean worktree.
  // The composer still needs a real index-backed diff for message-only amend.
  const auto index = mRepo.index();
  return mRepo.stagedDiff(index);
}

void RepoView::cancelRemoteTransfer() {
  if (!mCallbacks)
    return;

  mCallbacks->setCanceled(true);
  QCoreApplication::processEvents();
  if (mWatcher && mWatcher->isRunning())
    mWatcher->waitForFinished();
}

void RepoView::cancelBackgroundTasks() {
  cancelIndexing();
  cancelRemoteTransfer();
  if (mSubtreeAbortWatcher && mSubtreeAbortWatcher->isRunning()) mSubtreeAbortWatcher->waitForFinished();
  mCommits->cancelStatus();
  mDetails->cancelBackgroundTasks();
}

void RepoView::visitLink(const QString &link) {
  ScopedCollapse collapse(mLogView);
  (void)collapse;

  QUrl url(link);
  QUrlQuery query(url.query());

  if (url.scheme() == "http" || url.scheme() == "https")
    QDesktopServices::openUrl(url);

  // Lookup reference.
  git::Reference ref;
  QString refName = query.queryItemValue("ref");
  if (!refName.isEmpty())
    ref = mRepo.lookupRef(refName);

  // commit id
  if (url.scheme() == "id") {
    if (ref.isValid())
      mRefs->select(ref);
    mCommits->selectRange(url.path(), query.queryItemValue("file"), true);
    return;
  }

  // submodule
  if (url.scheme() == "submodule") {
    openSubmodule(mRepo.lookupSubmodule(url.path()));
    return;
  }

  // actions
  if (url.scheme() != "action")
    return;

  QString action = url.path();
  if (action == "pull") {
    pull();
    return;
  }

  if (action == "push") {
    git::Remote remote;

    QString value = query.queryItemValue("to");
    if (!value.isEmpty())
      remote = mRepo.lookupRemote(value);

    if (query.queryItemValue("force") == "true") {
      promptToForcePush(remote, ref);
    } else {
      bool setUpstream = query.queryItemValue("set-upstream") == "true";
      push(remote, ref, QString(), setUpstream);
    }

    return;
  }

  if (action == "push-to") {
    RemoteDialog *dialog = new RemoteDialog(RemoteDialog::Push, this);
    dialog->open();
  }

  if (action == "add-remote") {
    ConfigDialog *dialog = configureSettings(ConfigDialog::Remotes);
    dialog->addRemote(query.queryItemValue("name"));
    return;
  }

  if (action == "stash") {
    promptToStash();
    return;
  }

  if (action == "unstash") {
    popStash();
    return;
  }

  if (action == "checkout") {
    if (ref.isValid()) {
      checkout(ref, query.queryItemValue("detach") == "true");
    } else {
      promptToCheckout();
    }

    return;
  }

  if (action == "fast-forward") {
    merge(FastForward, ref);
    return;
  }

  // Check for no-ff flag.
  MergeFlags flags;
  if (query.queryItemValue("no-ff") == "true")
    flags |= NoFastForward;

  if (action == "merge") {
    merge(flags | Merge, ref);
    return;
  }

  if (action == "rebase") {
    merge(flags | Rebase, ref);
    return;
  }

  if (action == "config") {
    if (query.queryItemValue("global") == "true") {
      SettingsDialog::openSharedInstance();
    } else {
      configureSettings(ConfigDialog::General);
    }

    return;
  }

  if (action == "amend") {
    amendCommit();
    return;
  }

  if (action == "revert") {
    revert(mRepo.lookupCommit(query.queryItemValue("id")));
    return;
  }

  if (action == "cherry-pick") {
    cherryPick(mRepo.lookupCommit(query.queryItemValue("id")));
    return;
  }

  if (action == "abort") {
    mergeAbort();
    return;
  }

  if (action == "sslverifyrepo") {
    if (mRepo.isValid()) {
      git::Config config = mRepo.gitConfig();
      config.setValue<bool>("http.sslVerify", false);
      QMessageBox msg(QMessageBox::Icon::Information, tr("Certificate Error"),
                      tr("SSL verification disabled for this repository"),
                      QMessageBox::Button::Ok);
      msg.setDetailedText(tr("[http]\n"
                             "  sslVerify = false\n\n"
                             "was added to %1/config")
                              .arg(mRepo.dir().path()));
      msg.exec();
    }
    return;
  }

  if (action == "sslverifygit") {
    git::Config config = git::Config::global();
    if (config.isValid()) {
      config.setValue<bool>("http.sslVerify", false);
      QMessageBox msg(QMessageBox::Icon::Information, tr("Certificate Error"),
                      tr("SSL verification disabled for all git repositories"),
                      QMessageBox::Button::Ok);
      msg.setDetailedText(tr("[http]\n"
                             "  sslVerify = false\n\n"
                             "was added to %1")
                              .arg(config.globalPath()));
      msg.exec();
    }
    return;
  }
}

Repository *RepoView::remoteRepo() {
  if (mRemoteRepoCached)
    return mRemoteRepo;

  // Look up remote account repository.
  git::Remote remote = mRepo.defaultRemote();
  mRemoteRepo = remote ? Accounts::instance()->lookup(remote.url()) : nullptr;
  mRemoteRepoCached = true;

  if (mRemoteRepo) {
    auto err =
        connect(mRemoteRepo->account(), &Account::pullRequestError, this,
                [this](const QString &name, const QString &message) {
                  LogEntry *parent =
                      addLogEntry(tr("Pull Request"), tr("Create"));
                  error(parent, tr("create pull request"), name, message);
                });

    connect(mRemoteRepo, &Repository::destroyed, this, [this, err] {
      disconnect(err);
      mRemoteRepo = nullptr;
      mRemoteRepoCached = false;
    });
  }

  return mRemoteRepo;
}

void RepoView::lfsInitialize() {
  LogEntry *entry = addLogEntry(tr("Git LFS"), tr("Initialize"));
  if (!mRepo.lfsInitialize()) {
    error(entry, tr("initialize"));
    return;
  }

  entry->addEntry(LogEntry::File, tr("Git LFS initialized."));
}

void RepoView::lfsDeinitialize() {
  LogEntry *entry = addLogEntry(tr("Git LFS"), tr("Deinitialize"));
  if (!mRepo.lfsDeinitialize()) {
    error(entry, tr("deinitialize"));
    return;
  }

  entry->addEntry(LogEntry::File, tr("Git LFS Deinitialized."));
}

bool RepoView::lfsSetLocked(const QStringList &paths, bool lock) {
  QStringList errors;
  QString verb = lock ? tr("Lock") : tr("Unlock");

  for (const QString &path : paths) {
    if (!repo().lfsSetLocked(path, lock))
      errors.append(
          tr("Unable to %1 '%2' - %3")
              .arg(verb.toLower(), path, git::Repository::lastError()));
  }

  if (errors.isEmpty())
    return true;

  LogEntry *entry = addLogEntry(tr("Git LFS"), verb);
  for (const QString &error : errors)
    entry->addEntry(LogEntry::Error, error);

  return false;
}

Location RepoView::location() const {
  git::Reference ref = mRefs->currentReference();
  if (!ref.isValid())
    return Location();

  QString name = ref.qualifiedName();
  return Location(name, mCommits->selectedRange(), mDetails->file());
}

void RepoView::setLocation(const Location &location) {
  mCommits->selectRange(location.id(), location.file());

  if (git::Reference ref = mRepo.lookupRef(location.ref())) {
    if (git::Reference current = mRefs->currentReference()) {
      if (ref.qualifiedName() != current.qualifiedName())
        mRefs->select(ref);
    }
  }
}

void RepoView::find() { mDetails->find(); }

void RepoView::findNext() { mDetails->findNext(); }

void RepoView::findPrevious() { mDetails->findPrevious(); }

void RepoView::startIndexing() {
  if (!mRepo.appConfig().value<bool>("index.enable", true))
    return;

  if (mIndexer.state() != QProcess::NotRunning) {
    mRestartIndexer = true;
    return;
  }

  QStringList args = {"--notify", "--background", mRepo.dir().path()};
  if (Index::isLoggingEnabled())
    args.prepend("--log");

  QDir dir(QCoreApplication::applicationDirPath());
#ifdef WIN32
  auto indexer_cmd = dir.filePath("gittyup-indexer.exe");
#else
  auto indexer_cmd = dir.filePath("gittyup-indexer");
#endif
  QFileInfo check_file(indexer_cmd);
  if (!check_file.isFile()) {
    Debug("No indexer found: " << indexer_cmd);
  }
  mIndexer.start(indexer_cmd, args);
}

void RepoView::cancelIndexing() {
  if (mIndexer.state() == QProcess::NotRunning)
    return;

  mIndexer.terminate();
  mIndexer.waitForFinished(5000);

  if (mIndexer.state() == QProcess::NotRunning)
    return;

  mIndexer.kill();
  mIndexer.waitForFinished(5000);
}

bool RepoView::isLogVisible() const { return mIsLogVisible; }

void RepoView::setLogVisible(bool visible) {
  if (auto main = qobject_cast<MainWindow *>(window())) main->setPanelMaximized(false);
  mLogTimer.stop();
  mLogView->setVisible(visible && !mLogView->property("outputDetached").toBool() &&
      !mLogView->property("workspacePanelHidden").toBool());
  if (visible == mIsLogVisible) return;
  mIsLogVisible = visible;
  auto parts = sizes();
  if (parts.isEmpty()) return;
  if (visible) {
    int available = 0;
    for (int i = 0; i + 1 < parts.size(); ++i) available += parts[i];
    int height = qMin(160, available / 3);
    for (int i = 0; i + 1 < parts.size(); ++i)
      parts[i] = qMax(1, parts[i] * (available - height) / qMax(1, available));
    parts.last() = height;
  } else {
    parts.last() = 0;
  }
  setSizes(parts);
  saveWorkspaceState();
  toolBar()->updateView();
  MenuBar::instance(this)->updateView();
}

LogEntry *RepoView::addLogEntry(const QString &text, const QString &title,
                                LogEntry *parent) {
  LogEntry *root = parent ? parent : mLogRoot;
  return root->addEntry(text, title);
}

LogEntry *RepoView::error(LogEntry *parent, const QString &action,
                          const QString &name, const QString &defaultError,
                          bool showDialog) {
  QString detail = git::Repository::lastError(defaultError);
  return operationError(parent, action, detail, name, showDialog);
}

LogEntry *RepoView::operationError(LogEntry *parent, const QString &action,
                                   const QString &detail, const QString &name,
                                   bool showDialog,
                                   const std::function<void(QMessageBox *)> &configure) {
  QString text = name.isEmpty()
                     ? tr("Unable to %1 - %2").arg(action, detail)
                     : tr("Unable to %1 '%2' - %3").arg(action, name, detail);

  QStringList items = text.split("\\n", Qt::KeepEmptyParts);
  if (items.last() == "\n")
    items.removeLast();

  LogEntry *root = parent->addEntry(LogEntry::Error, items.takeFirst());
  if (showDialog) root->setErrorDialogHandled();
  for (const QString &item : items)
    root->addEntry(LogEntry::File, item);

  if (showDialog) {
    QTimer::singleShot(0, this, [this, entry = QPointer<LogEntry>(root), action, name, detail, configure] {
      if (!entry || property("closing").toBool()) return;
      const auto plain = [](const QString &value) {
        return value.contains("<a ") ? QTextDocumentFragment::fromHtml(value).toPlainText() : value;
      };
      QStringList details, conflicts;
      const auto collect = [&](const auto &self, LogEntry *item) -> void {
        details << (item->kind() == LogEntry::File ? item->text() : plain(item->text()));
        if (item->kind() == LogEntry::File && item->status() == '!') conflicts << item->text();
        for (auto child : item->entries()) self(self, child);
      };
      collect(collect, entry);
      auto existing = findChild<QMessageBox *>("GitOperationErrorDialog");
      if (existing && existing->isVisible()) {
        existing->setDetailedText(existing->detailedText() + "\n\n" + details.join('\n'));
        return;
      }
      const auto summary = name.isEmpty() ? tr("Unable to %1.").arg(action)
          : tr("Unable to %1 '%2'.").arg(action, plain(name));
      QWidget *dialogParent = this;
      if (auto modal = QApplication::activeModalWidget())
        for (auto ancestor = static_cast<QObject *>(modal); ancestor; ancestor = ancestor->parent())
          if (ancestor == this || ancestor == window()) { dialogParent = modal; break; }
      auto dialog = new QMessageBox(QMessageBox::Warning, tr("Git operation failed"), summary,
                                   QMessageBox::Close, dialogParent);
      dialog->setObjectName("GitOperationErrorDialog");
      dialog->setAttribute(Qt::WA_DeleteOnClose);
      connect(this, &QObject::destroyed, dialog, &QObject::deleteLater);
      dialog->setWindowModality(Qt::WindowModal);
      dialog->setEscapeButton(dialog->button(QMessageBox::Close));
      dialog->setTextFormat(Qt::PlainText);
      QString information = detail;
      if (!conflicts.isEmpty()) {
        information += "\n\n" + tr("Conflicting files:\n%1").arg(conflicts.mid(0, 8).join('\n'));
        if (conflicts.size() > 8) information += '\n' + tr("and %n more file(s)", nullptr, conflicts.size() - 8);
        information += "\n\n" + tr("Commit or stash your changes before trying again.");
      }
      dialog->setInformativeText(information);
      dialog->setDetailedText(details.join('\n'));
      auto copy = dialog->addButton(tr("Copy Error"), QMessageBox::ActionRole);
      copy->setObjectName("CopyOperationError");
      connect(copy, &QPushButton::clicked, this, [dialog] {
        QApplication::clipboard()->setText(dialog->text() + "\n\n" +
            dialog->informativeText() + "\n\n" + dialog->detailedText());
      });
      auto output = dialog->addButton(tr("Show Output"), QMessageBox::ActionRole);
      output->setObjectName("ShowOperationErrorOutput");
      connect(output, &QPushButton::clicked, this, [this, dialog] {
        dialog->accept();
        if (auto main = qobject_cast<MainWindow *>(window())) {
          main->addTab(mRepo);
          main->focusOutput();
        } else setLogVisible(true);
      });
      if (configure) configure(dialog);
      dialog->open();
    });
  }

  return root;
}

void RepoView::startFetchTimer() {
  mFetchTimer.stop();

  // Read defaults from global settings.
  Settings *settings = Settings::instance();
  bool enable = settings->value(Setting::Id::FetchAutomatically).toBool();
  int minutes =
      settings->value(Setting::Id::AutomaticFetchPeriodInMinutes).toInt();

  git::Config config = mRepo.appConfig();
  if (!config.value<bool>("autofetch.enable", enable))
    return;

  bool prune = settings->value(Setting::Id::PruneAfterFetch).toBool();
  fetch(git::Remote(), false, false, nullptr, nullptr,
        config.value<bool>("autoprune.enable", prune), 0, {}, {}, true);

  mFetchTimer.start(config.value<int>("autofetch.minutes", minutes) * 60000);
}

void RepoView::fetchAll() {
  QList<git::Remote> remotes = mRepo.remotes();
  if (remotes.isEmpty())
    return;

  if (remotes.size() == 1) {
    fetch();
    return;
  }

  // Queue up all remotes to fetch them serially.
  QString text = tr("%1 remotes").arg(remotes.size());
  LogEntry *entry = addLogEntry(text, tr("Fetch All"));
  for (const git::Remote &remote : remotes)
    fetch(remote, false, true, entry);
}

namespace {
void addRemoteErrorActions(RepoView *view, QMessageBox *dialog) {
  auto copy = dialog->addButton(RepoView::tr("Copy Error"), QMessageBox::ActionRole);
  copy->setObjectName("CopyOperationError");
  QObject::connect(copy, &QPushButton::clicked, view, [dialog] {
    QApplication::clipboard()->setText(dialog->text() + "\n\n" +
        dialog->informativeText() + "\n\n" + dialog->detailedText());
  });
  auto output = dialog->addButton(RepoView::tr("Show Output"), QMessageBox::ActionRole);
  output->setObjectName("ShowOperationErrorOutput");
  QObject::connect(output, &QPushButton::clicked, view, [view, dialog] {
    dialog->accept();
    if (auto main = qobject_cast<MainWindow *>(view->window())) {
      main->addTab(view->repo());
      main->focusOutput();
    } else view->setLogVisible(true);
  });
}

void showFetchError(RepoView *view, const QString &reason, const QString &details,
                    const QString &remoteName, bool automatic) {
  // Periodic fetches keep diagnostics in Output and update remote availability
  // without interrupting the user. Explicit fetches still report every failure.
  if (automatic) return;
  const QString repository = view->repo().workdir().path();
  const QString operation = RepoView::tr("Fetch");
  const QString summary = RepoView::tr("%1 failed for repository '%2' from remote '%3'.")
      .arg(operation, repository, remoteName);
  for (auto widget : QApplication::topLevelWidgets()) {
    auto existing = qobject_cast<QMessageBox *>(widget);
    if (!existing || !existing->isVisible() || existing->objectName() != "FetchErrorDialog" ||
        existing->property("fetchErrorOwner").value<QObject *>() != view) continue;
    existing->setText(existing->text() + "\n\n" + summary);
    existing->setInformativeText(existing->informativeText() + "\n\n" + reason);
    if (!details.isEmpty()) existing->setDetailedText(existing->detailedText() + "\n\n" + details);
    existing->raise();
    existing->activateWindow();
    return;
  }
  QWidget *parent = view;
  if (auto modal = QApplication::activeModalWidget())
    for (auto ancestor = static_cast<QObject *>(modal); ancestor; ancestor = ancestor->parent())
      if (ancestor == view->window()) { parent = modal; break; }
  auto dialog = new QMessageBox(QMessageBox::Warning, RepoView::tr("Fetch failed"),
      summary, QMessageBox::Close, parent);
  dialog->setObjectName("FetchErrorDialog");
  dialog->setProperty("fetchErrorOwner", QVariant::fromValue<QObject *>(view));
  QObject::connect(view, &QObject::destroyed, dialog, &QObject::deleteLater);
  dialog->setTextFormat(Qt::PlainText);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->setEscapeButton(QMessageBox::Close);
  dialog->setInformativeText(reason);
  dialog->setDetailedText(details);
  addRemoteErrorActions(view, dialog);
  auto configure = dialog->addButton(RepoView::tr("Configure Remotes…"), QMessageBox::ActionRole);
  configure->setObjectName("ConfigureFetchRemotes");
  QObject::connect(configure, &QPushButton::clicked, view,
      [view, dialog] { dialog->accept(); view->configureSettings(ConfigDialog::Remotes); });
  dialog->open();
}
}

void RepoView::promptToFetchMore() {
  (new RemoteHistoryDialog(RemoteHistoryDialog::AdditionalBranches, this))->open();
}

void RepoView::promptToSetDepth() {
  (new RemoteHistoryDialog(RemoteHistoryDialog::SetDepth, this))->open();
}

void RepoView::promptToRecoverStaging() {
  if (mRepo.isBare() || mWatcher || mUndoLastCommitBusy || mSelectiveStashBusy) return;
  auto dialog = new UndoIndexRecoveryDialog(mRepo, this);
  connect(dialog, &UndoIndexRecoveryDialog::stagingRestored, this, [this] { refresh(true); });
  dialog->show();
}

void RepoView::queryRemoteHeads(const git::Remote &remote,
    const std::function<void(git::Result, QList<git::Remote::Head>)> &completed) {
  if (mWatcher || !remote.isValid()) {
    git_error_set_str(GIT_ERROR_NET, "A remote operation is already running, or the remote is unavailable.");
    completed(git::Result(GIT_ELOCKED), {});
    return;
  }
  QPointer<LogEntry> entry = addLogEntry(remote.name(), tr("Read remote branches"));
  entry->setBusy(true);
  mWatcher = new QFutureWatcher<git::Result>(this);
  auto callbacks = new RemoteCallbacks(RemoteCallbacks::Receive, entry, remote.url(), remote.name(), mWatcher, mRepo);
  mCallbacks = callbacks;
  auto heads = QSharedPointer<QList<git::Remote::Head>>::create();
  connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
      [this, entry, callbacks, heads, completed] {
    auto result = mWatcher->result();
    if (callbacks->isCanceled()) {
      git_error_set_str(GIT_ERROR_NET, "Reading remote branches was canceled.");
      result = git::Result(GIT_EUSER);
    }
    if (entry) {
      entry->setBusy(false);
      if (!result) entry->addEntry(LogEntry::Error, result.errorString());
    }
    if (result) callbacks->storeDeferredCredentials();
    mWatcher->deleteLater(); mWatcher = nullptr; mCallbacks = nullptr;
    emit remoteOperationFinished("list", bool(result));
    completed(result, *heads);
  });
  mWatcher->setFuture(QtConcurrent::run([remote, callbacks, heads] { return git::Remote(remote).heads(callbacks, *heads); }));
}

void RepoView::synchronize(bool pushFirst) {
  auto entry = addLogEntry(pushFirst ? tr("Push, then Pull") : tr("Pull, then Push"), tr("Synchronize"));
  const git::Branch head = mRepo.head();
  const auto upstream = head.isValid() && head.isLocalBranch() ? head.upstream() : git::Branch();
  const auto remote = upstream.isValid() ? upstream.remote() : git::Remote();
  const auto destination = head.isValid() && head.isLocalBranch()
      ? mRepo.gitConfig().value<QString>("branch." + head.name() + ".merge") : QString();
  if (mWatcher || mRepo.state() != GIT_REPOSITORY_STATE_NONE || !head.isValid() || !head.isLocalBranch() ||
      !upstream.isValid() || !remote.isValid() || !destination.startsWith("refs/heads/")) {
    operationError(entry, tr("synchronize"), tr("Synchronize needs an idle local branch with a configured remote upstream. Configure the branch upstream before trying again."));
    return;
  }
  QPointer<RepoView> self(this);
  const QString remoteName = remote.name();
  const QString remoteUrl = remote.url();
  const auto sameTarget = [self, head, remoteName, remoteUrl, destination, entry] {
    if (!self) return false;
    const git::Branch current = self->repo().head();
    const auto config = self->repo().gitConfig();
    const auto currentUpstream = current.isValid() && current.isLocalBranch() ? current.upstream() : git::Branch();
    const auto currentRemote = currentUpstream.isValid() ? currentUpstream.remote() : git::Remote();
    if (!current.isValid() || !current.isLocalBranch() || current.qualifiedName() != head.qualifiedName() ||
        !currentRemote.isValid() || currentRemote.name() != remoteName || currentRemote.url() != remoteUrl ||
        config.value<QString>("branch." + head.name() + ".merge") != destination) {
      self->operationError(entry, tr("synchronize"), tr("The branch or its upstream changed. Synchronization stopped."));
      return false;
    }
    return true;
  };
  if (pushFirst) {
    push(remote, head, destination, false, false, false,
        [self, head, remote, sameTarget, entry](bool success) {
      if (!success || !sameTarget()) return;
      if (self->repo().head().target().id() != head.target().id()) {
        self->operationError(entry, tr("synchronize"), tr("HEAD changed during push. Synchronization stopped."));
        return;
      }
      self->pull(NoAutoPush, remote);
    });
  } else {
    pull(NoAutoPush, remote, false, false, [self, remote, destination, sameTarget] {
      if (!sameTarget()) return;
      self->push(remote, self->repo().head(), destination);
    });
  }
}

QFuture<git::Result> RepoView::fetch(const git::Remote &rmt, bool tags,
                                     bool interactive, LogEntry *parent,
                                     QStringList *submodules) {
  bool prune =
      Settings::instance()->value(Setting::Id::PruneAfterFetch).toBool();
  return fetch(rmt, tags, interactive, parent, submodules,
               mRepo.appConfig().value<bool>("autoprune.enable", prune));
}

QFuture<git::Result> RepoView::fetch(const git::Remote &rmt, bool tags,
                                     bool interactive, LogEntry *parent,
                                     QStringList *submodules, bool prune, int depth,
                                     const QStringList &refspecs, const QStringList &remember,
                                     bool automatic) {
  if (mWatcher) {
    // Queue fetch.
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, rmt, tags, interactive, parent, submodules, prune, depth, refspecs, remember, automatic] {
              fetch(rmt, tags, interactive, parent, submodules, prune, depth, refspecs, remember, automatic);
            });

    return QFuture<git::Result>();
  }

  // Fetch if there's a valid remote, even if HEAD is detached.
  QString title = tr("Fetch");
  git::Remote remote = rmt.isValid() ? rmt : mRepo.defaultRemote();
  QString text = remote.isValid() ? remote.name() : tr("<i>no remote</i>");
  QPointer<LogEntry> entry = interactive ? addLogEntry(text, title, parent)
                                : new LogEntry(LogEntry::Entry, text,
                                               title); // Create unparented.
  // Fetch owns its error presentation, including silent automatic failures.
  entry->setErrorDialogHandled();

  if (!remote.isValid()) {
    QString err =
        tr("Unable to fetch. No upstream is configured for the current "
           "branch, and there isn't a remote called 'origin'.");
    entry->addEntry(LogEntry::Error, err);
    showFetchError(this, err, {}, tr("no remote"), automatic);
    emit remoteOperationFinished("fetch", false);
    if (!interactive) mLogRoot->addEntries({entry.data()});
    return QFuture<git::Result>();
  }

  const auto expectedUrl = remote.url();
  const auto expectedConfigUrl = remember.isEmpty() ? QString()
      : mRepo.gitConfig().value<QString>(QString("remote.%1.url").arg(remote.name()));
  const auto expectedFetch = remote.fetchRefspecs();
  if ((depth || !refspecs.isEmpty()) && rmt.isValid()) {
    const auto current = mRepo.lookupRemote(remote.name());
    if (!current.isValid() || current.url() != expectedUrl || current.fetchRefspecs() != expectedFetch) {
      const auto reason = tr("The selected remote or its fetch configuration changed. Reopen the history dialog before fetching.");
      entry->addEntry(LogEntry::Error, reason);
      showFetchError(this, reason, {}, remote.name(), automatic);
      emit remoteOperationFinished("fetch", false);
      if (!interactive) mLogRoot->addEntries({entry.data()});
      return {};
    }
  }

  mWatcher = new QFutureWatcher<git::Result>(this);
  connect(
      mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
      [this, remote, entry, interactive, automatic, ordinaryFetch = !depth && refspecs.isEmpty() && remember.isEmpty(), parent = QPointer<LogEntry>(parent), expectedUrl, expectedConfigUrl, expectedFetch, remember] {
        if (entry) entry->setBusy(false);

        git::Result result = mWatcher->result();
        bool success = bool(result) && !mCallbacks->isCanceled();
        QString reason;
        if (mCallbacks->isCanceled()) {
          if (entry) entry->addEntry(LogEntry::Entry, tr("Fetch canceled."));
        } else if (!result) {
          reason = result.errorString();
          if (entry) error(entry, tr("fetch from"), remote.name(), reason, false);
          // Add ssl hint.
          if (entry && result.error() == -GIT_ERROR_SSL) {
            git::Config config =
                mRepo.isValid() ? mRepo.gitConfig() : git::Config::global();
            if (config.value<bool>("http.sslVerify", true)) {
              QString ssl =
                  tr("You may disable ssl verification <a "
                     "href='action:sslverifyrepo'>for this repository</a> "
                     "or overall disable ssl verification <a "
                     "href='action:sslverifygit'>for all repositories</a>.");
              entry->addEntry(LogEntry::Hint, ssl);
            }
          }
        } else {
          mCallbacks->storeDeferredCredentials();
          if (!remember.isEmpty()) {
            auto current = mRepo.lookupRemote(remote.name());
            if (!current.isValid() || current.url() != expectedUrl)
              reason = tr("Fetch completed, but the remote changed. Additional branches were not added to future Fetch operations.");
            else {
              const auto saved = current.rememberFetchRefspecs(expectedConfigUrl, expectedFetch, remember);
              if (!saved) reason = saved.errorString();
            }
            if (!reason.isEmpty()) { success = false; if (entry) entry->addEntry(LogEntry::Error, reason); }
          }
          if (entry && entry->entries().isEmpty()) {
            entry->addEntry(tr("Everything up-to-date."));
          } else if (entry && !interactive) {
            LogEntry *root = parent ? parent.data() : mLogRoot;
            root->addEntries({entry.data()});
          }
        }

        const auto currentRemote = mRepo.lookupRemote(remote.name());
        emit fetchAvailabilityChanged(mRepo.dir(false).path(), remote.name(),
            expectedUrl, currentRemote.isValid() ? currentRemote.url() : QString(),
            bool(result) && !mCallbacks->isCanceled(),
            (reason + '\n' + mCallbacks->diagnosticDetails()).trimmed());

        if (!success && !mCallbacks->isCanceled()) {
          if (entry && !entry->parent()) mLogRoot->addEntries({entry.data()});
          showFetchError(this, reason, mCallbacks->diagnosticDetails(), remote.name(), automatic);
        }
        if (entry && !entry->parent()) delete entry.data();

        mWatcher->deleteLater();
        mWatcher = nullptr;
        mCallbacks = nullptr;
        if (success) {
          refresh(true);
          if (interactive && ordinaryFetch && remote.name() == "origin") {
            QStringList advertised;
            const bool known = remote.lastAdvertisedHeads(advertised);
            mRefs->offerMissingUpstreamCleanup(remote.name(), advertised, known);
          }
        }
        emit remoteOperationFinished("fetch", success);
      });

  QString url = remote.url();
  mCallbacks = new RemoteCallbacks(RemoteCallbacks::Receive, entry, url,
                                   remote.name(), mWatcher, mRepo);
  connect(mCallbacks, &RemoteCallbacks::referenceUpdated, this,
          &RepoView::notifyReferenceUpdated);

  entry->setBusy(true);
  mWatcher->setFuture(
      QtConcurrent::run([this, remote, tags, submodules, prune, depth, refspecs] {
        // Ordinary origin fetches must clear deleted tracking refs even when
        // the user's optional prune setting is disabled.
        const bool pruneOrigin = remote.name() == "origin" && !depth && refspecs.isEmpty();
        git::Result result = git::Remote(remote).fetch(mCallbacks, tags, prune || pruneOrigin, depth, refspecs);

        if (result && submodules) {
          // Scan for unmodified submodules on the fetch thread.
          for (const git::Submodule &submodule : mRepo.submodules()) {
            if (GIT_SUBMODULE_STATUS_IS_UNMODIFIED(
                    mRepo.submoduleStatus(submodule.name())))
              submodules->append(submodule.name());
          }
        }

        return result;
      }));

  return mWatcher->future();
}

void RepoView::pull(MergeFlags flags, const git::Remote &rmt, bool tags,
                    bool prune, const std::function<void()> &completed) {
  if (mWatcher) {
    // Queue pull.
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, flags, rmt, tags, prune, completed] { pull(flags, rmt, tags, prune, completed); });

    return;
  }

  // Use default remote for fetch.
  git::Branch head = mRepo.head();
  git::Remote remote = rmt.isValid() ? rmt : mRepo.defaultRemote();

  QString headName = head.isValid() ? head.name() : tr("<i>no branch</i>");
  QString name = remote.isValid() ? remote.name() : tr("<i>no remote</i>");
  QString text = tr("%1 from %2").arg(headName, name);
  LogEntry *entry = addLogEntry(text, tr("Pull"));
  const auto upstream = head.isValid() && head.isLocalBranch() ? head.upstream() : git::Branch();
  const auto upstreamRemote = upstream.isValid() ? upstream.remote() : git::Remote();
  if (!head.isValid() || !head.isLocalBranch() || !remote.isValid() || !upstream.isValid() ||
      !upstreamRemote.isValid() || upstreamRemote.name() != remote.name()) {
    QString reason;
    if (!head.isValid() || !head.isLocalBranch())
      reason = tr("Check out a local branch before pulling.");
    else if (!remote.isValid())
      reason = tr("Branch '%1' has no available remote. Add or select its remote before pulling.").arg(head.name());
    else if (!upstream.isValid())
      reason = tr("Branch '%1' has no upstream on remote '%2'. A remote branch with the same name does not automatically configure tracking. Set the branch upstream before pulling.").arg(head.name(), remote.name());
    else
      reason = tr("Branch '%1' tracks '%2', which is on a different remote from '%3'. Select its configured remote or explicitly change the branch upstream.").arg(head.name(), upstream.name(), remote.name());
    const auto candidate = head.isValid() && head.isLocalBranch() && remote.isValid()
        ? git::Branch::trackingCandidate(mRepo, head.qualifiedName(), remote.name())
        : git::Branch::TrackingCandidate();
    operationError(entry, tr("pull"), reason, headName, true,
        [this, candidate, flags, remote, tags, prune, completed](QMessageBox *dialog) {
      if (candidate.isValid()) {
        auto track = dialog->addButton(tr("Track and Pull"), QMessageBox::ActionRole);
        track->setObjectName("TrackAndPull");
        track->setToolTip(tr("Set this local branch to track '%1', then pull.").arg(candidate.remoteRef));
        connect(track, &QPushButton::clicked, this, [this, candidate, flags, remote, tags, prune, completed] {
          auto log = addLogEntry(candidate.localRef, tr("Set upstream"));
          if (mWatcher || mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
            operationError(log, tr("set upstream"), tr("A repository operation is active. Wait for it to finish, then try Pull again."));
            return;
          }
          const auto head = mRepo.head();
          if (!head.isValid() || !head.isLocalBranch() || head.qualifiedName() != candidate.localRef ||
              head.target().id().toString() != candidate.localOid) {
            operationError(log, tr("set upstream"), tr("HEAD changed. Retry Pull to review the current branch before configuring its upstream."));
            return;
          }
          const auto reason = git::Branch::trackExisting(mRepo, candidate);
          if (!reason.isEmpty()) {
            operationError(log, tr("set upstream"), reason);
            return;
          }
          refresh(true);
          pull(flags, remote, tags, prune, completed);
        });
      }
      auto settings = dialog->addButton(tr("Configure Remotes…"), QMessageBox::ActionRole);
      settings->setObjectName("ConfigurePullRemotes");
      connect(settings, &QPushButton::clicked, this, [this] { configureSettings(ConfigDialog::Remotes); });
    });
    return;
  }

  // Read submodule setting.
  QStringList *submodules = nullptr;
  Settings *settings = Settings::instance();
  bool enable =
      settings->value(Setting::Id::UpdateSubmodulesAfterPullAndClone).toBool();
  if (mRepo.appConfig().value<bool>("autoupdate.enable", enable))
    submodules = new QStringList;

  QFutureWatcher<git::Result> *watcher = new QFutureWatcher<git::Result>(this);
  connect(watcher, &QFutureWatcher<git::Result>::finished, watcher,
          [this, flags, entry, watcher, submodules, completed, head, upstream] {
            // Copy submodule names.
            QStringList names;
            if (submodules) {
              names = *submodules;
              delete submodules;
            }

            watcher->deleteLater();
            if (!watcher->result())
              return;
            const auto current = mRepo.head();
            const auto currentUpstream = current.isValid() && current.isLocalBranch() ? git::Branch(current).upstream() : git::Branch();
            if (!current.isValid() || !current.isLocalBranch() || current.qualifiedName() != head.qualifiedName() ||
                current.target().id() != head.target().id() ||
                !currentUpstream.isValid() || currentUpstream.qualifiedName() != upstream.qualifiedName()) {
              operationError(entry, tr("pull"), tr("HEAD changed during fetch. Pull stopped before modifying another branch."));
              return;
            }

            // Create callback to update submodules.
            std::function<void()> callback = [this, entry, names, completed] {
              if (!names.isEmpty()) {
                QList<git::Submodule> modules;
                for (const QString &name : names)
                  modules.append(mRepo.lookupSubmodule(name));
                updateSubmodules(modules, true, false, false, entry, true, [completed](bool success) {
                  if (success && completed) completed();
                });
                return;
              }
              if (completed) completed();
            };

            // Merge the upstream of the HEAD branch.
            MergeFlags mf = flags;
            if ((flags & ~MergeFlags(NoAutoPush)) == Default) {
              // Read pull.rebase from config.
              git::Config config = mRepo.gitConfig();
              bool rebase = config.value<bool>("pull.rebase");

              // Read branch.<name>.rebase from config.
              if (git::Branch head = mRepo.head()) {
                QString key = QString("branch.%1.rebase").arg(head.name());
                rebase = config.value<bool>(key, rebase);
              }

              mf = MergeFlags(rebase ? Rebase : Merge) | (flags & NoAutoPush);
            }

            const auto fetched = mRepo.lookupRef(upstream.qualifiedName());
            if (!fetched.isValid()) {
              operationError(entry, tr("pull"), tr("The selected upstream was not fetched. Pull stopped."));
              return;
            }
            // Classify on value snapshots; patch inspection must not block the GUI.
            const auto root = mRepo.workdir().path();
            const QPointer<LogEntry> log = entry;
            const auto expectedBranch = current.qualifiedName();
            const auto expectedHead = current.target().id().toString();
            const auto expectedUpstream = upstream.qualifiedName();
            const auto expectedTarget = fetched.target().id().toString();
            const std::function<void()> submoduleOnly = [this, names, log] {
              if (names.isEmpty()) return;
              QList<git::Submodule> modules;
              for (const auto &name : names) modules.append(mRepo.lookupSubmodule(name));
              updateSubmodules(modules, true, false, false, log, true);
            };
            auto inspection = new QFutureWatcher<git::PullRebasePlan>(this);
            connect(inspection, &QFutureWatcher<git::PullRebasePlan>::finished, this,
                [this, inspection, mf, fetched, callback, log, expectedBranch, expectedHead, expectedUpstream, expectedTarget, submoduleOnly] {
              const auto plan = inspection->result(); inspection->deleteLater();
              if (!plan.error.isEmpty()) {
                operationError(log, tr("pull"), plan.error); return;
              }
              const auto head = mRepo.head();
              const auto up = head.isValid() && head.isLocalBranch() ? git::Branch(head).upstream() : git::Branch();
              if (plan.rebase.branch != expectedBranch || plan.rebase.head != expectedHead ||
                  plan.rebase.upstreamRef != expectedUpstream || plan.rebase.onto != expectedTarget ||
                  !head.isValid() || head.qualifiedName() != plan.rebase.branch ||
                  head.target().id().toString() != plan.rebase.head || !up.isValid() ||
                  up.qualifiedName() != plan.rebase.upstreamRef || up.target().id().toString() != plan.rebase.onto) {
                operationError(log, tr("pull"), tr("HEAD or upstream changed during Pull inspection. Fetch and review again.")); return;
              }
              const auto ordinary = [this, plan, mf, fetched, log, callback] {
                const auto error = git::PullRebase::validate(plan);
                if (!error.isEmpty()) { operationError(log, tr("pull"), error); return; }
                if (mWatcher || mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
                  operationError(log, tr("pull"), tr("A repository operation is active. Retry Pull when it finishes.")); return;
                }
                merge(mf, fetched, git::AnnotatedCommit(), log, callback);
              };
              if (!plan.diverged || (plan.equivalent.isEmpty() && plan.fallback.isEmpty())) {
                ordinary(); return;
              }
              const auto description = plan.offered()
                  ? tr("%1 local commits have patch-equivalent replacements upstream. Synchronize without a merge commit?\n\n"
                     "%2 unique local commits will be replayed with native rebase. Original history will remain at:\n%3\n\n"
                     "Conflicts use native Continue/Abort. This action never pushes and stops any remaining Synchronize Push steps.")
                      .arg(plan.equivalent.size()).arg(plan.unique.size()).arg(plan.recoveryRef)
                  : plan.fallback + "\n\n" + tr("You can cancel and inspect the histories, or explicitly use the configured Pull integration strategy.");
              auto dialog = new QMessageBox(QMessageBox::Question, tr("Divergent upstream history"), description,
                  QMessageBox::Cancel, this);
              dialog->setObjectName("PullRewrittenHistory"); dialog->setTextFormat(Qt::PlainText);
              dialog->setAttribute(Qt::WA_DeleteOnClose);
              auto integrate = dialog->addButton(mf.testFlag(Rebase) ? tr("Use configured Rebase") : tr("Use configured Merge"), QMessageBox::ActionRole);
              integrate->setObjectName("PullUseConfiguredIntegration");
              connect(integrate, &QPushButton::clicked, this, ordinary);
              if (plan.offered()) {
              auto synchronize = dialog->addButton(tr("Synchronize without Merge"), QMessageBox::AcceptRole);
              synchronize->setObjectName("PullSynchronizeWithoutMerge");
              connect(synchronize, &QPushButton::clicked, this, [this, plan, log, submoduleOnly] {
                if (mWatcher || mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
                  operationError(log, tr("pull"), tr("A repository operation is active. Retry Pull when it finishes.")); return;
                }
                auto worker = new QFutureWatcher<git::InteractiveRebaseResult>(this);
                worker->setObjectName("PullNativeRebaseWorker");
                connect(worker, &QFutureWatcher<git::InteractiveRebaseResult>::finished, this, [this, worker, log, submoduleOnly, plan] {
                  const auto result = worker->result(); worker->deleteLater(); refresh(true);
                  if (log && !result.output.isEmpty()) log->addEntry(result.output);
                  if (!result.error.isEmpty()) operationError(log, tr("pull"), result.error);
                  if (result.state.active) {
                    auto recovery = openInteractiveRebase();
                    if (recovery) {
                      const auto original = plan.rebase.head;
                      connect(recovery, &InteractiveRebaseDialog::repositoryChanged, this, [this, original, submoduleOnly] {
                        if (git::InteractiveRebase::isActive(mRepo.workdir().path())) return;
                        const auto head = mRepo.head();
                        if (head.isValid() && head.target().id().toString() != original) submoduleOnly();
                      });
                    }
                  }
                  else if (result.ok()) submoduleOnly();
                });
                worker->setFuture(QtConcurrent::run([plan] { return git::PullRebase::start(plan); }));
              });
              }
              dialog->open();
            });
            inspection->setFuture(QtConcurrent::run([root] { return git::PullRebase::inspect(root); }));
          });

  watcher->setFuture(fetch(remote, tags, true, entry, submodules, prune));
  if (watcher->isCanceled()) {
    delete watcher;
    delete submodules;
  }
}

void RepoView::recognizeSubtreeIntegration(git::SubtreeWorkflow::Action action,
    const git::Commit &source, MergeFlags flags, const std::function<void()> &ordinary,
    const std::function<void()> &completed) {
  if (mRecognizingSubtree || (mWatcher && mWatcher->isRunning()) || mSubtreeAbortWatcher || mUndoLastCommitBusy || mSelectiveStashBusy) {
    auto error = new QMessageBox(QMessageBox::Warning, tr("Operation running"),
        tr("Wait for the current repository operation before integrating this commit."), QMessageBox::Ok, this);
    error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
  }
  mRecognizingSubtree = true;
  const auto root = mRepo.workdir().path(), id = source.id().toString();
  auto worker = new QFutureWatcher<git::SubtreeDiscovery::SourceResult>(this);
  connect(worker, &QFutureWatcher<git::SubtreeDiscovery::SourceResult>::finished, this,
      [this, worker, action, flags, id, ordinary, completed] {
    const auto result = worker->result(); worker->deleteLater(); mRecognizingSubtree = false;
    QString reason = result.error;
    if (!result.records.isEmpty() && (flags.testFlag(FastForward) || flags.testFlag(Rebase)))
      reason = flags.testFlag(Rebase) ? tr("Rebase onto a subtree root is not supported. Use a subtree-aware Merge or Cherry-pick.")
                                     : tr("A subtree integration cannot fast-forward the whole project to a subtree root. Choose Merge instead.");
    if (!reason.isEmpty()) {
      auto error = new QMessageBox(QMessageBox::Warning, tr("Subtree integration unavailable"), reason, QMessageBox::Ok, this);
      error->setObjectName("SubtreeRecognitionError"); error->setTextFormat(Qt::PlainText);
      error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
    }
    if (result.records.isEmpty()) { ordinary(); return; }
    git::SubtreeWorkflow::Record selected;
    const auto current = mRefs->currentSubtree();
    for (const auto &record : result.records) if (record.prefix == current.prefix) selected = record;
    if (result.records.size() == 1) selected = result.records.first();
    auto dialog = new SubtreeDialog(mRepo, action, selected, this, id,
        flags.testFlag(NoCommit), flags.testFlag(Squash), result.records);
    dialog->setProperty("subtreeAction", int(action)); dialog->setProperty("subtreePrefix", selected.prefix);
    mTrackedWindows.append(dialog);
    connect(dialog, &QObject::destroyed, this, [this, dialog] { mTrackedWindows.removeAll(dialog); });
    connect(dialog, &SubtreeDialog::repositoryChanged, this, [this] { refresh(true); });
    connect(dialog, &SubtreeDialog::integrationFinished, this, [completed](bool success, bool pending) {
      if (success && !pending && completed) completed();
    });
    dialog->show();
  });
  worker->setFuture(QtConcurrent::run([root, id] { return git::SubtreeDiscovery::source(root, id); }));
}

void RepoView::merge(MergeFlags flags, const git::Reference &ref,
                     const git::AnnotatedCommit &commit, LogEntry *parent,
                     const std::function<void()> &callback) {
  DebugRefresh("");
  git::Reference head = mRepo.head();

  git::AnnotatedCommit upstream;
  QString upstreamName = tr("<i>no upstream</i>");
  if (commit.isValid()) {
    upstream = commit;
    upstreamName = commit.commit().link();
  } else if (ref.isValid()) {
    upstream = ref.annotatedCommit();
    upstreamName = ref.name();
  } else if (head.isValid() && head.isBranch()) {
    git::Branch headBranch = head;
    upstream = headBranch.annotatedCommitFromFetchHead();
    git::Branch up = headBranch.upstream();
    if (up.isValid())
      upstreamName = up.name();
  }

  if (!mSkipSubtreeRecognition && upstream.isValid()) {
    const QPointer<LogEntry> originalParent(parent);
    recognizeSubtreeIntegration(git::SubtreeWorkflow::Merge, upstream.commit(), flags,
        [this, flags, ref, commit, originalParent, callback] {
      QScopedValueRollback guard(mSkipSubtreeRecognition, true);
      merge(flags, ref, commit, originalParent.data(), callback);
    }, callback);
    return;
  }

  int analysis =
      upstream.isValid() ? upstream.analysis() : GIT_MERGE_ANALYSIS_NONE;
  bool ff = (analysis & GIT_MERGE_ANALYSIS_FASTFORWARD);
  bool noff = (flags & NoFastForward);
  bool ffonly = (flags & FastForward);
  bool squashflag = (flags & Squash);

  // Write log entry.
  QString title = tr("Merge");
  QString textFmt = tr("%1 into %2");
  if ((ffonly || (!noff && ff)) && !squashflag) {
    title = tr("Fast-forward");
    textFmt = tr("%2 to %1");
  } else if (flags & Rebase) {
    title = tr("Rebase");
    textFmt = tr("%2 on %1");
  }

  QString headName = head.isValid() ? head.name() : tr("<i>no branch</i>");
  QString text = textFmt.arg(upstreamName, headName);
  LogEntry *entry = addLogEntry(text, title, parent);

  // Empty repository.
  if (!head.isValid()) {
    operationError(entry, title.toLower(), tr("The repository is empty."));
    return;
  }

  // Validate inputs.
  if (!upstream.isValid()) {
    operationError(entry, title.toLower(), tr("The current branch '%1' has no upstream branch.").arg(headName));
    return;
  }

  // Choose strategy.
  if (analysis & GIT_MERGE_ANALYSIS_UP_TO_DATE) {
    entry->addEntry(tr("Already up-to-date."));
    if (callback) callback();
    return;
  }

  if (!ff && ffonly && !squashflag) {
    operationError(entry, title.toLower(), tr("Unable to fast-forward."));
    return;
  }

  if (ff && !noff && !squashflag) {
    fastForward(ref, upstream, entry, callback);
    return;
  }

  // FIXME: Handle unborn?
  if (!(analysis & GIT_MERGE_ANALYSIS_NORMAL))
    return;

  if (flags & Rebase) {
    rebase(upstream, entry, callback);
    return;
  }

  if (squashflag) {
    squash(upstream, entry);
    return;
  }

  merge(flags, upstream, entry, callback);
}

void RepoView::fastForward(const git::Reference &ref,
                           const git::AnnotatedCommit &upstream,
                           LogEntry *parent,
                           const std::function<void()> &callback) {
  git::Reference head = mRepo.head();
  Q_ASSERT(head.isValid());

  git::Commit commit = upstream.commit();
  CheckoutCallbacks callbacks(parent, GIT_CHECKOUT_NOTIFY_UPDATED);
  if (!mRepo.checkout(commit, &callbacks)) {
    LogEntry *err = error(parent, tr("fast-forward"), head.name());
    for (const QString &path : callbacks.conflicts())
      err->addEntry(LogEntry::File, path)->setStatus('!');

    QUrlQuery query;
    if (ref.isValid())
      query.addQueryItem("ref", ref.qualifiedName());

    QUrl url("action:fast-forward");
    url.setQuery(query);

    // Add stash hint.
    QString stash =
        tr("You may be able to reconcile your changes with the conflicting "
           "files by <a href='action:stash'>stashing</a> before you "
           "<a href='%1'>fast-forward</a>. Then "
           "<a href='action:unstash'>unstash</a> to restore your changes.");
    err->addEntry(LogEntry::Hint, stash.arg(url.toString()));

    query.addQueryItem("no-ff", "true");
    url.setPath("merge");
    url.setQuery(query);

    // Add merge hint.
    QString merge =
        tr("If you want to create a new merge commit instead of fast-"
           "forwarding, you can <a href='%1'>merge without fast-forwarding "
           "</a> instead.");
    err->addEntry(LogEntry::Hint, merge.arg(url.toString()));

    return;
  }

  // Point head branch at the new commit.
  if (head.setTarget(commit, "pull: fast-forward").isValid() && callback)
    callback();
}

void RepoView::merge(MergeFlags flags, const git::AnnotatedCommit &upstream,
                     LogEntry *parent, const std::function<void()> &callback) {
  git::Reference head = mRepo.head();
  Q_ASSERT(head.isValid());

  // Try to merge.
  if (!mRepo.merge(upstream)) {
    const QString detail = git::Repository::lastError();
    const int kind = git::Repository::lastErrorKind();
    if (kind == GIT_ERROR_MERGE && detail.contains("overwritten by merge")) {
      auto err = operationError(parent, tr("merge"), detail, head.name(), true,
          [this, branch = head.qualifiedName(), oid = head.target().id().toString()](QMessageBox *dialog) {
        dialog->setInformativeText(dialog->informativeText() + "\n\n" +
            tr("Stash Changes saves all tracked working-tree and staged changes. "
               "Then retry Merge and apply the stash when you want to restore your changes."));
        auto button = dialog->addButton(tr("Stash Changes"), QMessageBox::ActionRole);
        button->setObjectName("StashBeforeMerge");
        connect(button, &QPushButton::clicked, this, [this, dialog, branch, oid] {
          dialog->accept();
          const auto current = mRepo.head();
          if (mWatcher || mSelectiveStashBusy || mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
            auto entry = addLogEntry(tr("Working directory"), tr("Stash"));
            operationError(entry, tr("stash"), tr("A repository operation is active. Wait for it to finish, then try again."));
            return;
          }
          if (!current.isValid() || current.qualifiedName() != branch || current.target().id().toString() != oid) {
            auto entry = addLogEntry(tr("Working directory"), tr("Stash"));
            operationError(entry, tr("stash"), tr("HEAD changed. Retry Merge before stashing your changes."));
            return;
          }
          stash();
        });
      });
      err->addEntry(LogEntry::Hint,
          tr("<a href='action:stash'>Stash your changes</a>, then retry "
             "<a href='action:merge'>Merge</a>. Apply the stash afterwards to restore your changes."));
    } else {
      operationError(parent, tr("merge"), detail, head.name());
    }

    return;
  }

  // Check for conflicts.
  if (checkForConflicts(parent, tr("merge")))
    return;

  if (flags & NoCommit) {
    refresh(false);
    return;
  }

  // Read default message.
  QString msg = mRepo.message();
  if (Settings::instance()->prompt(Prompt::Kind::Merge)) {
    // Prompt to edit message.
    bool suspended = suspendLogTimer();
    CommitDialog *dialog = new CommitDialog(msg, Prompt::Kind::Merge, this);
    connect(dialog, &QDialog::rejected, this, [this, parent, suspended] {
      resumeLogTimer(suspended);
      mergeAbort(parent);
    });
    connect(dialog, &QDialog::accepted, this,
            [this, dialog, upstream, parent, suspended, callback, flags] {
              resumeLogTimer(suspended);
              QScopedValueRollback<bool> suppress(mSuppressAutomaticPush, flags.testFlag(NoAutoPush));
              if (commit(dialog->message(), upstream, parent) && callback)
                callback();
            });

    dialog->open();
    return;
  }

  // Automatically commit with the default message.
  QScopedValueRollback<bool> suppress(mSuppressAutomaticPush, flags.testFlag(NoAutoPush));
  if (commit(msg, upstream, parent) && callback)
    callback();
}

void RepoView::mergeAbort(LogEntry *parent) {
  if (hasSubtreeIntegrationPending()) {
    if (mSubtreeAbortWatcher) return;
    const auto snapshot = git::SubtreeWorkflow::pending(mRepo.workdir().path());
    if (!snapshot.error.isEmpty()) {
      auto error = new QMessageBox(QMessageBox::Warning, tr("Cannot abort subtree integration"), snapshot.error, QMessageBox::Ok, this);
      error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
    }
    auto worker = new QFutureWatcher<git::SubtreeWorkflow::Result>(this); mSubtreeAbortWatcher = worker;
    connect(worker, &QFutureWatcher<git::SubtreeWorkflow::Result>::finished, this, [this, worker] {
      const auto result = worker->result(); worker->deleteLater(); mSubtreeAbortWatcher = nullptr; refresh(true);
      if (!result.ok()) {
        auto error = new QMessageBox(QMessageBox::Warning, tr("Subtree Abort failed"), result.error, QMessageBox::Ok, this);
        error->setObjectName("SubtreeAbortError"); error->setAttribute(Qt::WA_DeleteOnClose); error->setDetailedText(result.output); error->open();
      }
    });
    worker->setFuture(QtConcurrent::run([snapshot] { return git::SubtreeWorkflow::abort(snapshot); })); return;
  }
  if (nativeInteractiveRebaseActive()) {
    abortRebase();
    return;
  }
  // Make sure that the we're still merging.
  if (mRepo.state() == GIT_REPOSITORY_STATE_NONE)
    return;

  git::Reference head = mRepo.head();
  if (!head.isValid())
    return;

  git::Commit commit = head.target();
  if (!commit.isValid())
    return;

  bool ignoreWhitespace = Settings::instance()->isWhitespaceIgnored();

  QSet<QString> paths;
  git::Diff index =
      mRepo.diffTreeToIndex(commit.tree(), git::Index(), ignoreWhitespace);
  for (int i = 0; i < index.count(); ++i)
    paths.insert(index.name(i));

  QStringList conflicts;
  git::Diff workdir =
      mRepo.diffIndexToWorkdir(git::Index(), nullptr, ignoreWhitespace);
  for (int i = 0; i < workdir.count(); ++i) {
    QString name = workdir.name(i);
    if (workdir.status(i) != GIT_DELTA_CONFLICTED && paths.contains(name))
      conflicts.append(name);
  }

  if (!conflicts.isEmpty()) {
    LogEntry *parent = addLogEntry(tr("merge"), tr("Abort"));
    QString err = tr("Some merged files have unstaged changes");
    LogEntry *entry = error(parent, tr("abort merge"), QString(), err);
    for (const QString &conflict : conflicts)
      entry->addEntry(LogEntry::File, conflict)->setStatus('M');
    return;
  }

  int state = mRepo.state();
  if (!commit.reset(GIT_RESET_HARD, paths.values()))
    return;

  QString text = tr("merge");
  switch (state) {
    case GIT_REPOSITORY_STATE_REVERT:
    case GIT_REPOSITORY_STATE_REVERT_SEQUENCE:
      text = tr("revert");
      break;

    case GIT_REPOSITORY_STATE_CHERRYPICK:
    case GIT_REPOSITORY_STATE_CHERRYPICK_SEQUENCE:
      text = tr("cherry-pick");
      break;

    case GIT_REPOSITORY_STATE_REBASE:
    case GIT_REPOSITORY_STATE_REBASE_INTERACTIVE:
    case GIT_REPOSITORY_STATE_REBASE_MERGE:
      text = tr("rebase");
      break;
  }

  addLogEntry(text, tr("Abort"), parent);
  mDetails->setCommitMessage(QString());
  refresh(false);
}

void RepoView::abortRebase() {
  if (nativeInteractiveRebaseActive()) {
    openInteractiveRebase()->resumeWhenReady(git::InteractiveRebase::Abort);
    return;
  }
  mRebaseCompleted = {};
  mRepo.rebaseAbort();
  mRebase = nullptr;
  refresh(false);
}

void RepoView::continueRebase() {
  if (nativeInteractiveRebaseActive()) {
    openInteractiveRebase()->resumeWhenReady(git::InteractiveRebase::Continue);
    return;
  }
  if (!mRebase) {
    // Rebase operation was started externally so before going on with rebasing,
    // create a log entry
    mRebase = addLogEntry(tr(""), tr("Continue ongoing rebase"));
  }
  mRepo.rebaseContinue(mDetails->commitMessage());
}

bool RepoView::nativeInteractiveRebaseActive() const {
  return git::InteractiveRebase::isActive(mRepo.workdir().path());
}

void RepoView::stepRebase() {
  if (nativeInteractiveRebaseActive())
    openInteractiveRebase()->resumeWhenReady(git::InteractiveRebase::Step);
}

bool RepoView::rebaseOngoing() const {
  return nativeInteractiveRebaseActive() || git::Repository(mRepo).rebaseOngoing();
}

void RepoView::rebase(const git::AnnotatedCommit &upstream, LogEntry *parent,
                       const std::function<void()> &completed) {
  git::Branch head = mRepo.head();
  if (!head.isValid()) {
    addLogEntry(tr("Invalid head."), tr("Abort"), parent);
    return;
  }

  mRebase = parent;
  mRebaseCompleted = completed;

  mRepo.rebase(upstream, mDetails->overrideUser(), mDetails->overrideEmail());
}

void RepoView::rebaseInitError() {
  mRebaseCompleted = {};
  const git::Branch head = mRepo.head();
  Q_ASSERT(head.isValid());
  LogEntry *err = error(mRebase, tr("rebase"), head.name());
  // Add stash hint if the failure was because of uncommitted changes.
  QString msg = git::Repository::lastError();
  int kind = git::Repository::lastErrorKind();
  if (kind == GIT_ERROR_REBASE && msg.contains("changes exist")) {
    QString text =
        tr("You may be able to rebase by <a href='action:stash'>stashing</a> "
           "before trying to <a href='action:rebase'>rebase</a>. Then "
           "<a href='action:unstash'>unstash</a> to restore your changes.");
    err->addEntry(LogEntry::Hint, text);
  }
  mRebase = nullptr;
}

void RepoView::rebaseCommitInvalid(const git::Rebase rebase) {
  mRebaseCompleted = {};
  const git::Branch head = mRepo.head();
  error(mRebase, tr("rebase"), head.name());
}

void RepoView::rebaseAboutToRebase(const git::Rebase rebase,
                                   const git::Commit before, int currIndex) {
  QString beforeText = before.link();
  const qulonglong totalOps = static_cast<qulonglong>(rebase.count());
  QString step = tr("%1/%2").arg(currIndex).arg(QString::number(totalOps));
  QString text = tr("%1 - %2").arg(step, beforeText);
  mRebase->addEntry(text, tr("Apply"));
}

void RepoView::rebaseConflict(const git::Rebase rebase) {
  mRebaseCompleted = {};
  if (mRebase) {
    mRebase->addEntry(tr("Please resolve conflicts before continue"),
                      tr("Conflict"));
    mDetails->setCommitMessage(rebase.commitToRebase()
                                   .message(git::Commit::SubstituteEmoji)
                                   .trimmed());
  }
  refresh(false);
}

void RepoView::rebaseCommitSuccess(const git::Rebase rebase,
                                   const git::Commit before,
                                   const git::Commit after, int currIndex) {
  QString beforeText = before.link();
  const qulonglong totalOps = static_cast<qulonglong>(rebase.count());
  QString step = tr("%1/%2").arg(currIndex).arg(QString::number(totalOps));
  auto *lastEntry = mRebase->lastEntry();
  if (lastEntry) {
    lastEntry->setText(
        (after == before)
            ? tr("%1 - %2 <i>already applied</i>").arg(step, beforeText)
            : tr("%1 - %2 as %3").arg(step, beforeText, msg(after)));
  }

  // Yield to the main event loop.
  // So the status of the rebase is shown
  // Without it, the rebase status will be shown at the end of the
  // rebase when the event loop will be processed
  QCoreApplication::processEvents();
}

void RepoView::rebaseFinished(const git::Rebase rebase) {
  QString text = tr("Rebase finished");
  mRebase->addEntry(text, tr("Rebase"));
  mRebase = nullptr;
  const auto completed = std::move(mRebaseCompleted);
  mRebaseCompleted = {};
  if (completed) completed();
}

void RepoView::squash(const git::AnnotatedCommit &upstream, LogEntry *parent) {
  git::Branch head = mRepo.head();
  Q_ASSERT(head.isValid());

  // Try to merge.
  if (!mRepo.merge(upstream)) {
    LogEntry *err = error(parent, tr("squash"), head.name());

    // Add stash hint if the failure was because of uncommitted changes.
    QString msg = git::Repository::lastError();
    int kind = git::Repository::lastErrorKind();
    if (kind == GIT_ERROR_MERGE && msg.contains("overwritten by merge")) {
      QString text =
          tr("You may be able to rebase by <a href='action:stash'>stashing</a> "
             "before trying to <a href='action:merge'>merge</a>. Then "
             "<a href='action:unstash'>unstash</a> to restore your changes.");
      err->addEntry(LogEntry::Hint, text);
    }

    return;
  }

  // Make squash effect.
  mRepo.cleanupState();

  // Check for conflicts.
  checkForConflicts(parent, tr("squash"));
}

void RepoView::revert(const git::Commit &commit) {
  if (!commit.isValid())
    return;

  QString link = commit.link();
  LogEntry *parent = addLogEntry(link, tr("Revert"));

  // FIXME: Report which files conflicted?
  if (!commit.revert()) {
    error(parent, tr("revert"), link);
    return;
  }

  // Check for conflicts.
  if (checkForConflicts(parent, tr("revert")))
    return;

  git::Signature committer = mRepo.defaultSignature(
      nullptr, mDetails->overrideUser(), mDetails->overrideEmail());

  QString id = commit.id().toString();
  QString summary = commit.summary();
  QString msg = tr("Revert \"%1\"\n\nThis reverts commit %2.").arg(summary, id);
  if (Settings::instance()->prompt(Prompt::Kind::Revert)) {
    // Prompt to edit message.
    bool suspended = suspendLogTimer();
    CommitDialog *dialog = new CommitDialog(msg, Prompt::Kind::Revert, this);
    connect(dialog, &QDialog::rejected, this, [this, parent, suspended] {
      resumeLogTimer(suspended);
      mergeAbort(parent);
    });
    connect(dialog, &QDialog::accepted, this,
            [this, dialog, parent, suspended, commit, committer] {
              resumeLogTimer(suspended);
              // TODO: or doing it differently
              this->commit(commit.author(), committer, dialog->message(),
                           git::AnnotatedCommit(), parent);
            });

    dialog->open();
    return;
  }

  // Automatically commit with the default message.
  this->commit(commit.author(), committer, msg, git::AnnotatedCommit(), parent);
}

void RepoView::cherryPick(const git::Commit &commit) {
  if (!commit.isValid())
    return;
  if (!mSkipSubtreeRecognition) {
    recognizeSubtreeIntegration(git::SubtreeWorkflow::CherryPick, commit, Default, [this, commit] {
      QScopedValueRollback guard(mSkipSubtreeRecognition, true); cherryPick(commit);
    });
    return;
  }

  QString link = commit.link();
  git::Branch head = mRepo.head();
  QString name = head.isValid() ? head.name() : tr("<i>detached HEAD</i>");
  QString text = tr("%1 on %2").arg(link, name);
  LogEntry *parent = addLogEntry(text, tr("Cherry-pick"));

  // FIXME: Report which files conflicted?
  if (!mRepo.cherryPick(commit)) {
    error(parent, tr("cherry-pick"), link);
    return;
  }

  // Check for conflicts.
  if (checkForConflicts(parent, tr("cherry-pick")))
    return;

  git::Signature committer = mRepo.defaultSignature(
      nullptr, mDetails->overrideUser(), mDetails->overrideEmail());

  QString msg = commit.message();
  if (Settings::instance()->prompt(Prompt::Kind::CherryPick)) {
    // Prompt to edit message.
    bool suspended = suspendLogTimer();
    CommitDialog *dialog =
        new CommitDialog(msg, Prompt::Kind::CherryPick, this);
    connect(dialog, &QDialog::rejected, this, [this, parent, suspended] {
      resumeLogTimer(suspended);
      mergeAbort(parent);
    });
    connect(dialog, &QDialog::accepted, this,
            [this, dialog, parent, suspended, commit, committer] {
              resumeLogTimer(suspended);
              this->commit(commit.author(), committer, dialog->message(),
                           git::AnnotatedCommit(), parent);
            });

    dialog->open();
    return;
  }

  // Automatically commit with the default message.
  this->commit(commit.author(), committer, msg, git::AnnotatedCommit(), parent);
}

namespace {
void showPushError(RepoView *view, const QString &reason, const QString &details,
                   bool configureRemote = false, const std::function<void()> &review = {},
                   const std::function<void()> &forceReview = {});
}

void RepoView::promptToForcePush(const git::Remote &remote,
                                 const git::Reference &src, const QString &target) {
  const auto source = src.isValid() ? src : mRepo.head();
  const auto configuredRemote = source.isValid() ? mRepo.gitConfig().value<QString>(QString("branch.%1.remote").arg(source.name())) : QString();
  const auto selected = remote.isValid() ? mRepo.lookupRemote(remote.name())
      : !configuredRemote.isEmpty() ? mRepo.lookupRemote(configuredRemote) : mRepo.defaultRemote();
  const auto configuredTarget = source.isValid() ? mRepo.gitConfig().value<QString>(QString("branch.%1.merge").arg(source.name())) : QString();
  const auto destination = !target.isEmpty() ? target : !configuredTarget.isEmpty() ? configuredTarget : source.qualifiedName();
  if (!source.isValid() || !source.isLocalBranch() || !selected.isValid() ||
      !destination.startsWith("refs/heads/") || !git::Reference::isNameValid(destination)) {
    showPushError(this, tr("Choose a local branch and remote branch destination for Force With Lease."),
                  tr("Force With Lease is available only for a selected local branch and a named remote branch."));
    return;
  }
  const auto reviewed = git::Branch(source).upstream();
  if (!reviewed.isValid() || configuredRemote != selected.name() || configuredTarget != destination) {
    showPushError(this, tr("Fetch and review this branch's push destination first."),
                  tr("Force With Lease requires a configured upstream for the selected remote branch. No push was attempted."));
    return;
  }
  const auto reviewedId = reviewed.target().id();
  const auto sourceId = source.target().id();
  const auto pushUrl = selected.pushUrl();
  const auto probe = mRepo.anonymousRemote(pushUrl);
  auto watcher = new QFutureWatcher<QPair<int, QList<git::Remote::Head>>>();
  auto callbacks = new RemoteCallbacks(RemoteCallbacks::Receive, nullptr, pushUrl, selected.name(), watcher, mRepo);
  connect(watcher, &QFutureWatcher<QPair<int, QList<git::Remote::Head>>>::finished,
          watcher, &QObject::deleteLater);
  connect(this, &QObject::destroyed, watcher, [callbacks] { callbacks->setCanceled(true); });
  connect(watcher, &QFutureWatcher<QPair<int, QList<git::Remote::Head>>>::finished, this,
          [this, watcher, callbacks, source, sourceId, selected, destination, pushUrl, reviewedId] {
    const auto result = watcher->result();
    if (callbacks->isCanceled())
      return;
    if (result.first) {
      showPushError(this, tr("Could not inspect the push destination."),
                    tr("Fetch and review the remote branch, then retry Force With Lease."));
      return;
    }
    git::Id expected;
    for (const auto &head : result.second)
      if ("refs/heads/" + head.name == destination) expected = head.target;
    if (!expected.isValid()) {
      showPushError(this, tr("The remote branch was not advertised."),
                    tr("Fetch and review the destination before retrying. No push was attempted."));
      return;
    }
    if (expected != reviewedId) {
      showPushError(this, tr("The remote branch has changed since it was fetched."),
                    tr("Fetch and review its new commits before retrying Force With Lease. No push was attempted."));
      return;
    }
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Force With Lease?"),
        tr("Replace %1 on %2 with %3?").arg(destination, selected.name(), source.qualifiedName()),
        QMessageBox::Cancel, this);
    dialog->setObjectName("PushLeaseReviewDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setInformativeText(tr("The remote currently points to %1. This may remove commits from the remote branch. Review its history before confirming. The push will stop if the remote changes.").arg(expected.toString()));
    auto accept = dialog->addButton(tr("Force With Lease"), QMessageBox::AcceptRole);
    connect(accept, &QPushButton::clicked, this, [this, selected, source, sourceId, destination, pushUrl, expected] {
      const auto current = mRepo.lookupRef(source.qualifiedName());
      const auto remoteNow = mRepo.lookupRemote(selected.name());
      if (!current.isValid() || current.target().id() != sourceId || !remoteNow.isValid() || remoteNow.pushUrl() != pushUrl) {
        showPushError(this, tr("The branch or remote changed during review."),
                      tr("Review the current source and destination again. No push was attempted."));
        return;
      }
      push(remoteNow, current, destination, false, true, false, {}, expected);
    });
    dialog->open();
  });
  watcher->setFuture(QtConcurrent::run([probe, callbacks] {
    QList<git::Remote::Head> heads;
    const auto result = git::Remote(probe).heads(callbacks, heads);
    return qMakePair(result.error(), heads);
  }));
}

namespace {
void showPushError(RepoView *view, const QString &reason, const QString &details,
                   bool configureRemote, const std::function<void()> &review,
                   const std::function<void()> &forceReview) {
  QWidget *parent = view;
  if (auto modal = QApplication::activeModalWidget())
    for (auto ancestor = static_cast<QObject *>(modal); ancestor; ancestor = ancestor->parent())
      if (ancestor == view->window()) { parent = modal; break; }
  auto dialog = new QMessageBox(QMessageBox::Warning, RepoView::tr("Push failed"),
      reason, QMessageBox::Close, parent);
  dialog->setObjectName("PushErrorDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->setEscapeButton(QMessageBox::Close);
  QObject::connect(view, &QObject::destroyed, dialog, &QObject::deleteLater);
  dialog->setTextFormat(Qt::PlainText);
  dialog->setDetailedText(details);
  addRemoteErrorActions(view, dialog);
  if (configureRemote) {
    auto configure = dialog->addButton(RepoView::tr("Configure Remotes…"), QMessageBox::ActionRole);
    configure->setObjectName("ConfigurePushRemotes");
    QObject::connect(configure, &QPushButton::clicked, view, [view, dialog] {
      dialog->accept();
      view->configureSettings(ConfigDialog::Remotes);
    });
  }
  if (review) {
    auto button = dialog->addButton(RepoView::tr("Fetch Remote for Review"), QMessageBox::ActionRole);
    button->setObjectName("FetchRejectedPushRemote");
    QObject::connect(button, &QPushButton::clicked, view, [dialog, review] {
      dialog->accept();
      review();
    });
  }
  if (forceReview) {
    auto button = dialog->addButton(RepoView::tr("Review Force With Lease…"), QMessageBox::ActionRole);
    button->setObjectName("ReviewRejectedPushLease");
    QObject::connect(button, &QPushButton::clicked, view, [dialog, forceReview] {
      dialog->accept();
      forceReview();
    });
  }
  dialog->open();
}

QString configurePushedUpstream(const git::Repository &repository, const git::Reference &source,
                                 const QString &remote, const QString &destination,
                                 const QString &previousRemote, const QString &previousMerge) {
  const auto current = repository.lookupBranch(source.name(), GIT_BRANCH_LOCAL);
  if (!current.isValid() || current.target().id() != source.target().id())
    return RepoView::tr("The push completed, but the source branch changed. Tracking was not configured; inspect the remote before pushing again.");
  git_repository *native = nullptr;
  git_config *config = nullptr;
  git_transaction *transaction = nullptr;
  const auto cleanup = qScopeGuard([&] {
    git_transaction_free(transaction); git_config_free(config); git_repository_free(native);
  });
  const auto remoteKey = QString("branch.%1.remote").arg(source.name()).toUtf8();
  const auto mergeKey = QString("branch.%1.merge").arg(source.name()).toUtf8();
  auto value = [&](const QByteArray &key) {
    git_buf out = GIT_BUF_INIT;
    git_config_get_string_buf(&out, config, key.constData());
    const auto text = QString::fromUtf8(out.ptr, out.size);
    git_buf_dispose(&out);
    return text;
  };
  if (git_repository_open(&native, repository.dir().absolutePath().toUtf8()) ||
      git_repository_config(&config, native) || git_config_lock(&transaction, config))
    return RepoView::tr("The push completed, but tracking configuration could not be locked: %1").arg(git::Repository::lastError());
  if (value(remoteKey) != previousRemote || value(mergeKey) != previousMerge)
    return RepoView::tr("The push completed, but this branch's tracking settings changed. They were kept unchanged.");
  if (git_config_set_string(config, remoteKey.constData(), remote.toUtf8()) ||
      git_config_set_string(config, mergeKey.constData(), destination.toUtf8()) || git_transaction_commit(transaction))
    return RepoView::tr("The push completed, but tracking could not be configured: %1").arg(git::Repository::lastError());
  emit repository.notifier()->referenceUpdated(current);
  return {};
}
}

void RepoView::push(const git::Remote &rmt, const git::Reference &src,
                    const QString &dst, bool setUpstream, bool force,
                    bool tags, const std::function<void(bool)> &completed,
                    const git::Id &lease) {
  if (mWatcher) {
    // Queue push.
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, rmt, src, dst, setUpstream, force, tags, completed, lease] {
              push(rmt, src, dst, setUpstream, force, tags, completed, lease);
            });

    return;
  }

  git::Reference ref = src.isValid() ? src : mRepo.head();
  QString refName = ref.isValid() ? ref.name() : tr("<i>no reference</i>");

  const bool localBranch = ref.isValid() && ref.isLocalBranch();
  const auto config = mRepo.gitConfig();
  const auto remoteKey = QString("branch.%1.remote").arg(refName), mergeKey = QString("branch.%1.merge").arg(refName);
  const auto previousRemote = localBranch ? config.value<QString>(remoteKey) : QString();
  const auto previousMerge = localBranch ? config.value<QString>(mergeKey) : QString();
  const bool configuredOrdinaryRemote = dst.isEmpty() && !previousRemote.isEmpty();
  git::Remote remote = rmt.isValid() ? rmt : configuredOrdinaryRemote ? mRepo.lookupRemote(previousRemote) : mRepo.defaultRemote();
  if (!remote.isValid() && !rmt.isValid() && !configuredOrdinaryRemote && mRepo.remotes().size() == 1) remote = mRepo.remotes().first();
  QString name = remote.isValid() ? remote.name() : tr("<i>no remote</i>");

  git::Branch upstream = localBranch ? git::Branch(ref).upstream() : git::Branch();
  git::Remote upstreamRemote = upstream ? upstream.remote() : git::Remote();
  if (upstreamRemote.isValid() && (!remote.isValid() || upstreamRemote.name() != remote.name()))
    upstream = git::Branch();

  QString title = !force ? tr("Push") : tr("Push (Force)");
  QString text = tr("%1 to %2").arg(refName, name);
  QPointer<LogEntry> entry = addLogEntry(text, title);
  entry->setErrorDialogHandled(); // Push has its own actionable error dialog.
  const auto failed = [this, completed] {
    emit remoteOperationFinished("push", false);
    if (completed) completed(false);
  };

  if (force && (!lease.isValid() || tags)) {
    const auto reason = tr("Force Push requires a reviewed destination and Force With Lease confirmation.");
    entry->addEntry(LogEntry::Error, reason);
    showPushError(this, reason, tr("No push was attempted. Review the remote branch and retry Force With Lease."));
    failed();
    return;
  }

  if (!ref.isValid() || (!localBranch && (!src.isValid() || !ref.isTag()))) {
    QString text = src.isValid() ? tr("Select a local branch or tag as the Push To source.") : tr("You are not currently on a branch.");
    LogEntry *err = entry->addEntry(LogEntry::Error, text);
    if (mRepo.isHeadUnborn()) {
      QString hint = tr("Create a commit to add the default '%1' branch.");
      err->addEntry(LogEntry::Hint, hint.arg(mRepo.unbornHeadName()));
    } else {
      QString hint =
          tr("You can <a href='action:checkout'>checkout</a> a branch "
             "then <a href='action:push'>push</a> again, or "
             "<a href='action:push-to'>push to an explicit branch</a>.");
      err->addEntry(LogEntry::Hint, hint);
    }

    showPushError(this, text, tr("Check out a local branch before ordinary Push, or select a branch/tag explicitly with Push To."));
    failed();
    return;
  }

  if (!remote.isValid()) {
    QString text = tr("The current branch '%1' has no default remote.");
    LogEntry *err = entry->addEntry(LogEntry::Error, text.arg(refName));
    QString hint1 =
        tr("You may want to <a href='action:add-remote?name=origin'>add a "
           "remote "
           "named 'origin'</a>. Then <a href='action:push?set-upstream=true'>"
           "push and set the current branch's upstream</a> to begin tracking a "
           "remote branch called 'origin/%1'.")
            .arg(refName);
    QString hint2 =
        tr("You can also <a href='action:push-to'>push to an explicit URL</a> "
           "if you don't want to track a remote branch.");
    err->addEntry(LogEntry::Hint, hint1);
    err->addEntry(LogEntry::Hint, hint2);
    showPushError(this, text.arg(refName), tr("Add or select a configured remote for branch '%1'. Then push again; no refs or tracking settings have changed.").arg(refName), true);
    failed();
    return;
  }

  const bool establishTracking = setUpstream || (!src.isValid() && dst.isEmpty() && !force &&
      previousRemote.isEmpty() && previousMerge.isEmpty() && localBranch);
  QString destination = dst;
  if (destination.isEmpty()) destination = !previousMerge.isEmpty() && previousRemote == name ? previousMerge : ref.qualifiedName();
  if (!destination.startsWith("refs/")) destination = (ref.isTag() ? "refs/tags/" : "refs/heads/") + destination;
  if (!git::Reference::isNameValid(destination) ||
      (establishTracking && (!localBranch || name.isEmpty() || !destination.startsWith("refs/heads/")))) {
    const auto reason = tr("Choose a valid destination reference. Tracking requires a local branch and a configured remote branch target.");
    entry->addEntry(LogEntry::Error, reason);
    showPushError(this, reason, tr("Source: %1\nDestination: %2\nRemote: %3").arg(ref.qualifiedName(), destination, name));
    failed();
    return;
  }
  const auto configuredRemote = name.isEmpty() ? git::Remote() : mRepo.lookupRemote(name);
  const QString configuredUrl = configuredRemote.isValid() ? configuredRemote.url() : QString();
  const QString configuredPushUrl = configuredRemote.isValid() ? configuredRemote.pushUrl() : QString();

  if (dst.isEmpty() && !force && !tags && localBranch &&
      !previousMerge.isEmpty() && previousMerge != ref.qualifiedName()) {
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Review Push Destination"),
        tr("Branch '%1' tracks '%2' on '%3'. Choose the destination before pushing.")
            .arg(refName, previousMerge, name), QMessageBox::Cancel, this);
    dialog->setObjectName("PushDestinationReviewDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setInformativeText(tr("Publish and track creates or updates '%1' and changes this branch's upstream only after a successful push. Push configured destination updates '%2' and preserves its tracking settings.")
        .arg(ref.qualifiedName(), destination));
    auto publish = dialog->addButton(tr("Publish Same Name and Track"), QMessageBox::ActionRole);
    publish->setObjectName("PublishSameNameAndTrack");
    auto configured = dialog->addButton(tr("Push Configured Destination"), QMessageBox::ActionRole);
    configured->setObjectName("PushConfiguredDestination");
    dialog->setDefaultButton(QMessageBox::Cancel);
    dialog->setEscapeButton(QMessageBox::Cancel);
    connect(dialog, &QDialog::finished, this,
        [this, dialog, publish, configured, ref, name, configuredUrl, configuredPushUrl, destination,
         previousRemote, previousMerge, remoteKey, mergeKey, completed, failed, entry] {
      if (dialog->clickedButton() != publish && dialog->clickedButton() != configured) {
        if (completed) completed(false);
        return;
      }
      const auto current = mRepo.lookupRef(ref.qualifiedName());
      const auto currentHead = mRepo.head();
      const auto currentRemote = mRepo.lookupRemote(name);
      const auto currentConfig = mRepo.gitConfig();
      if (mWatcher || !current.isValid() || current.target().id() != ref.target().id() ||
          !currentHead.isValid() || currentHead.qualifiedName() != ref.qualifiedName() ||
          currentConfig.value<QString>(remoteKey) != previousRemote ||
          currentConfig.value<QString>(mergeKey) != previousMerge ||
          !currentRemote.isValid() || currentRemote.url() != configuredUrl ||
          currentRemote.pushUrl() != configuredPushUrl) {
        const auto reason = tr("The branch, upstream or remote changed while reviewing Push. Review the current destination again; no push was attempted.");
        if (entry) entry->addEntry(LogEntry::Error, reason);
        showPushError(this, reason, {});
        failed();
        return;
      }
      const bool retarget = dialog->clickedButton() == publish;
      push(currentRemote, current, retarget ? ref.qualifiedName() : destination,
           retarget, false, false, completed);
    });
    dialog->open();
    return;
  }

  mWatcher = new QFutureWatcher<git::Result>(this);
  connect(
      mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
      [this, ref, establishTracking, remote, name, configuredUrl, configuredPushUrl, destination, previousRemote, previousMerge, entry, completed, lease] {
        if (entry) entry->setBusy(false);

        git::Result result = mWatcher->result();
        bool success = bool(result) && !mCallbacks->isCanceled() && !mCallbacks->wasRejected();
        QString reason;
        const auto diagnostics = mCallbacks->diagnosticDetails();
        if (mCallbacks->isCanceled()) {
          reason = tr("Push canceled.");
          if (entry) entry->addEntry(LogEntry::Error, reason);
        } else if (int err = result.error()) {
          QString name = remote.name();
          QString errString = result.errorString();
          if (err == GIT_ENONFASTFORWARD)
            errString = lease.isValid()
                ? tr("The remote destination changed since review. Fetch and review it again before retrying Force With Lease.")
                : tr("Push was rejected because destination %1 on %2 differs from the local source. Fetch and review that branch. You can integrate its commits, or explicitly replace its history with Force With Lease after reviewing the commits that would be removed. Git Flow parent integration alone does not reconcile this destination.")
                      .arg(destination, name);
          if (mCallbacks->leaseRejected())
            errString = tr("The remote destination changed since review. Fetch and review it again before retrying Force With Lease.");
          reason = errString;
          LogEntry *errorEntry = entry ? error(entry, tr("push to"), name, errString, false) : nullptr;
          if (errorEntry && err == GIT_ENONFASTFORWARD) {
            if (ref.isTag()) {
              QString hint1 =
                  tr("The tag update may cause the remote to lose commits.");
              QString hint2 =
                  tr("If you want to risk the remote losing commits, you can "
                     "<a href='action:push?ref=%1&to=%2&force=true'>force "
                     "push</a>.");

              errorEntry->addEntry(LogEntry::Hint, hint1);
              errorEntry->addEntry(
                  LogEntry::Warning,
                  hint2.arg(ref.qualifiedName().toHtmlEscaped(),
                            name.toHtmlEscaped()));

            } else {
              QString hint1 = tr("Fetch and review the destination branch, then choose how to reconcile its history before retrying Push.");
              errorEntry->addEntry(LogEntry::Hint, hint1);
            }
          }
        } else if (mCallbacks->wasRejected()) {
          reason = tr("The server rejected the push: %1").arg(mCallbacks->rejectionDetails());
          if (entry) entry->addEntry(LogEntry::Error, reason);
        } else {
          mCallbacks->storeDeferredCredentials();
          if (entry && entry->entries().isEmpty())
            entry->addEntry(tr("Everything up-to-date."));

          if (establishTracking) {
            const auto currentRemote = mRepo.lookupRemote(name);
            if (!currentRemote.isValid() || currentRemote.url() != configuredUrl ||
                currentRemote.pushUrl() != configuredPushUrl)
              reason = tr("The push completed, but the remote configuration changed. Tracking was not configured.");
            else reason = configurePushedUpstream(mRepo, ref, name, destination, previousRemote, previousMerge);
            if (!reason.isEmpty()) {
              success = false;
              if (entry) entry->addEntry(LogEntry::Error, reason);
            }
          }
        }

        if (!success && !mCallbacks->isCanceled())
          showPushError(this, reason, tr("Source: %1\nDestination: %2\nRemote: %3\nNative result: %4\n\n%5")
              .arg(ref.qualifiedName(), destination, name).arg(result.error()).arg(diagnostics.isEmpty() ? reason : diagnostics), false,
              result.error() == GIT_ENONFASTFORWARD && !ref.isTag() ? std::function<void()>([this, name, configuredUrl] {
                const auto current = mRepo.lookupRemote(name);
                if (current.isValid() && current.url() == configuredUrl) fetch(current);
              }) : std::function<void()>(),
              result.error() == GIT_ENONFASTFORWARD && ref.isLocalBranch() ? std::function<void()>([this, remote, ref, destination] {
                promptToForcePush(remote, ref, destination);
              }) : std::function<void()>());

        mWatcher->deleteLater();
        mWatcher = nullptr;
        mCallbacks = nullptr;
        emit remoteOperationFinished("push", success);
        if (completed) completed(success);
      });

  QString url = remote.url();
  mCallbacks = new RemoteCallbacks(RemoteCallbacks::Send, entry, url,
                                   remote.name(), mWatcher, mRepo);
  if (lease.isValid()) mCallbacks->setPushLease(destination, lease, ref.target().id());
  connect(mCallbacks, &RemoteCallbacks::referenceUpdated, this,
          &RepoView::notifyReferenceUpdated);

  entry->setBusy(true);
  git::Result (git::Remote::*push)(git::Remote::Callbacks *,
                                   const git::Reference &, const QString &,
                                   bool, bool) = &git::Remote::push;
  mWatcher->setFuture(
      QtConcurrent::run(push, remote, mCallbacks, ref, destination, force, tags));
}

bool RepoView::commitSelected(const git::CommitScopeReview &review,
                               const QString &message, bool pushAfter) {
  if (QFileInfo(review.workdir).canonicalFilePath() != QFileInfo(mRepo.workdir().path()).canonicalFilePath()) {
    error(nullptr, tr("commit selected files"), {}, tr("The selected commit belongs to a different repository. Reopen Commit in this repository."));
    return false;
  }
  if (mRepo.state() != GIT_REPOSITORY_STATE_NONE || nativeInteractiveRebaseActive() ||
      hasSubtreeIntegrationPending() || git::GitFlow(mRepo.workdir().path()).recovery().active) {
    error(nullptr, tr("commit selected files"), {}, tr("Finish or abort the current operation before committing selected files."));
    return false;
  }
  bool fake = false;
  const auto committer = mRepo.defaultSignature(&fake, mDetails->overrideUser(), mDetails->overrideEmail());
  auto author = committer;
  if (review.amend) {
    const auto previous = mRepo.head().target().author();
    const auto user = mDetails->overrideUser(), email = mDetails->overrideEmail();
    author = mRepo.signature(user.isEmpty() ? previous.name() : user,
                             email.isEmpty() ? previous.email() : email, previous.date());
  }
  auto entry = addLogEntry(tr("Selected files"), review.amend ? tr("Amend Commit") : tr("Commit"));
  const auto failure = git::CommitScope::commit(review, message, author, committer, review.amend);
  if (!failure.isEmpty()) { error(entry, tr("commit selected files"), {}, failure); return false; }
  mRepo.index().reload();
  entry->setText(msg(mRepo.head().target()));
  refresh(true); pushCommittedChanges(pushAfter); emit commitCreated(); return true;
}

bool RepoView::commit(const QString &message,
                      const git::AnnotatedCommit &upstream, LogEntry *parent,
                      bool force, bool pushAfter) {

  bool fakeSignature = false;
  git::Signature signature = mRepo.defaultSignature(
      &fakeSignature, mDetails->overrideUser(), mDetails->overrideEmail());
  return commit(signature, signature, message, upstream, parent, force,
                fakeSignature, pushAfter);
}

bool RepoView::commit(const git::Signature &author,
                      const git::Signature &commiter, const QString &message,
                      const git::AnnotatedCommit &upstream, LogEntry *parent,
                      bool force, bool fakeSignature, bool pushAfter) {
  if (nativeInteractiveRebaseActive()) {
    openInteractiveRebase();
    return false;
  }
  if (mSubtreeAbortWatcher) return false;
  git::SubtreeWorkflow::Pending subtree;
  if (hasSubtreeIntegrationPending()) {
    subtree = git::SubtreeWorkflow::pending(mRepo.workdir().path());
    if (!subtree.error.isEmpty()) {
      auto error = new QMessageBox(QMessageBox::Warning, tr("Subtree recovery changed"), subtree.error, QMessageBox::Ok, this);
      error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return false;
    }
    if (subtree.finished) {
      const auto cleanup = git::SubtreeWorkflow::clearPending(mRepo.workdir().path());
      if (!cleanup.isEmpty()) { addLogEntry(cleanup, tr("Subtree recovery"))->addEntry(LogEntry::Error, cleanup); return false; }
    }
  }
  QScopedValueRollback suppressSubtreePush(mSuppressAutomaticPush,
      mSuppressAutomaticPush || (subtree.active && !pushAfter));
  // Check for detached head.
  git::Reference head = mRepo.head();
  if (!force && head.isValid() && !head.isLocalBranch()) {
    QString title = tr("Commit?");
    QString text = tr("Are you sure you want to commit on a detached HEAD?");
    QMessageBox *dialog = new QMessageBox(QMessageBox::Warning, title, text,
                                          QMessageBox::Cancel, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    dialog->setInformativeText(
        tr("<p>You are in a detached HEAD state. You can still commit, but the "
           "new commit will not be reachable from any branch. If you want to "
           "commit to an existing branch, checkout the branch first.</p>"));

    QPushButton *accept =
        dialog->addButton(tr("Commit"), QMessageBox::AcceptRole);
    connect(accept, &QPushButton::clicked, this,
            [this, author, commiter, message, upstream, parent, fakeSignature, pushAfter] {
              this->commit(author, commiter, message, upstream, parent, true,
                           fakeSignature, pushAfter);
            });

    dialog->open();
    return false;
  }

  QString text = tr("<i>no commit</i>");
  LogEntry *entry = addLogEntry(text, tr("Commit"), parent);

  if (subtree.active) {
    auto index = mRepo.index();
    if (!index.reload()) {
      error(entry, tr("read the resolved subtree index"));
      return false;
    }
    if (index.hasConflicts()) {
      error(entry, tr("complete subtree integration"), subtree.prefix,
          tr("Resolve and stage all conflicts before committing the subtree integration."));
      return false;
    }
  }

  auto effectiveAuthor = author;
  auto effectiveUpstream = upstream;
  if (subtree.active) {
    if (subtree.kind == "cherry-pick") {
      const auto source = mRepo.lookupCommit(subtree.source);
      if (!source.isValid()) { error(entry, tr("complete subtree cherry-pick"), subtree.source, tr("The original source commit is unavailable.")); return false; }
      effectiveAuthor = source.author(); effectiveUpstream = {};
    } else if (subtree.kind == "merge") {
      const auto target = mRepo.lookupCommit(subtree.mergeTarget);
      if (!target.isValid()) { error(entry, tr("complete subtree merge"), subtree.mergeTarget, tr("The native merge target is unavailable.")); return false; }
      effectiveUpstream = target.annotatedCommit();
    } else effectiveUpstream = {};
  }
  git::Commit commit = mRepo.commit(effectiveAuthor, commiter, message, effectiveUpstream);

  if (!commit.isValid()) {
    error(entry, tr("commit"));
    return false;
  }
  if (subtree.active) {
    const auto cleanup = git::SubtreeWorkflow::clearPending(mRepo.workdir().path());
    if (!cleanup.isEmpty()) entry->addEntry(LogEntry::Warning, cleanup);
  }

  // Log commit message.
  entry->setText(msg(commit));
  if (fakeSignature) {
    QString text =
        tr("This commit was signed with a generated user name and email.");
    QString hint1 =
        tr("Consider setting the user name and email in "
           "<a href='action:config?global=true'>global settings</a>.");
    QString hint2 = tr(
        "If you want to limit the name and email settings to this repository, "
        "<a href='action:config'>edit repository settings</a> instead.");
    QString hint3 =
        tr("After settings have been updated, <a href='action:amend'> amend "
           "this commit</a> to record the new user name and email.");
    LogEntry *error = entry->addEntry(LogEntry::Error, text);
    error->addEntry(LogEntry::Hint, hint1);
    error->addEntry(LogEntry::Hint, hint2);
    error->addEntry(LogEntry::Hint, hint3);
  }

  pushCommittedChanges(pushAfter);

  emit commitCreated();
  return true;
}

void RepoView::pushCommittedChanges(bool requested) {
  if (mSuppressAutomaticPush || rebaseOngoing()) return;
  // An explicit Commit & Push and the automatic policy produce one transfer.
  bool enable =
      Settings::instance()->value(Setting::Id::PushAfterEachCommit).toBool();
  if (requested) {
    git::Branch head = mRepo.head();
    // Bind a queued push to this branch, even if another repository operation
    // is still running. The first push also establishes its upstream.
    push(git::Remote(), head, QString(),
         head.isValid() && !head.upstream().isValid());
  } else if (mRepo.appConfig().value<bool>("autopush.enable", enable)) {
    push();
  }
}

bool RepoView::amendHead(const git::Reference &expectedHead,
                         const QString &message, bool pushAfter) {
  const auto head = mRepo.head();
  auto entry = addLogEntry(tr("Amending last commit"), tr("Amend"));
  if (!expectedHead.isValid() || !head.isValid() || !head.isLocalBranch() ||
      !head.target().isValid() || !expectedHead.target().isValid() ||
      head.qualifiedName() != expectedHead.qualifiedName() ||
      head.target() != expectedHead.target() ||
      mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
    entry->addEntry(LogEntry::Error,
        tr("HEAD or the repository state changed. Reopen Amend last commit before submitting."));
    return false;
  }
  if (message.trimmed().isEmpty()) {
    entry->addEntry(LogEntry::Error, tr("A commit message is required."));
    return false;
  }

  const auto original = expectedHead.target();
  const auto previousAuthor = original.author();
  const auto user = mDetails->overrideUser();
  const auto email = mDetails->overrideEmail();
  const auto author = mRepo.signature(user.isEmpty() ? previousAuthor.name() : user,
                                     email.isEmpty() ? previousAuthor.email() : email,
                                     previousAuthor.date());
  if (!mRepo.amend(original, author, mRepo.defaultSignature(), message)) {
    error(entry, tr("amend"));
    return false;
  }
  entry->setText(msg(mRepo.head().target()));
  pushCommittedChanges(pushAfter);

  emit commitCreated();
  return true;
}

void RepoView::amendCommit() {
  if (nativeInteractiveRebaseActive()) {
    openInteractiveRebase();
    return;
  }
  const auto head = mRepo.head();
  if (mRepo.isBare() || !head.isValid() || !head.isLocalBranch() ||
      !head.target().isValid() || mRepo.state() != GIT_REPOSITORY_STATE_NONE) {
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Cannot amend commit"),
        tr("Amend requires an existing commit on a local branch and no unfinished Git operation."),
        QMessageBox::Ok, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
    return;
  }
  QStringList selected;
  if (commits().isEmpty())
    if (auto files = mDetails->findChild<DoubleTreeWidget *>()) selected = files->selectedFiles();
  mDetails->beginAmend();
  if (!mDetails->beginSelectedCommit(selected)) return;
  mDetails->focusCommitEditor();
}

void RepoView::promptToCheckout() {
  git::Reference ref = reference();
  CheckoutDialog *dialog = new CheckoutDialog(mRepo, ref, this);
  connect(dialog, &QDialog::accepted, this,
          [this, dialog] { checkout(dialog->reference(), dialog->detach()); });

  dialog->open();
}

void RepoView::checkout(const git::Commit &commit, const QStringList &paths) {
  QString count = QString::number(paths.size());
  QString name = (paths.size() == 1) ? tr("file") : tr("files");
  QString text = tr("%1 - %2 %3").arg(commit.link(), count, name);
  LogEntry *entry = addLogEntry(text, tr("Checkout"));

  CheckoutCallbacks callbacks(entry, GIT_CHECKOUT_NOTIFY_ALL);
  int strategy = GIT_CHECKOUT_SAFE | GIT_CHECKOUT_DONT_UPDATE_INDEX;
  if (!mRepo.checkout(commit, &callbacks, paths, strategy)) {
    auto failure = error(entry, tr("checkout files"), count + ' ' + name);
    for (const auto &path : callbacks.conflicts())
      failure->addEntry(LogEntry::File, path)->setStatus('!');
    return;
  }
  mRefs->select(mRepo.head());
}

void RepoView::checkout(const git::Reference &ref, bool detach) {
  Q_ASSERT(ref.isValid());

  if (!ref.isRemoteBranch()) {
    checkout(ref.target(), ref, detach);
    return;
  }

  // Prompt to create a new local branch instead
  // of checking out a remote tracking branch.
  QMessageBox *dialog = new QMessageBox(this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setIcon(QMessageBox::Question);
  dialog->setStandardButtons(QMessageBox::Cancel);
  dialog->setWindowTitle(tr("Checkout Detached HEAD?"));

  QPushButton *checkoutButton = dialog->addButton(tr("Checkout Detached HEAD"),
                                                  QMessageBox::DestructiveRole);
  connect(checkoutButton, &QPushButton::clicked, this,
          [this, ref, detach] { checkout(ref.target(), ref, detach); });

  QString name = ref.name();
  QString local = name.section('/', 1);
  if (mRepo.lookupBranch(local, GIT_BRANCH_LOCAL)) {
    dialog->setText(
        tr("Checking out remote branch '%1' will result in a detached HEAD "
           "state. Do you want to reset the existing local branch '%2' to "
           "this commit instead?")
            .arg(name, local));

    QPushButton *resetButton =
        dialog->addButton(tr("Reset Local Branch"), QMessageBox::AcceptRole);
    connect(resetButton, &QPushButton::clicked, this, [this, ref, local] {
      createBranch(local, ref.target(), ref, true, true);
    });
  } else {
    dialog->setText(
        tr("Checking out remote branch '%1' will result in a detached HEAD "
           "state. Do you want to create a new local branch called '%2' to "
           "track it instead?")
            .arg(name, local));
    dialog->setInformativeText(
        tr("Create a local branch to start tracking remote changes and make "
           "new commits. Check out the detached HEAD to temporarily put your "
           "working directory into the state of the remote branch."));

    QPushButton *createButton =
        dialog->addButton(tr("Create Local Branch"), QMessageBox::AcceptRole);
    connect(createButton, &QPushButton::clicked, this, [this, ref, local] {
      createBranch(local, ref.target(), ref, true);
    });
  }

  dialog->open();
}

void RepoView::checkout(const git::Commit &commit, const git::Reference &ref,
                        bool detach) {
  Q_ASSERT(detach || ref.isValid());

  QString name = tr("<i>no commit</i>");
  if (!detach && ref.isValid()) {
    name = ref.name();
  } else if (commit.isValid()) {
    name = commit.link();
  }

  LogEntry *entry = addLogEntry(name, tr("Checkout"));
  CheckoutCallbacks callbacks(entry, GIT_CHECKOUT_NOTIFY_DIRTY);
  if (!commit.isValid() || !mRepo.checkout(commit, &callbacks) ||
      (detach && !mRepo.setHeadDetached(commit)) ||
      (!detach && !mRepo.setHead(ref))) {
    const auto reason = git::Repository::lastError();
    LogEntry *err = error(entry, tr("checkout"), name, reason, false);
    err->setErrorDialogHandled(); // The checkout review offers Commit/Stash recovery.
    for (const QString &path : callbacks.conflicts())
      err->addEntry(LogEntry::File, path)->setStatus('!');

    if (ref.isValid()) {
      QUrlQuery query;
      query.addQueryItem("ref", ref.qualifiedName());
      if (detach)
        query.addQueryItem("detach", "true");

      // Add stash hint.
      QString text =
          tr("You may be able to reconcile your changes with the conflicting "
             "files by <a href='action:stash'>stashing</a> before you "
             "<a href='action:checkout?%1'>checkout '%2'</a>. Then "
             "<a href='action:unstash'>unstash</a> to restore your changes.");
      err->addEntry(LogEntry::Hint, text.arg(query.toString(), ref.name()));
    }

    showCheckoutRecovery(commit, ref, detach, reason, callbacks.conflicts());
    return;
  }

  mSpecialNavigationContext = false;
  clearSubtreePathFilter();
  mCommits->setReference(mRepo.head());
  mCommits->selectRange("status", {}, true);
  mRefs->select(mRepo.head());
  emit checkoutSucceeded();
}

void RepoView::showCheckoutRecovery(const git::Commit &commit, const git::Reference &ref,
                                     bool detach, const QString &reason, const QStringList &conflicts) {
  auto dialog = new QMessageBox(QMessageBox::Warning, tr("Checkout blocked"),
      tr("Unable to check out '%1'.").arg(ref.isValid() ? ref.name() : commit.isValid() ? commit.id().toString() : tr("unavailable")), QMessageBox::Cancel, this);
  dialog->setObjectName("GitOperationErrorDialog"); dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setTextFormat(Qt::PlainText);
  dialog->setInformativeText(reason + (conflicts.isEmpty() ? QString() : tr("\n\nConflicting files:\n%1").arg(conflicts.join('\n'))) +
      tr("\n\nCommit your changes and retry Checkout, or save them in a stash and switch. Stash and Checkout includes untracked files; the stash is kept for later restoration with its original staging."));
  dialog->setDetailedText(tr("%1\n\nTarget: %2\nConflicting files:\n%3").arg(reason, ref.isValid() ? ref.qualifiedName() : commit.isValid() ? commit.id().toString() : tr("unavailable"), conflicts.join('\n')));
  const auto root = mRepo.workdir().path();
  const auto head = checkoutHeadKey(root);
  const auto indexPath = mRepo.dir().filePath("index");
  QFile index(indexPath); QByteArray indexBytes;
  const bool indexRead = index.open(QIODevice::ReadOnly);
  if (indexRead) indexBytes = index.readAll();
  const auto targetId = commit.isValid() ? commit.id().toString() : QString();
  const auto targetRef = ref.isValid() ? ref.qualifiedName() : QString();
  const auto prepared = checkoutStashSnapshot(root);
  const auto validTarget = [this, root, head, targetId, targetRef, detach] {
    if (head.isEmpty() || checkoutHeadKey(root) != head || mRepo.state() != GIT_REPOSITORY_STATE_NONE || mWatcher || mSelectiveStashBusy || mDiscardBusy) return false;
    if (!targetRef.isEmpty()) {
      const auto current = mRepo.lookupRef(targetRef);
      if (!current.isValid() || !current.target().isValid() || current.target().id().toString() != targetId) return false;
    }
    return !targetId.isEmpty() && (detach || !targetRef.isEmpty());
  };
  const auto validReview = [validTarget, indexPath, indexBytes, indexRead] {
    QFile fresh(indexPath);
    return validTarget() && indexRead && fresh.open(QIODevice::ReadOnly) && fresh.readAll() == indexBytes;
  };
  auto commitButton = dialog->addButton(tr("Commit Changes…"), QMessageBox::ActionRole); commitButton->setObjectName("CommitBeforeCheckout");
  auto stashButton = dialog->addButton(tr("Stash and Checkout"), QMessageBox::ActionRole); stashButton->setObjectName("StashBeforeCheckout");
  const bool ready = validReview() && !conflicts.isEmpty();
  commitButton->setEnabled(ready); stashButton->setEnabled(ready && prepared.ok() && !prepared.snapshot.paths.isEmpty());
  if (!prepared.ok()) stashButton->setToolTip(prepared.error);
  auto output = dialog->addButton(tr("Show Output"), QMessageBox::ActionRole); output->setObjectName("ShowOperationErrorOutput");
  connect(output, &QPushButton::clicked, this, [this, dialog] { dialog->accept(); focusPanel(OutputPanel); });
  connect(commitButton, &QPushButton::clicked, this, [this, dialog, validReview] {
    if (!validReview()) { dialog->setInformativeText(tr("HEAD, the target or staging changed. Retry Checkout to review the current state.")); return; }
    dialog->accept();
    if (mDetails->beginSelectedCommit({})) mDetails->focusCommitEditor();
  });
  connect(stashButton, &QPushButton::clicked, this, [this, dialog, validReview, validTarget, prepared, targetId, targetRef, detach] {
    if (!validReview()) { dialog->setInformativeText(tr("HEAD, the target or staging changed. Retry Checkout to review the current state.")); return; }
    if (!prepared.ok() || prepared.snapshot.paths.isEmpty() || !validReview()) {
      dialog->setInformativeText(!prepared.error.isEmpty() ? prepared.error : tr("Cannot safely review all local changes. No stash or checkout was performed.")); return;
    }
    mSelectiveStashBusy = true; dialog->accept();
    auto worker = new QFutureWatcher<git::SelectiveStashResult>(this);
    connect(worker, &QFutureWatcherBase::finished, this, [this, worker, validTarget, targetId, targetRef, detach] {
      const auto result = worker->result(); worker->deleteLater(); mSelectiveStashBusy = false; mRepo.index().reload(); refresh(true);
      if (!result.ok() || result.stashId.isEmpty() || !validTarget()) {
        const auto reason = !result.ok() ? result.error : tr("The checkout target or HEAD changed while saving. Checkout was stopped.");
        auto failure = new QMessageBox(QMessageBox::Warning, tr("Stash and Checkout stopped"), reason +
            (result.stashId.isEmpty() ? QString() : tr("\n\nYour stash was retained: %1. Apply it with its index when you want to restore the original staging.").arg(QString::fromLatin1(result.stashId))), QMessageBox::Ok, this);
        failure->setObjectName("StashCheckoutError"); failure->setAttribute(Qt::WA_DeleteOnClose); failure->open(); return;
      }
      addLogEntry(tr("Saved stash %1; it will remain available after checkout.").arg(QString::fromLatin1(result.stashId)), tr("Stash and Checkout"));
      checkout(mRepo.lookupCommit(targetId), targetRef.isEmpty() ? git::Reference() : mRepo.lookupRef(targetRef), detach);
    });
    worker->setFuture(QtConcurrent::run([snapshot = prepared.snapshot] { return git::SelectiveStash::save(snapshot, "Before checkout"); }));
  });
  dialog->open();
}

void RepoView::promptToCreateBranch(const git::Commit &commit) {
  NewBranchDialog *dialog = new NewBranchDialog(mRepo, commit, this);
  connect(dialog, &QDialog::accepted, this, [this, dialog] {
    createBranch(dialog->name(), dialog->target(), dialog->upstream(),
                 dialog->checkout());
  });

  dialog->open();
}

git::Branch RepoView::createBranch(const QString &name,
                                   const git::Commit &target,
                                   const git::Branch &upstream, bool checkout,
                                   bool force) {
  LogEntry *entry = addLogEntry(name, tr("New Branch"));
  git::Branch branch = mRepo.createBranch(name, target, force);
  if (!branch.isValid()) {
    error(entry, tr("create new branch"), name);
    return git::Branch();
  }

  // Start tracking.
  branch.setUpstream(upstream);

  // Checkout.
  if (checkout)
    this->checkout(branch);

  return branch;
}

void RepoView::promptToDeleteBranch(const git::Reference &ref) {
  DeleteBranchDialog *dialog = new DeleteBranchDialog(ref, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->open();
}

void RepoView::promptToRenameBranch(const git::Branch &branch) {
  Q_ASSERT(branch.isValid() && branch.isLocalBranch());
  RenameBranchDialog *dialog = new RenameBranchDialog(mRepo, branch, this);
  // The dialog contains the code which performs the rename
  dialog->open();
}

void RepoView::promptToStash() {
  // Prompt to edit stash commit message.
  if (!Settings::instance()->prompt(Prompt::Kind::Stash)) {
    stash();
    return;
  }

  // Reproduce default commit message.
  git::Reference head = mRepo.head();
  git::Commit commit = head.target();
  QString id = commit.shortId();
  QString ref = head.isBranch() ? head.name() : tr("(no branch)");
  QString msg = tr("WIP on %1: %2 %3").arg(ref, id, commit.summary());
  CommitDialog *dialog = new CommitDialog(msg, Prompt::Kind::Stash, this);
  connect(dialog, &QDialog::accepted, this, [this, msg, dialog] {
    QString userMsg = dialog->message();
    stash(msg != userMsg ? userMsg : QString());
  });

  dialog->open();
}

void RepoView::stash(const QString &message) {
  QString text = tr("<i>working directory</i>");
  LogEntry *entry = addLogEntry(text, tr("Stash"));

  if (mSelectiveStashBusy) {
    entry->addEntry(LogEntry::Error, tr("Wait for the current stash operation to finish."));
    return;
  }

  git::Commit commit = mRepo.stash(message);
  if (!commit.isValid()) {
    error(entry, tr("stash"), text);
    return;
  }

  entry->setText(msg(commit));
  refresh(false);
}

void RepoView::promptToStashSelection(const QStringList &paths) {
  if (paths.isEmpty() || !commits().isEmpty() || mSelectiveStashBusy) return;
  const auto prepared = git::SelectiveStash::inspect(mRepo.workdir().path(), paths);
  if (!prepared.ok()) {
    addLogEntry(tr("Selected files"), tr("Stash Selection"))->addEntry(LogEntry::Error, prepared.error);
    return;
  }
  auto dialog = new QDialog(this);
  dialog->setObjectName("StashSelectionDialog");
  dialog->setWindowTitle(tr("Stash Selection"));
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  auto layout = new QVBoxLayout(dialog);
  auto explanation = new QLabel(tr("Save and remove changes in these %n file(s). Other working files and their staging will be kept.", nullptr, prepared.snapshot.paths.size()), dialog);
  explanation->setWordWrap(true);
  layout->addWidget(explanation);
  auto files = new QListWidget(dialog);
  files->setObjectName("StashSelectionFiles");
  files->addItems(prepared.snapshot.paths);
  files->setSelectionMode(QAbstractItemView::NoSelection);
  layout->addWidget(files);
  auto message = new QLineEdit(dialog);
  message->setObjectName("StashSelectionMessage");
  message->setPlaceholderText(tr("Optional stash message"));
  message->setClearButtonEnabled(true);
  layout->addWidget(message);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Stash Selection"));
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  connect(dialog, &QDialog::accepted, this, [this, snapshot = prepared.snapshot, message] {
    saveSelectedStash(snapshot, message->text());
  });
  dialog->resize(520, 300);
  dialog->open();
  message->setFocus();
}

void RepoView::stashSelection(const QStringList &paths, const QString &message) {
  const auto prepared = git::SelectiveStash::inspect(mRepo.workdir().path(), paths);
  if (!prepared.ok()) {
    addLogEntry(tr("Selected files"), tr("Stash Selection"))->addEntry(LogEntry::Error, prepared.error);
    return;
  }
  saveSelectedStash(prepared.snapshot, message);
}

void RepoView::saveSelectedStash(const git::SelectiveStashSnapshot &snapshot, const QString &message) {
  QPointer<LogEntry> entry = addLogEntry(tr("%n selected file(s)", nullptr, snapshot.paths.size()), tr("Stash Selection"));
  if (mSelectiveStashBusy || mWatcher || mUndoLastCommitBusy) {
    entry->addEntry(LogEntry::Error, tr("Wait for the current repository operation to finish before stashing.")); return;
  }
  mSelectiveStashBusy = true;
  entry->setBusy(true);
  auto watcher = new QFutureWatcher<git::SelectiveStashResult>(this);
  connect(watcher, &QFutureWatcher<git::SelectiveStashResult>::finished, this, [this, watcher, entry] {
    const auto result = watcher->result();
    watcher->deleteLater();
    mSelectiveStashBusy = false;
    if (entry) entry->setBusy(false);
    if (entry && !result.ok()) {
      entry->addEntry(LogEntry::Error, result.error);
      if (!result.stashId.isEmpty())
        entry->addEntry(LogEntry::Hint, tr("The saved stash %1 is available for recovery. Inspect the selected working files and their index before applying it.").arg(QString::fromLatin1(result.stashId)));
    } else if (entry) {
      entry->addEntry(tr("Created stash %1. Other files and their staging were kept.").arg(QString::fromLatin1(result.stashId)));
    }
    if (result.changed) {
      emit mRepo.notifier()->referenceUpdated(mRepo.stashRef(), true);
      emit mRepo.notifier()->indexChanged(result.snapshot.paths, false);
      emit mRepo.notifier()->workdirChanged();
      refresh(true);
    }
  });
  watcher->setFuture(QtConcurrent::run([snapshot, message] { return git::SelectiveStash::save(snapshot, message); }));
}

git::Commit RepoView::selectedStash() const { return mRefs->currentStash(); }

void RepoView::promptToRenameCurrentStash() { promptToRenameStash(selectedStash()); }

void RepoView::promptToRenameStash(const git::Commit &stash) {
  if (!stash.isValid() || mSelectiveStashBusy) return;
  auto dialog = new QInputDialog(this);
  dialog->setObjectName("RenameStashDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle(tr("Rename Stash"));
  dialog->setLabelText(tr("New message for stash %1:").arg(stash.shortId()));
  dialog->setTextValue(stash.summary());
  dialog->setOkButtonText(tr("Rename"));
  connect(dialog, &QInputDialog::textValueSelected, this, [this, stash](const QString &text) { renameStash(stash, text); });
  dialog->open();
}

void RepoView::renameStash(const git::Commit &stash, const QString &message) {
  if (!stash.isValid()) return;
  QPointer<LogEntry> entry = addLogEntry(msg(stash), tr("Rename Stash"));
  if (mSelectiveStashBusy) {
    entry->addEntry(LogEntry::Error, tr("Wait for the current stash operation to finish.")); return;
  }
  mSelectiveStashBusy = true;
  entry->setBusy(true);
  const auto root = mRepo.workdir().path();
  const auto oid = stash.id().toString().toLatin1();
  auto watcher = new QFutureWatcher<git::SelectiveStashResult>(this);
  connect(watcher, &QFutureWatcher<git::SelectiveStashResult>::finished, this, [this, watcher, entry] {
    const auto result = watcher->result();
    watcher->deleteLater();
    mSelectiveStashBusy = false;
    if (entry) entry->setBusy(false);
    if (entry && !result.ok()) entry->addEntry(LogEntry::Error, result.error);
    if (result.changed) {
      emit mRepo.notifier()->referenceUpdated(mRepo.stashRef(), true);
      refresh(true);
      if (const auto references = mRefs->findChild<ReferenceView *>()) {
        const auto model = references->model();
        const auto matches = model->match(model->index(0, 0), ReferenceView::StashIdRole,
            QString::fromLatin1(result.stashId), 1, Qt::MatchFixedString | Qt::MatchRecursive);
        if (!matches.isEmpty()) references->setCurrentIndex(matches.first());
      }
    }
  });
  watcher->setFuture(QtConcurrent::run([root, oid, message] { return git::SelectiveStash::rename(root, oid, message); }));
}

void RepoView::applyStash(int index) {
  const auto stashes = mRepo.stashes();
  if (index >= 0 && index < stashes.size()) runStashAction(stashes[index], ApplyStash);
}

void RepoView::dropStash(int index) {
  const auto stashes = mRepo.stashes();
  if (index >= 0 && index < stashes.size()) promptToDropStash(stashes[index]);
}

void RepoView::popStash(int index) {
  const auto stashes = mRepo.stashes();
  if (index >= 0 && index < stashes.size()) runStashAction(stashes[index], PopStash);
}

void RepoView::promptToDropStash(const git::Commit &stash) {
  if (!stash.isValid()) return;
  auto dialog = new QMessageBox(QMessageBox::Warning, tr("Drop Stash"),
      tr("Permanently remove this stash?\n\n%1\n%2")
          .arg(stash.summary(), stash.shortId()),
      QMessageBox::Discard | QMessageBox::Cancel, this);
  dialog->setObjectName("DropStashConfirmation");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setTextFormat(Qt::PlainText);
  dialog->setDefaultButton(QMessageBox::Cancel);
  connect(dialog, &QMessageBox::finished, this, [this, stash](int result) {
    if (result == QMessageBox::Discard) runStashAction(stash, DropStash);
  });
  dialog->open();
}

bool RepoView::runStashAction(const git::Commit &stash, StashAction action) {
  if (!stash.isValid()) return false;
  const QString title = action == ApplyStash ? tr("Apply Stash")
      : action == PopStash ? tr("Pop Stash") : tr("Drop Stash");
  auto entry = addLogEntry(msg(stash), title);
  if (mSelectiveStashBusy) {
    entry->addEntry(LogEntry::Error, tr("Wait for the current stash operation to finish."));
    return false;
  }
  const auto stashes = mRepo.stashes();
  int index = -1;
  for (int i = 0; i < stashes.size(); ++i)
    if (stashes[i].id() == stash.id()) { index = i; break; }
  if (index < 0) {
    entry->addEntry(LogEntry::Error, tr("This stash no longer exists. Refresh the stash list."));
    refresh(true);
    return false;
  }
  const bool success = action == ApplyStash ? mRepo.applyStash(index)
      : action == PopStash ? mRepo.popStash(index) : mRepo.dropStash(index);
  if (!success) error(entry, title, stash.link());
  refresh(true);
  if (success && action != DropStash) {
    selectReference(mRepo.head());
    selectFirstCommit();
  }
  return success;
}

void RepoView::promptToAddTag(const git::Commit &commit) {
  TagDialog *dialog =
      new TagDialog(mRepo, commit.shortId(), mRepo.defaultRemote(), this);

  connect(dialog, &TagDialog::accepted, this, [this, commit, dialog] {
    bool force = dialog->force();
    QString name = dialog->name();
    QString msg = dialog->message();
    git::TagRef tag =
        mRepo.createTag(commit, name, msg, force, mDetails->overrideUser(),
                        mDetails->overrideEmail());

    git::Remote remote = dialog->remote();

    QString link = commit.link();
    QString text = tag.isValid() ? tr("%1 as %2").arg(link, tag.name()) : link;
    LogEntry *entry = addLogEntry(text, tr("Tag"));
    if (!tag.isValid())
      error(entry, tr("tag"), link);
    else if (remote.isValid())
      push(remote, tag);
  });

  dialog->open();
}

void RepoView::promptToDeleteTag(const git::Reference &ref) {
  DeleteTagDialog *dialog = new DeleteTagDialog(ref, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->open();
}

void RepoView::promptToAmend(const git::Commit &commit) {
  auto *d = new AmendDialog(commit.author(), commit.committer(),
                            commit.message(), this);
  d->setAttribute(Qt::WA_DeleteOnClose);
  connect(d, &QDialog::accepted, [this, d, commit]() {
    auto info = d->getInfo();

    git::Signature author = getSignature(info.authorInfo);
    git::Signature committer = getSignature(info.committerInfo);

    amend(commit, author, committer, info.commitMessage);
  });

  d->show();
}

void RepoView::amend(const git::Commit &commit, const git::Signature &author,
                     const git::Signature &committer,
                     const QString &commitMessage) {
  git::Reference head = mRepo.head();
  Q_ASSERT(head.isValid());

  QString title = tr("Amend");

  if (!mRepo.amend(commit, author, committer, commitMessage)) {
    error(addLogEntry(tr("Amending commit %1").arg(commit.link()), title),
          tr("amend"), head.name());
  } else {
    head = mRepo.head();
    Q_ASSERT(head.isValid());

    QString text =
        tr("%1 to %2", "update ref").arg(head.name(), head.target().link());
    addLogEntry(text, title);
  }
}

void RepoView::promptToReset() {
  if (auto existing = findChild<ResetDialog *>()) {
    existing->show(); existing->raise(); existing->activateWindow(); return;
  }
  if (mRepo.isBare() || mUndoLastCommitBusy || mSelectiveStashBusy || mWatcher)
    return;
  auto dialog = new ResetDialog(mRepo, this);
  const auto selected = commits();
  if (selected.size() == 1 && selected.first().isValid())
    dialog->setCommit(selected.first());
  connect(dialog, &ResetDialog::resetFinished, this, [this](const QString &error, bool attempted) {
    if (attempted) refresh(true);
    auto entry = addLogEntry(tr("Reset current branch"), tr("Reset"));
    if (!error.isEmpty()) entry->addEntry(LogEntry::Error, error);
  });
  dialog->show();
}

void RepoView::promptToReset(const git::Commit &commit, git_reset_t type) {
  git::Branch head = mRepo.head();
  if (!head.isValid()) {
    QString title = tr("Reset");
    LogEntry *entry = addLogEntry(tr("<i>no branch</i>"), title);
    entry->addEntry(LogEntry::Error, tr("You are not currently on a branch."));
    return;
  }

  QString id = commit.shortId();
  QString title = tr("Reset");
  switch (type) {
    case GIT_RESET_SOFT:
      title += " Soft";
      break;
    case GIT_RESET_MIXED:
      title += " Mixed";
      break;
    case GIT_RESET_HARD:
      title += " Hard";
      break;
  }
  title += "?";

  QString text =
      tr("Are you sure you want to reset '%1' to '%2'?").arg(head.name(), id);
  QMessageBox *dialog = new QMessageBox(QMessageBox::Warning, title, text,
                                        QMessageBox::Cancel, this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);

  QString info;
  if (head.target() != commit)
    info = tr("<p>Some commits may become unreachable "
              "from the current branch.</p>");

  // Add warnings about destructive changes and resetting past upstream.
  git::Branch upstream = head.upstream();
  if (type == GIT_RESET_HARD && isWorkingDirectoryDirty()) {
    info += tr("<p>Resetting will cause you to lose uncommitted changes. "
               "Untracked and ignored files will not be affected.</p>");
  } else if (upstream.isValid() && !head.difference(upstream)) {
    info +=
        tr("<p>Your branch appears to be up-to-date with its upstream branch. "
           "Resetting may cause your branch history to diverge from the "
           "remote branch history.</p>");
  }

  dialog->setInformativeText(info);

  QString buttonText = tr("Reset");
  QPushButton *accept = dialog->addButton(buttonText, QMessageBox::AcceptRole);
  connect(accept, &QPushButton::clicked, this,
          [this, commit, type] { reset(commit, type); });

  dialog->open();
}

void RepoView::reset(const git::Commit &commit, git_reset_t type,
                     const git::Commit &commitToAmend) {
  git::Reference head = mRepo.head();
  Q_ASSERT(head.isValid());

  QString title = commitToAmend ? tr("Amend") : tr("Reset");
  QString text = tr("%1 to %2").arg(head.name(), commit.link());
  LogEntry *entry = addLogEntry(text, title);

  if (!commit.reset(type, QStringList(), false))
    error(entry, commitToAmend ? tr("amend") : tr("reset"), head.name());

  updateSubmodules(mRepo.submodules(), true, false,
                   (type == GIT_RESET_HARD) ? true : false, entry,
                   type == git_reset_t::GIT_RESET_HARD);
  if (mRepo.submodules().isEmpty())
    refresh(type == git_reset_t::GIT_RESET_HARD);
}

void RepoView::resetSubmodules(const QList<git::Submodule> &submodules,
                               bool recursive, git_reset_t type,
                               LogEntry *parent) {
  if (mWatcher) {
    // Queue update. synchrone
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, submodules, recursive, type, parent] {
              resetSubmodules(submodules, recursive, type, parent);
            });

    return;
  }

  QList<git::Submodule> modules =
      !submodules.isEmpty() ? submodules : mRepo.submodules();
  if (modules.isEmpty())
    return;

  if (type == GIT_RESET_HARD) {
    // Start updating asynchronously.
    QList<SubmoduleInfo> infos = submoduleResetInfoList(mRepo, modules, parent);
    resetSubmodulesAsync(infos, recursive, type);
  }
}

/*!
 * \brief RepoView::resetSubmodulesAsync
 *
 * \param submodules
 * \param recursive
 * \param type
 * \param parent
 */
void RepoView::resetSubmodulesAsync(const QList<SubmoduleInfo> &submodules,
                                    bool recursive, git_reset_t type) {
  if (submodules.isEmpty()) {
    refresh(true);
    return;
  }

  // Remove first submodule from the list.
  QList<SubmoduleInfo> tail = submodules;
  SubmoduleInfo info = tail.takeFirst();
  git::Submodule submodule = info.submodule;
  LogEntry *entry = info.entry->addEntry(submodule.name(), tr("Reset"));

  mWatcher = new QFutureWatcher<git::Result>(this);
  connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
          [this, recursive, tail, type, info, entry] {
            entry->setBusy(false);

            git::Result result = mWatcher->result();
            if (mCallbacks->isCanceled()) {
              entry->addEntry(LogEntry::Entry, tr("Reset canceled."));
            } else if (!result) {
              QString name = info.submodule.name();
              error(entry, tr("update submodule"), name, result.errorString());
            } else {
              mCallbacks->storeDeferredCredentials();
            }

            mWatcher->deleteLater();
            mWatcher = nullptr;
            mCallbacks = nullptr;

            // Build list of submodules recursively.
            QList<SubmoduleInfo> prefix;
            if (recursive) {
              if (git::Repository repo = info.submodule.open()) {
                QList<git::Submodule> submodules = repo.submodules();
                if (!submodules.isEmpty())
                  prefix = submoduleResetInfoList(repo, submodules, entry);
              }
            }

            // Restart with smaller list.
            resetSubmodulesAsync(prefix + tail, recursive, type);
          });

  QString url = submodule.url();
  git::Repository repo = submodule.open();
  mCallbacks = new RemoteCallbacks(RemoteCallbacks::Receive, entry, url,
                                   QString(), mWatcher, repo);

  entry->setBusy(true);
  mWatcher->setFuture(QtConcurrent::run(&git::Submodule::update, submodule,
                                        mCallbacks, false, true));
}

/*!
 * \brief RepoView::submoduleResetInfoList
 * Return a list of Submodules which should be resetted
 * Additionally create the log message
 * \param repo
 * \param submodules
 * \param init
 * \param parent
 * \return
 */
QList<RepoView::SubmoduleInfo>
RepoView::submoduleResetInfoList(const git::Repository &repo,
                                 const QList<git::Submodule> &submodules,
                                 LogEntry *parent) {
  // Only reset modified submodules
  QList<git::Submodule> modules;
  for (const git::Submodule &submodule : submodules) {
    int status = repo.submoduleStatus(submodule.name());

    if (status & (GIT_SUBMODULE_STATUS_WD_MODIFIED |
                  GIT_SUBMODULE_STATUS_WD_WD_MODIFIED |
                  GIT_SUBMODULE_STATUS_WD_INDEX_MODIFIED))
      modules.append(submodule);
  }

  QString text =
      tr("%1 of %2 submodules").arg(modules.size()).arg(submodules.size());
  LogEntry *entry = addLogEntry(text, tr("Reset"), parent);

  if (modules.isEmpty())
    entry->addEntry(tr("Untouched"));

  QList<SubmoduleInfo> list;
  for (const git::Submodule &module : modules)
    list.append({module, repo, entry});
  return list;
}

void RepoView::updateSubmodules(const QList<git::Submodule> &submodules,
                                bool recursive, bool init, bool checkout_force,
                                LogEntry *parent, bool restoreSelection,
                                const std::function<void(bool)> &completed) {
  if (mWatcher) {
    // Queue update. synchrone
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, submodules, recursive, init, checkout_force, parent, restoreSelection, completed] {
              updateSubmodules(submodules, recursive, init, checkout_force,
                               parent, restoreSelection, completed);
            });

    return;
  }

  if (submodules.isEmpty()) {
    if (completed) completed(true);
    return;
  }

  // Start updating asynchronously.
  QList<SubmoduleInfo> infos =
      submoduleUpdateInfoList(mRepo, submodules, init, checkout_force, parent);
  updateSubmodulesAsync(infos, recursive, init, checkout_force,
                        restoreSelection, completed);
}

/*!
 * \brief RepoView::submoduleUpdateInfoList
 * Return a list of Submodules which should be updated
 * Additionally create the log message
 * \param repo
 * \param submodules
 * \param init
 * \param parent
 * \return
 */
QList<RepoView::SubmoduleInfo> RepoView::submoduleUpdateInfoList(
    const git::Repository &repo, const QList<git::Submodule> &submodules,
    bool init, bool checkout_force, LogEntry *parent) {
  // Gather list of submodules.
  QList<git::Submodule> modules;
  for (const git::Submodule &submodule : submodules) {
    // FIXME: Add hint to init the submodule?
    if (!init && !submodule.isInitialized())
      continue;

    if (!checkout_force &&
        submodule.workdirId() == submodule.headId()) // indexId == headId?
      continue;

    modules.append(submodule);
  }

  QString text =
      tr("%1 of %2 submodules").arg(modules.size()).arg(submodules.size());
  LogEntry *entry = addLogEntry(text, tr("Update"), parent);

  if (modules.isEmpty())
    entry->addEntry(tr("Already up-to-date."));

  QList<SubmoduleInfo> list;
  for (const git::Submodule &module : modules)
    list.append({module, repo, entry});
  return list;
}

void RepoView::updateSubmodulesAsync(const QList<SubmoduleInfo> &submodules,
                                     bool recursive, bool init,
                                     bool checkout_force,
                                     bool restoreSelection,
                                     const std::function<void(bool)> &completed,
                                     bool success) {
  if (submodules.isEmpty()) {
    refresh(restoreSelection);
    if (completed) completed(success);
    return;
  }

  // Remove first submodule from the list.
  QList<SubmoduleInfo> tail = submodules;
  SubmoduleInfo info = tail.takeFirst();
  git::Submodule submodule = info.submodule;
  LogEntry *entry = info.entry->addEntry(submodule.name(), tr("Update"));

  mWatcher = new QFutureWatcher<git::Result>(this);
  connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
          [this, init, recursive, checkout_force, tail, info, entry,
           restoreSelection, completed, success] {
            entry->setBusy(false);

            git::Result result = mWatcher->result();
            const bool canceled = mCallbacks->isCanceled();
            const bool succeeded = bool(result) && !canceled;
            if (mCallbacks->isCanceled()) {
              entry->addEntry(LogEntry::Entry, tr("Fetch canceled."));
            } else if (!result) {
              QString name = info.submodule.name();
              error(entry, tr("update submodule"), name, result.errorString());
            } else {
              mCallbacks->storeDeferredCredentials();
            }

            mWatcher->deleteLater();
            mWatcher = nullptr;
            mCallbacks = nullptr;
            emit remoteOperationFinished("submodule", succeeded);
            if (canceled) {
              refresh(restoreSelection);
              if (completed) completed(false);
              return;
            }

            // Build list of submodules recursively.
            QList<SubmoduleInfo> prefix;
            if (recursive) {
              if (git::Repository repo = info.submodule.open()) {
                QList<git::Submodule> submodules = repo.submodules();
                if (!submodules.isEmpty())
                  prefix = submoduleUpdateInfoList(repo, submodules, init,
                                                   checkout_force, entry);
              }
            }

            // Restart with smaller list.
            updateSubmodulesAsync(prefix + tail, recursive, init,
                                  checkout_force, restoreSelection, completed, success && succeeded);
          });

  QString url = submodule.url();
  git::Repository repo = submodule.open();
  mCallbacks = new RemoteCallbacks(RemoteCallbacks::Receive, entry, url,
                                   QString(), mWatcher, repo);

  entry->setBusy(true);
  mWatcher->setFuture(QtConcurrent::run(&git::Submodule::update, submodule,
                                        mCallbacks, init, checkout_force));
}

bool RepoView::openSubmodule(const git::Submodule &submodule) {
  if (!submodule.isValid())
    return false;

  git::Repository repo = submodule.open();
  if (!repo.isValid()) {
    // Warn about trying to open a submodule that hasn't been inited.
    QString title = tr("Invalid Submodule Repository");
    QString text =
        tr("The submodule '%1' doesn't have a valid repository. You may need "
           "to init and/or update the submodule to check out a repository.");
    QMessageBox::warning(nullptr, title, text.arg(submodule.name()));
    return false;
  }

  if (Settings::instance()->value(Setting::Id::OpenSubmodulesInTabs).toBool())
    return static_cast<MainWindow *>(window())->addTab(repo);

  return MainWindow::open(repo);
}

ConfigDialog *RepoView::configureSettings(ConfigDialog::Index index) {
  ConfigDialog *dialog = new ConfigDialog(this, index);
  dialog->open();
  return dialog;
}

void RepoView::openTerminal() {
  QString terminalCmd =
      Settings::instance()->value(Setting::Id::TerminalCommand).toString();

  if (terminalCmd.isEmpty()) {
#if defined(Q_OS_WIN)
    static QString detectedTerminal = nullptr;

    if (detectedTerminal.isNull()) {
      detectedTerminal = "";

      QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
      QString programFilesDir = env.value("PROGRAMFILES");
      QString programFiles32Dir = env.value("PROGRAMFILES(x86)");

      QStringList candidates;

      candidates.append("git-bash");
      if (!programFilesDir.isEmpty())
        candidates.append(programFilesDir + "/Git/git-bash.exe");
      if (!programFiles32Dir.isEmpty())
        candidates.append(programFiles32Dir + "/Git/git-bash.exe");
      if (!programFilesDir.isEmpty())
        candidates.append(programFilesDir + "/Git/bin/bash.exe");
      if (!programFiles32Dir.isEmpty())
        candidates.append(programFiles32Dir + "/Git/bin/bash.exe");
      candidates.append("cmd");

      for (QString candidate : candidates) {
        QString exePath;

        if (QDir::isAbsolutePath(candidate)) {
          if (QFile::exists(candidate))
            exePath = candidate;

        } else {
          exePath = QStandardPaths::findExecutable(candidate);
        }

        if (!exePath.isEmpty()) {
          detectedTerminal =
              '"' + QDir::toNativeSeparators(exePath.replace("\"", "\"\"")) +
              '"';
          break;
        }
      }
    }

    terminalCmd = detectedTerminal;

#elif defined(Q_OS_MACOS)
    static QString detectedTerminal = nullptr;
    static const char *candidates[] = {"com.googlecode.iterm2",
                                       "com.apple.Terminal", nullptr};

    if (detectedTerminal.isNull()) {
      detectedTerminal = "";

      for (const char **candidate = candidates; *candidate; ++candidate) {
        int res = QProcess::execute(
            "osascript", {"-e", QString("tell application \"Finder\" to get "
                                        "application file id \"%1\"")
                                    .arg(*candidate)});

        if (res == 0) {
          detectedTerminal = QString("open -b %1").arg(*candidate) + " .";
          break;
        }
      }
    }

    terminalCmd = detectedTerminal;

#elif defined(Q_OS_UNIX)
    static QString detectedTerminal = nullptr;
    static const QStringList candidates = {
        "x-terminal-emulator", "xdg-terminal", "i3-sensible-terminal",
        "gnome-terminal",      "konsole",      "xterm",
    };

    if (detectedTerminal.isNull()) {
      detectedTerminal = "";

      for (auto candidate : candidates) {
#if defined(FLATPAK)
        // There is no graphical terminal in the flatpak environment. Use the
        // host terminal
        QProcess process;
        process.start("flatpak-spawn", {"--host", "which", candidate});
        process.waitForFinished(-1); // will wait forever until finished
        if (!process.readAllStandardOutput().isEmpty()) {
          detectedTerminal = candidate;
          break;
        }
#else
        QString exePath = QStandardPaths::findExecutable(candidate);
        if (!exePath.isEmpty()) {
          detectedTerminal =
              '"' + exePath.replace("\\", "\\\\").replace("\"", "\\\"") + '"';
          break;
        }
#endif
      }
    }

    terminalCmd = detectedTerminal;
#endif
  }

  if (terminalCmd.isEmpty()) {
    auto messagebox = new QMessageBox(this);
    messagebox->setWindowTitle(tr("No terminal executable found"));
    messagebox->setText(tr("No terminal executable was found. Please configure "
                           "a terminal in the configuration."));
    messagebox->setStandardButtons(QMessageBox::Ok);
    messagebox->addButton(tr("Open Configuration"), QMessageBox::ApplyRole);
    messagebox->setAttribute(Qt::WA_DeleteOnClose);

    connect(
        messagebox, &QMessageBox::buttonClicked, this,
        [=](QAbstractButton *button) {
          if (messagebox->buttonRole(button) == QMessageBox::ApplyRole) {
            SettingsDialog::openSharedInstance();
          }
        },
        Qt::QueuedConnection);
    messagebox->open();
    return;
  }

  QString repoPath = QDir::toNativeSeparators(mRepo.workdir().absolutePath());
  if (terminalCmd.contains("%1")) {
    terminalCmd = terminalCmd.arg(repoPath);
  }

#if defined(Q_OS_WIN)
  // No direct method of QProcess can take a raw command line and a working
  // directory So we call CreateProcessW() directly

  std::unique_ptr<wchar_t[]> cmdBuffer(new wchar_t[terminalCmd.length() + 1]);
  int len = terminalCmd.toWCharArray(cmdBuffer.get());
  cmdBuffer[len] = L'\0';

  STARTUPINFOW startupInfo;
  PROCESS_INFORMATION processInfo;

  ZeroMemory(&startupInfo, sizeof(STARTUPINFOW));
  ZeroMemory(&processInfo, sizeof(PROCESS_INFORMATION));

  bool success = CreateProcessW(
      nullptr, cmdBuffer.get(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE,
      nullptr,
      (LPCWSTR)QDir::toNativeSeparators(mRepo.workdir().absolutePath()).utf16(),
      &startupInfo, &processInfo);

  if (!success)
    return;

  CloseHandle(processInfo.hProcess);
  CloseHandle(processInfo.hThread);

#elif defined(Q_OS_UNIX)

  QProcess child;
#if defined(FLATPAK)
  child.setProgram("flatpak-spawn");
  child.setArguments(QStringList() << "--host" << terminalCmd);
#else
  child.setProgram("sh");
  child.setArguments(QStringList() << "-c" << terminalCmd);
#endif
  child.setWorkingDirectory(mRepo.workdir().absolutePath());
  Debug("Execute Terminal: Arguments: " << child.arguments());
  child.startDetached();
#endif
}

void RepoView::openFileManager() {
  ShowTool::openFileManager(mRepo.workdir().absolutePath());
}

void RepoView::openBisect() {
  if (mRepo.isBare()) return;
  for (auto existing : findChildren<BisectDialog *>()) {
    if (existing->isVisible()) { existing->raise(); existing->activateWindow(); return; }
  }
  auto dialog = new BisectDialog(mRepo, this);
  mTrackedWindows.append(dialog);
  connect(dialog, &QObject::destroyed, this, [this, dialog] { mTrackedWindows.removeAll(dialog); });
  connect(dialog, &BisectDialog::repositoryChanged, this, [this] { refresh(true); });
  dialog->show();
}

bool RepoView::hasSubtreeIntegrationPending() const {
  return QFileInfo::exists(mRepo.dir().filePath("git-manager-subtree-pending.json"));
}

void RepoView::openSubtree(git::SubtreeWorkflow::Action action,
    const git::SubtreeWorkflow::Record &record) {
  if (mRepo.isBare()) return;
  auto selected = record;
  if (selected.prefix.isEmpty()) selected = mRefs->currentSubtree();
  for (auto existing : findChildren<SubtreeDialog *>()) {
    if (!existing->isVisible()) continue;
    if (existing->property("subtreeAction").toInt() == int(action) &&
        existing->property("subtreePrefix").toString() == selected.prefix) {
      existing->raise(); existing->activateWindow(); return;
    }
    if (!existing->close()) return;
  }
  auto dialog = new SubtreeDialog(mRepo, action, selected, this);
  dialog->setProperty("subtreeAction", int(action));
  dialog->setProperty("subtreePrefix", selected.prefix);
  mTrackedWindows.append(dialog);
  connect(dialog, &QObject::destroyed, this, [this, dialog] { mTrackedWindows.removeAll(dialog); });
  connect(dialog, &SubtreeDialog::repositoryChanged, this, [this] { refresh(true); });
  dialog->show();
}

InteractiveRebaseDialog *RepoView::openInteractiveRebase(const QString &oldest,
    const QString &preset, const QStringList &requestedCommits) {
  if (mRepo.isBare()) return nullptr;
  for (auto existing : findChildren<InteractiveRebaseDialog *>()) {
    if (existing->isVisible()) { existing->raise(); existing->activateWindow(); return existing; }
  }
  QString target = oldest;
  QStringList selectedIds = requestedCommits;
  if (!preset.isEmpty() && selectedIds.isEmpty())
    for (const auto &commit : commits()) selectedIds << commit.id().toString();
  if (target.isEmpty() && !selectedIds.isEmpty()) {
    target = selectedIds.last();
    if (selectedIds.size() > 1 && selectedIds.size() <= 500) {
      const QSet<QString> selected(selectedIds.begin(), selectedIds.end());
      QStringList oldestCandidates;
      for (const auto &id : selectedIds) {
        const auto commit = mRepo.lookupCommit(id);
        if (!commit.isValid()) continue;
        bool hasSelectedParent = false;
        for (const auto &parent : commit.parents())
          hasSelectedParent |= selected.contains(parent.id().toString());
        if (!hasSelectedParent) oldestCandidates << id;
      }
      if (oldestCandidates.size() == 1) target = oldestCandidates.first();
    }
  }
  if (target.isEmpty()) {
    const auto selected = commits();
    if (selected.size() == 1 && selected.first().isValid()) target = selected.first().id().toString();
    else if (mRepo.head().isValid()) target = mRepo.head().target().id().toString();
  }
  auto dialog = new InteractiveRebaseDialog(mRepo, target, this);
  if (!preset.isEmpty()) dialog->prepareAction(preset, selectedIds);
  mTrackedWindows.append(dialog);
  connect(dialog, &QObject::destroyed, this, [this, dialog] { mTrackedWindows.removeAll(dialog); });
  connect(dialog, &InteractiveRebaseDialog::repositoryChanged, this, [this] { refresh(true); });
  dialog->show();
  return dialog;
}

void RepoView::ignore(const QString &name) {
  QFile file(mRepo.workdir().filePath(".gitignore"));
  if (!file.open(QFile::Append | QFile::Text))
    return;

  QTextStream(&file) << name << "\n";
  file.close();

  refresh(true);
}

EditorWindow *RepoView::newEditor() {
  EditorWindow *editor = new EditorWindow(repo(), window());
  editor->show();
  return editor;
}

bool RepoView::edit(const QString &path, int line) {
  return openSubmodule(mRepo.lookupSubmodule(path)) || openEditor(path, line);
}

EditorWindow *RepoView::openEditor(const QString &path, int line,
                                   const git::Blob &blob,
                                   const git::Commit &commit) {
  EditorWindow *window = EditorWindow::open(path, blob, commit, mRepo);
  if (!window)
    return nullptr;

  // Scroll line into view.
  BlameEditor *widget = window->widget();
  if (line >= 0) {
    TextEditor *editor = widget->editor();
    editor->ensureVisibleEnforcePolicy(line - 1);
    editor->gotoLine(line - 1);
  }

  connect(widget, &BlameEditor::linkActivated, this, &RepoView::visitLink);
  connect(widget, &BlameEditor::saved, this, [this] {
    // Notify window that the head branch is changed.
    emit mRepo.notifier()->referenceUpdated(mRepo.head());
  });

  // Track this window.
  mTrackedWindows.append(window);
  connect(window, &QObject::destroyed, this,
          [this, window] { mTrackedWindows.removeAll(window); });

  return window;
}

void RepoView::refresh() { refresh(true); }

void RepoView::refresh(bool restoreSelection) {
  updateRecoveryBar();
  // Fake head update.
  auto dtw = findChild<DoubleTreeWidget *>();
  if (dtw) {
    dtw->setDiffCounter();
  }
  if (mRepo.head().isValid()) {
    DebugRefresh("Head name: " << mRepo.head().name());
  } else {
    DebugRefresh("Head invalid");
  }
  DebugRefresh("time: " << QDateTime::currentDateTime()
                        << " Set diff counter: " << counter);
  emit mRepo.notifier()->referenceUpdated(mRepo.head(), restoreSelection);
}

void RepoView::updateRecoveryBar() {
  if (!mRecoveryBar) return;
  const auto flow = git::GitFlow(mRepo.workdir().path()).recovery();
  const bool nativeRebase = nativeInteractiveRebaseActive();
  const bool subtree = hasSubtreeIntegrationPending();
  const int state = mRepo.state();
  const bool active = flow.active || !flow.error.isEmpty() || nativeRebase || subtree || state != GIT_REPOSITORY_STATE_NONE;
  mRecoveryBar->setVisible(active);
  if (!active) return;
  auto index = mRepo.index();
  const bool ready = index.reload() && !index.hasConflicts();
  const QString owner = flow.active ? tr("Git Flow %1").arg(flow.action)
      : nativeRebase || rebaseOngoing() ? tr("Rebase") : subtree ? tr("Subtree integration")
      : state == GIT_REPOSITORY_STATE_MERGE ? tr("Merge")
      : state == GIT_REPOSITORY_STATE_CHERRYPICK || state == GIT_REPOSITORY_STATE_CHERRYPICK_SEQUENCE ? tr("Cherry-pick")
      : state == GIT_REPOSITORY_STATE_REVERT || state == GIT_REPOSITORY_STATE_REVERT_SEQUENCE ? tr("Revert") : tr("Git operation");
  mRecoveryLabel->setText(!flow.error.isEmpty() ? flow.error : ready
      ? tr("%1 is in progress. Conflicts are resolved; continue to finish the operation.").arg(owner)
      : tr("%1 is in progress. Resolve and stage all conflicts before continuing.").arg(owner));
  const bool supported = flow.active || nativeRebase || subtree || rebaseOngoing() ||
      state == GIT_REPOSITORY_STATE_MERGE || state == GIT_REPOSITORY_STATE_CHERRYPICK ||
      state == GIT_REPOSITORY_STATE_REVERT || state == GIT_REPOSITORY_STATE_CHERRYPICK_SEQUENCE || state == GIT_REPOSITORY_STATE_REVERT_SEQUENCE;
  mRecoveryContinue->setEnabled(ready && supported && flow.error.isEmpty() && !mSubtreeAbortWatcher);
  mRecoveryAbort->setEnabled(supported && flow.error.isEmpty() && !mSubtreeAbortWatcher);
}

void RepoView::recoverOperation(bool abort) {
  updateRecoveryBar();
  if (!(abort ? mRecoveryAbort : mRecoveryContinue)->isEnabled()) return;
  const auto flow = git::GitFlow(mRepo.workdir().path()).recovery();
  if (flow.active) {
    GitFlowDialog *dialog = nullptr;
    for (auto existing : findChildren<GitFlowDialog *>()) { dialog = existing; break; }
    if (!dialog) dialog = new GitFlowDialog(this);
    dialog->selectRecovery(); dialog->show(); dialog->raise(); dialog->activateWindow();
    // The owner keeps its confirmation and recovery validation in one place.
    if (auto button = dialog->findChild<QPushButton *>(abort ? "AbortGitFlow" : "ContinueGitFlow")) button->click();
    return;
  }
  if (rebaseOngoing()) {
    if (abort) abortRebase(); else continueRebase();
  } else if (abort) {
    if (QMessageBox::question(this, tr("Abort operation?"),
        tr("Cancel the unfinished operation and restore its original files?")) == QMessageBox::Yes) mergeAbort();
  } else {
    focusPanel(CommitPanel);
  }
}

void RepoView::setPathspec(const QString &path) {
  mPathspec->setPathspec(path);
}

void RepoView::clearSubtreePathFilter() {
  if (mSubtreePathFilter.isEmpty()) return;
  if (mPathspec->pathspec() == mSubtreePathFilter) setPathspec(mBeforeSubtreePathspec);
  mSubtreePathFilter.clear();
  mBeforeSubtreePathspec.clear();
}

git::Commit RepoView::nextRevision(const QString &path) const {
  QList<git::Commit> commits = mCommits->selectedCommits();
  if (commits.isEmpty())
    return git::Commit();

  git::Reference ref = mRefs->currentReference();
  git::RevWalk walker =
      ref.walker(GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME | GIT_SORT_REVERSE);
  walker.hide(commits.first());
  return walker.next(path);
}

git::Commit RepoView::previousRevision(const QString &path) const {
  // Special case: Working tree to commit
  QList<git::Commit> commits = mCommits->selectedCommits();
  if (commits.isEmpty()) {
    git::Reference ref = mRefs->currentReference();
    if (!ref.isValid())
      return git::Commit();

    git::RevWalk walker = ref.walker(GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
    return walker.next(path);
  }

  git::Commit commit = commits.last();
  git::RevWalk walker = commit.walker(GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
  walker.next();
  return walker.next(path);
}

void RepoView::selectCommit(const git::Commit &commit, const QString &file) {
  mCommits->selectRange(commit.id().toString(), file, true);
}

RepoView *RepoView::parentView(const QWidget *widget) {
  if (auto owner = qobject_cast<RepoView *>(widget->property("repositoryView").value<QObject *>()))
    return owner;
  QWidget *parent = widget->parentWidget();
  if (!parent)
    return nullptr;

  if (RepoView *view = qobject_cast<RepoView *>(parent))
    return view;

  return parentView(parent);
}

void RepoView::showEvent(QShowEvent *event) {
  QSplitter::showEvent(event);

  if (mShown)
    return;

  // Start background tasks after showing for the first time.
  mShown = true;
  startIndexing();
  startFetchTimer();
}

void RepoView::closeEvent(QCloseEvent *event) {
  // Try to close tracked windows. Iterate over a copy since closing a
  // window may synchronously remove it from mTrackedWindows.
  const QList<QWidget *> trackedWindows = mTrackedWindows;
  for (QWidget *window : trackedWindows) {
    if (!window->close()) {
      event->ignore();
      return;
    }
  }

  cancelBackgroundTasks();
  // Inactive tabs must not overwrite the active perspective's saved geometry.
  auto main = qobject_cast<MainWindow *>(window());
  if (!main || main->currentView() == this) saveWorkspaceState();
  QSplitter::closeEvent(event);
}

ToolBar *RepoView::toolBar() const {
  return static_cast<MainWindow *>(window())->toolBar();
}

CommitList *RepoView::commitList() const { return mCommits; }

void RepoView::notifyReferenceUpdated(const QString &name) {
  emit mRepo.notifier()->referenceUpdated(mRepo.lookupRef(name));
}

void RepoView::startLogTimer() {
  // Don't start the timer if the log is already visible and the
  // timer isn't running. The log was opened manually by the user.
  if (isLogVisible() && !mLogTimer.isActive())
    return;

  setLogVisible(true);

  // Check the hide setting.
  if (!Settings::instance()->value(Setting::Id::HideLogAutomatically).toBool())
    return;

  resumeLogTimer();
}

bool RepoView::suspendLogTimer() {
  bool active = mLogTimer.isActive();
  mLogTimer.stop();
  return active;
}

void RepoView::resumeLogTimer(bool suspended) {
  if (suspended)
    mLogTimer.start(2000);
}

bool RepoView::checkForConflicts(LogEntry *parent, const QString &action) {
  DebugRefresh("Has conflicts: " << mRepo.index().hasConflicts());
  // Check for conflicts.
  if (!mRepo.index().hasConflicts())
    return false;

  QString error = tr("There was a merge conflict.");
  LogEntry *entry = parent->addEntry(LogEntry::Error, error);

  QString help = tr("Resolve conflicts, then commit to conclude "
                    "the %1. See <a href='expand'>details</a>.");
  QString conflicts = tr("Resolve conflicts in each conflicted (!) file in "
                         "one of the following ways:");
  QString hint1 = tr("1. Click the 'Ours' or 'Theirs' button to choose the "
                     "correct change. Then click the 'Save' button to apply.");
  QString hint2 = tr("2. Edit the file in the editor to make a different "
                     "change. Remember to remove conflict markers.");
  QString mark = tr("After all conflicts in the file are resolved, "
                    "click the check box to mark it as resolved.");
  QString commit = tr("After all conflicted files are staged, "
                      "commit to conclude the %1.");
  LogEntry *details = entry->addEntry(LogEntry::Hint, help.arg(action));
  LogEntry *resolve = details->addEntry(LogEntry::Entry, conflicts);
  resolve->addEntry(LogEntry::Entry, hint1);
  resolve->addEntry(LogEntry::Entry, hint2);
  details->addEntry(LogEntry::Entry, mark);
  details->addEntry(LogEntry::Entry, commit.arg(action));
  mLogView->setEntryExpanded(details, false);

  if (action != tr("squash")) {
    QString abort = tr("You can <a href='action:abort'>abort</a> the %1 "
                       "to return the repository to its previous state.");
    entry->addEntry(LogEntry::Hint, abort.arg(action));
  }

  refresh(false);
  return true;
}

git::Signature RepoView::getSignature(const ContributorInfo &info) {
  if (info.commitDateType != ContributorInfo::SelectedDateTimeType::Current)
    return mRepo.signature(info.name, info.email, info.commitDate);

  return mRepo.signature(info.name, info.email);
}

#include "RepoView.moc"
