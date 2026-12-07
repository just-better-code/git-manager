//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef REPOVIEW_H
#define REPOVIEW_H

#include "dialogs/ConfigDialog.h"
#include "git/AnnotatedCommit.h"
#include "git/Blob.h"
#include "git/Branch.h"
#include "git/Commit.h"
#include "git/Reference.h"
#include "git/Remote.h"
#include "git/Repository.h"
#include "git/SubtreeWorkflow.h"
#include "git/Submodule.h"
#include "git/Rebase.h"
#include "host/Account.h"
#include <QFuture>
#include <QFutureWatcher>
#include <QProcess>
#include <QPointer>
#include <QSplitter>
#include <QTimer>
#include <QJsonObject>
#include <functional>

class CommitList;
class DetailView;
class InteractiveRebaseDialog;
class NativeReplayDialog;
class HistoricalChangesDialog;
class EditorWindow;
class History;
class Index;
class Location;
class LogEntry;
class LogView;
class MainWindow;
class PathspecWidget;
class ReferenceWidget;
class RemoteCallbacks;
class ToolBar;
class QLabel;
class QPushButton;
class QMessageBox;
struct ContributorInfo;

namespace git {
class Result;
struct SelectiveStashSnapshot;
struct StashApplySnapshot;
struct CommitScopeReview;
}

class RepoView : public QSplitter {
  Q_OBJECT

public:
  enum MergeFlag {
    Default = 0x0,
    Merge = 0x1,
    Rebase = 0x2,
    FastForward = 0x4,   // equivalent to --ff-only
    NoFastForward = 0x8, // equivalent to --no-ff
    NoCommit = 0x10,     // equivalent to --no-commit
    Squash = 0x20,
    NoAutoPush = 0x40,
    UseDefaultMergeMessage = 0x80
  };

  Q_DECLARE_FLAGS(MergeFlags, MergeFlag);

  RepoView(const git::Repository &repo, MainWindow *parent);
  virtual ~RepoView();

  // clean
  void clean(const QStringList &untracked);

  // Select head reference in ref list.
  void selectHead();
  void selectFirstCommit();

  git::Repository repo() const { return mRepo; }
  History *history() const { return mHistory; }
  Index *index() const { return mIndex; }
  QWidget *navigationWidget() const { return mNavigation; }
  enum WorkspaceLayout { WorkingTreeLayout, HistoryLayout };
  void setWorkspaceLayout(WorkspaceLayout layout);
  WorkspaceLayout workspaceLayout() const { return mWorkspaceLayout; }
  enum WorkspacePanel { BranchesPanel, FilesPanel, ChangesPanel, JournalPanel,
                        CommitPanel, OutputPanel };
  QWidget *panelWidget(WorkspacePanel panel) const;
  void focusPanel(WorkspacePanel panel);
  void resetWorkspaceLayout();
  void navigateChange(bool previous = false);
  void stageSelection(bool staged);
  void discardSelection();
  void promptToDiscardFiles(const QStringList &paths);
  bool isDiscardSelectionEnabled() const;
  void openIndexEditor(const QString &path = QString());
  void trackDiffWindow(QWidget *window);
  void undoLastCommit();
  bool hasPendingPullStash() const;
  void restorePullStash();
  bool commitSelected(const git::CommitScopeReview &review, const QString &message, bool pushAfter = false, bool force = false);

  Repository *remoteRepo();

  // LFS
  void lfsInitialize();
  void lfsDeinitialize();
  bool lfsSetLocked(const QStringList &paths, bool locked);

  // commit
  void commit(bool force = false);
  bool isCommitEnabled() const;

  // stage / unstage
  void stage();
  bool isStageEnabled() const;
  void unstage();
  bool isUnstageEnabled() const;

  // workdir
  bool isWorkingDirectoryDirty() const;
  bool canStashChanges() const;

  // Whether a status check and/or walker/row rebuild is currently in
  // flight for the commit list.
  bool isLoading() const;

  // current reference
  git::Reference reference() const;
  void selectReference(const git::Reference &ref);

  // current selection
  QList<git::Commit> commits() const;
  git::Diff diff() const;
  git::Diff workingTreeDiff() const;

  // background tasks
  void cancelRemoteTransfer();
  void cancelBackgroundTasks();

  // links
  void visitLink(const QString &link);

  // history location
  Location location() const;
  void setLocation(const Location &location);

  // history
  void find();
  void findNext();
  void findPrevious();

  // search index
  void startIndexing();
  void cancelIndexing();

  // log window
  bool isLogVisible() const;
  void setLogVisible(bool visible);

  /*!
   * \brief addLogEntry
   * \param text The text which is shown after the title
   * \param title The text which is shown in bold
   * \param parent
   * \return
   */
  LogEntry *addLogEntry(const QString &text, const QString &title,
                        LogEntry *parent = nullptr);

  /*!
   * \brief error
   * \param parent
   * \param action The Action text
   * \param name
   * \param defaultError
   *
   * Example:
   * Unable to Action 'Name' - the path
   * \return
   */
  LogEntry *error(LogEntry *parent, const QString &action,
                  const QString &name = QString(),
                  const QString &defaultError = QString(),
                  bool showDialog = true);
  LogEntry *operationError(LogEntry *parent, const QString &action,
                           const QString &reason, const QString &name = QString(),
                           bool showDialog = true,
                           const std::function<void(QMessageBox *)> &configure = {});

  // automatic fetch
  void startFetchTimer();

  // fetch
  void fetchAll();
  QFuture<git::Result> fetch(const git::Remote &remote = git::Remote(),
                             bool tags = false, bool interactive = true,
                             LogEntry *parent = nullptr,
                             QStringList *submodules = nullptr);
  QFuture<git::Result> fetch(const git::Remote &remote, bool tags,
                             bool interactive, LogEntry *parent,
                             QStringList *submodules, bool prune, int depth = 0,
                             const QStringList &refspecs = {}, const QStringList &remember = {},
                             bool automatic = false);
  void promptToFetchMore();
  void promptToSetDepth();
  void queryRemoteHeads(const git::Remote &remote,
      const std::function<void(git::Result, QList<git::Remote::Head>)> &completed);
  void promptToRecoverStaging();
  void synchronize(bool pushFirst);

  // pull
  void pull(MergeFlags flags = Default,
            const git::Remote &remote = git::Remote(), bool tags = false,
            bool prune = false, const std::function<void()> &completed = {});
  void merge(MergeFlags flags, const git::Reference &ref = git::Reference(),
             const git::AnnotatedCommit &commit = git::AnnotatedCommit(),
             LogEntry *parent = nullptr,
             const std::function<void()> &callback = std::function<void()>());

  // fast-forward
  void
  fastForward(const git::Reference &ref, const git::AnnotatedCommit &upstream,
              LogEntry *parent,
              const std::function<void()> &callback = std::function<void()>());

  // merge
  void merge(MergeFlags flags, const git::AnnotatedCommit &upstream,
             LogEntry *parent,
             const std::function<void()> &callback = std::function<void()>());
  void mergeAbort(LogEntry *parent = nullptr);

  // rebase
  void rebase(const git::AnnotatedCommit &upstream, LogEntry *parent,
               const std::function<void()> &completed = {});

  // Aborting the current ongoing rebase
  void abortRebase();

  // Continuouing the current ongoing rebase
  void continueRebase();
  void stepRebase();
  bool nativeInteractiveRebaseActive() const;
  bool rebaseOngoing() const;
  InteractiveRebaseDialog *openInteractiveRebase(const QString &oldest = {},
      const QString &preset = {}, const QStringList &commits = {});
  void openBisect();
  void openSubtree(git::SubtreeWorkflow::Action action,
      const git::SubtreeWorkflow::Record &record = {});
  bool hasSubtreeIntegrationPending() const;

  // squash
  void squash(const git::AnnotatedCommit &upstream, LogEntry *parent);

  // revert
  void revert(const git::Commit &commit);
  void revert(const QList<git::Commit> &commits);

  // cherry-pick
  void cherryPick(const git::Commit &commit);
  void cherryPick(const QList<git::Commit> &commits);
  bool nativeReplayActive() const;
  bool historicalChangesActive() const;
  bool routeNativeReplayOwner(const QString &operation);
  bool isCommitJobRunning() const { return !mCommitJob.isNull(); }
  bool isRepositoryOperationRunning() const;
  NativeReplayDialog *openNativeReplay(bool reverting = false, const QStringList &ids = {});
  HistoricalChangesDialog *openHistoricalChanges(const QString &source = {}, const QStringList &paths = {});

  // push
  void promptToForcePush(const git::Remote &remote = git::Remote(),
                         const git::Reference &src = git::Reference(),
                         const QString &destination = QString());

  void push(const git::Remote &remote = git::Remote(),
            const git::Reference &src = git::Reference(),
            const QString &dst = QString(), bool setUpstream = false,
            bool force = false, bool tags = false,
            const std::function<void(bool)> &completed = {},
            const git::Id &lease = git::Id());

  // commit
  bool commit(const git::Signature &author, const git::Signature &commiter,
              const QString &message,
              const git::AnnotatedCommit &upstream = git::AnnotatedCommit(),
              LogEntry *parent = nullptr, bool force = false,
              bool fakeSignature = false, bool pushAfter = false,
              const std::function<void()> &completed = {});
  bool commit(const QString &message,
              const git::AnnotatedCommit &upstream = git::AnnotatedCommit(),
              LogEntry *parent = nullptr, bool force = false,
              bool pushAfter = false, const std::function<void()> &completed = {});
  void amendCommit();
  bool amendHead(const git::Reference &expectedHead, const QString &message,
                 bool pushAfter = false);

  // checkout
  void promptToCheckout();
  void checkout(const git::Commit &commit, const QStringList &paths);
  void checkout(const git::Reference &ref, bool detach = false);
  void checkout(const git::Commit &commit,
                const git::Reference &ref = git::Reference(),
                bool detach = true);

  // branches
  void promptToCreateBranch(const git::Commit &commit = git::Commit());
  git::Branch createBranch(const QString &name, const git::Commit &target,
                           const git::Branch &upstream = git::Branch(),
                           bool checkout = false, bool force = false);
  void promptToDeleteBranch(const git::Reference &ref);
  void promptToRenameBranch(const git::Branch &branch);

  // stash
  void promptToStash();
  void promptToStashSelection(const QStringList &paths);
  void stashSelection(const QStringList &paths, const QString &message = QString());
  void promptToRenameStash(const git::Commit &stash);
  void promptToRenameCurrentStash();
  git::Commit selectedStash() const;
  void renameStash(const git::Commit &stash, const QString &message);
  void stash(const QString &message = QString());
  void applyStash(int index = 0);
  void dropStash(int index = 0);
  void popStash(int index = 0);
  enum StashAction { ApplyStash, PopStash, DropStash };
  bool runStashAction(const git::Commit &stash, StashAction action);
  void promptToDropStash(const git::Commit &stash);

  // tag
  void promptToAddTag(const git::Commit &commit);
  void promptToDeleteTag(const git::Reference &ref);

  void promptToAmend(const git::Commit &commit);
  void amend(const git::Commit &commit, const git::Signature &author,
             const git::Signature &committer, const QString &commitMessage);

  // reset
  void promptToReset();
  void promptToReset(const git::Commit &commit, git_reset_t type);
  void reset(const git::Commit &commit, git_reset_t type,
             const git::Commit &commitToAmend = git::Commit());

  // submodule
  void resetSubmodules(const QList<git::Submodule> &submodules, bool recursive,
                       git_reset_t type, LogEntry *parent);
  void updateSubmodules(
      const QList<git::Submodule> &submodules = QList<git::Submodule>(),
      bool recursive = true, bool init = false, bool checkout_force = false,
      LogEntry *parent = nullptr, bool restoreSelection = true,
      const std::function<void(bool)> &completed = {});
  bool openSubmodule(const git::Submodule &submodule);

  // config
  void manageWorktrees();
  void recoverCommits();
  bool openRecoveredCommit(const QString &oid);
  ConfigDialog *
  configureSettings(ConfigDialog::Index index = ConfigDialog::General);

  // terminal
  void openTerminal();
  // file manager
  void openFileManager();

  // ignore
  void ignore(const QString &name);

  // editor
  EditorWindow *newEditor();
  bool edit(const QString &path, int line = -1);
  EditorWindow *openEditor(const QString &path, int line = -1,
                           const git::Blob &blob = git::Blob(),
                           const git::Commit &commit = git::Commit());

  // refresh
  void refresh();
  void refresh(bool restoreSelection);

  // pathspec search filter
  void setPathspec(const QString &path);

  git::Commit nextRevision(const QString &path) const;
  git::Commit previousRevision(const QString &path) const;

  void selectCommit(const git::Commit &commit, const QString &file);

  static RepoView *parentView(const QWidget *widget);


public slots:
  void diffSelected(const git::Diff diff, const QString &file,
                    bool spontaneous);

private slots:
  void rebaseInitError();
  void rebaseCommitInvalid(const git::Rebase rebase);
  void rebaseAboutToRebase(const git::Rebase rebase, const git::Commit before,
                           int currIndex);
  void rebaseFinished(const git::Rebase rebase);
  void rebaseCommitSuccess(const git::Rebase rebase, const git::Commit before,
                           const git::Commit after, int currIndex);
  void rebaseConflict(const git::Rebase rebase);

signals:
  void commitCreated();
  void remoteOperationFinished(const QString &operation, bool success);
  void fetchAvailabilityChanged(const QString &path, const QString &remote,
      const QString &expectedUrl, const QString &currentUrl, bool success,
      const QString &reason);
  void checkoutSucceeded();
  void statusChanged(bool dirty);
  void loadingChanged(bool loading);
  void workspaceLayoutAboutToChange();
  void workspaceLayoutChanged();

protected:
  void showEvent(QShowEvent *event) override;
  void closeEvent(QCloseEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  bool launchCommitJob(QJsonObject request, LogEntry *entry, const std::function<void(const QString &)> &completed);
  bool trackCreatedBranch(const git::Branch &branch, const git::Branch &upstream, bool checkout, LogEntry *entry);
  void applyPullStash(bool confirm, bool restoreIndex = true);
  void archiveResolvedPullStash();
  QPushButton *createDismissPullRecoveryButton(QMessageBox *dialog = nullptr);
  void reviewDismissPullRecovery(QPushButton *button);
  QString mReportedPullStashArchiveError;
  bool mStartingStashedPull = false;
  void stashPullApply(MergeFlags flags, const git::Remote &remote, bool tags,
      bool prune, const std::function<void()> &completed,
      const git::SelectiveStashSnapshot &snapshot, const QString &upstream);
  LogEntry *integrationErrorWithStash(LogEntry *parent, const QString &action,
      const QString &detail, const QString &name, const QString &buttonName);
  void recognizeSubtreeIntegration(git::SubtreeWorkflow::Action action, const git::Commit &source,
      MergeFlags flags, const std::function<void()> &ordinary, const std::function<void()> &completed = {});
  bool mRecognizingSubtree = false, mSkipSubtreeRecognition = false;
  QFutureWatcher<git::SubtreeWorkflow::Result> *mSubtreeAbortWatcher = nullptr;
  struct SubmoduleInfo {
    git::Submodule submodule;
    git::Repository repo;
    LogEntry *entry;
  };

  ToolBar *toolBar() const;
  CommitList *commitList() const;

  void notifyReferenceUpdated(const QString &name);
  void pushCommittedChanges(bool requested);
  void clearSubtreePathFilter();
  void updateRecoveryBar();
  void recoverOperation(bool abort);
  void showCheckoutRecovery(const git::Commit &commit, const git::Reference &ref,
                            bool detach, const QString &reason, const QStringList &conflicts);

  void startLogTimer();
  bool suspendLogTimer();
  void resumeLogTimer(bool suspended = true);

  QList<SubmoduleInfo>
  submoduleUpdateInfoList(const git::Repository &repo,
                          const QList<git::Submodule> &submodules, bool init,
                          bool checkout_force, LogEntry *parent);
  void updateSubmodulesAsync(const QList<SubmoduleInfo> &submodules,
                             bool recursive = true, bool init = false,
                             bool checkout_force = false,
                             bool restoreSelection = true,
                             const std::function<void(bool)> &completed = {},
                             bool success = true);

  QList<SubmoduleInfo>
  submoduleResetInfoList(const git::Repository &repo,
                         const QList<git::Submodule> &submodules,
                         LogEntry *parent);
  void resetSubmodulesAsync(const QList<SubmoduleInfo> &submodules,
                            bool recursive, git_reset_t type);

  bool checkForConflicts(LogEntry *parent, const QString &action);

  git::Signature getSignature(const ContributorInfo &info);

  git::Repository mRepo;

  Index *mIndex;
  QProcess mIndexer;
  bool mRestartIndexer = false;

  History *mHistory;

  Repository *mRemoteRepo;
  bool mRemoteRepoCached = false;

  ReferenceWidget *mRefs;
  PathspecWidget *mPathspec;
  QString mSubtreePathFilter, mBeforeSubtreePathspec;
  CommitList *mCommits = nullptr;
  QString mWorkspaceHeadRef;
  DetailView *mDetails;
  QWidget *mSideBar;
  QPointer<QWidget> mNavigation;
  QWidget *mChanges = nullptr;
  QWidget *mRecoveryBar = nullptr;
  QLabel *mRecoveryLabel = nullptr;
  QPushButton *mRecoveryContinue = nullptr;
  QPushButton *mRecoveryAbort = nullptr;
  QPushButton *mRecoveryPullStash = nullptr;
  QPushButton *mDismissPullRecovery = nullptr;
  WorkspaceLayout mWorkspaceLayout = WorkingTreeLayout;
  bool mWorkspaceReady = false;
  bool mFocusCommitRequested = false;
  bool mUndoLastCommitBusy = false;
  bool mSelectiveStashBusy = false;
  bool mDiscardBusy = false;
  QPointer<QProcess> mCommitJob;
  bool mSpecialNavigationContext = false;
  void saveSelectedStash(const git::SelectiveStashSnapshot &snapshot, const QString &message);
  void startStashApply(const QByteArray &oid, bool pop, const git::StashApplySnapshot &review, LogEntry *entry = nullptr);
  void saveWorkspaceState() const;

  LogEntry *mLogRoot = nullptr;
  LogEntry *mRebase{nullptr};
  std::function<void()> mRebaseCompleted;
  bool mSuppressAutomaticPush = false;
  LogView *mLogView;
  QTimer mLogTimer;
  bool mIsLogVisible = false;

  QTimer mFetchTimer;
  RemoteCallbacks *mCallbacks = nullptr;
  QFutureWatcher<git::Result> *mWatcher = nullptr;

  QList<QWidget *> mTrackedWindows;
  QPointer<QWidget> mHistoricalChangesWindow;
  QPointer<QWidget> mNativeReplayWindow;
  QPointer<QWidget> mInteractiveRebaseWindow;

  bool mShown = false;

  friend class MenuBar;

  /*!
   * \brief mDetailSplitter
   * Splits the history list and the detailview (diffView, TreeView)
   */
  QSplitter *mDetailSplitter;
};

#endif
