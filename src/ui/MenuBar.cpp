//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "MenuBar.h"
#include "BlameEditor.h"
#include "CommitList.h"
#include "EditorWindow.h"
#include "FindWidget.h"
#include "History.h"
#include "HotkeyManager.h"
#include "MainWindow.h"
#include "RepoView.h"
#include "ReferenceView.h"
#include "RemoteActions.h"
#include "GitFlowDialog.h"
#include "Icons.h"
#include "DoubleTreeWidget.h"
#include "FileContextMenu.h"
#include "TreeView.h"
#include "ToolBar.h"
#include "TabWidget.h"
#include "StateAction.h"
#include <QActionGroup>
#include "app/Application.h"
#include "conf/RecentRepositories.h"
#include "conf/RecentRepository.h"
#include "conf/Settings.h"
#include "cred/CredentialHelper.h"
#include "dialogs/AboutDialog.h"
#include "dialogs/CloneDialog.h"
#include "dialogs/MergeDialog.h"
#include "dialogs/RemoteDialog.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/StartDialog.h"
#include "dialogs/UpdateSubmodulesDialog.h"
#include "editor/TextEditor.h"
#include "git/Reference.h"
#include "git/Remote.h"
#include "git/RevWalk.h"
#include "git/Submodule.h"
#include "index/Index.h"
#include "log/LogEntry.h"
#include "log/LogView.h"
#include "update/Updater.h"
#include "util/Debug.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QTextEdit>

namespace {

QString selectedObjectText(QWidget *widget) {
  QStringList values;
  if (auto refs = qobject_cast<ReferenceView *>(widget)) {
    for (const auto &index : refs->selectionModel()->selectedRows()) {
      const auto ref = index.data(Qt::UserRole).value<git::Reference>();
      const auto stash = index.data(ReferenceView::StashCommitRole).value<git::Commit>();
      if (stash.isValid()) values << stash.id().toString();
      else if (ref.isValid()) values << ref.name();
    }
  } else if (auto commits = qobject_cast<CommitList *>(widget)) {
    for (const auto &index : commits->selectionModel()->selectedRows()) {
      const auto commit = index.data(CommitList::CommitRole).value<git::Commit>();
      if (commit.isValid()) values << commit.id().toString();
    }
  } else if (auto files = qobject_cast<TreeView *>(widget)) {
    for (const auto &index : files->selectionModel()->selectedRows()) {
      const auto path = index.data(Qt::EditRole).toString();
      if (!path.isEmpty()) values << QDir::toNativeSeparators(path);
    }
  } else if (auto list = qobject_cast<QAbstractItemView *>(widget); list && list->property("clipboardPathRole").isValid()) {
    for (const auto &index : list->selectionModel()->selectedRows()) {
      const auto path = index.data(list->property("clipboardPathRole").toInt()).toString();
      if (!path.isEmpty()) values << QDir::toNativeSeparators(path);
    }
  }
  values.removeDuplicates();
  return values.join('\n');
}

void openCloneDialog(CloneDialog::Kind kind) {
  CloneDialog *dialog = new CloneDialog(kind);
  QObject::connect(dialog, &CloneDialog::accepted, [dialog] {
    if (MainWindow *window = MainWindow::open(dialog->path())) {
      RepoView *view = window->currentView();
      view->addLogEntry(dialog->message(), dialog->messageTitle());
    }
  });

  dialog->open();
}

} // namespace

bool MenuBar::sDebugMenuVisible = false;

void MenuBar::copyObjectSelection(QWidget *widget) {
  const auto text = selectedObjectText(widget);
  if (!text.isEmpty()) QApplication::clipboard()->setText(text);
}

static Hotkey newFileHotkey = HotkeyManager::registerHotkey(
    QKeySequence::New, "file/new", "File/New File");

static Hotkey newWinHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Meta+N", "file/newWindow", "File/New Window");

static Hotkey cloneHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+N", "file/clone", "File/Clone Repository");

static Hotkey initHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Alt+N", "file/init", "File/Initialize New Repository");

static Hotkey undoLastCommitHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Alt+R", "local/undoLastCommit", "Local/Undo Last Commit");
static Hotkey resetLocalHotkey = HotkeyManager::registerHotkey(
    nullptr, "local/reset", "Local/Reset");

static Hotkey openHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Open, "file/open", "File/Open Repository");

static Hotkey closeHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Close, "file/close", "File/Close");

static Hotkey saveHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Save, "file/save", "File/Save");

#ifndef Q_OS_MAC
static Hotkey quitHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Quit, "file/quit", "File/Exit");
#endif

static Hotkey undoHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Undo, "edit/undo", "Edit/Undo");

static Hotkey redoHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Redo, "edit/redo", "Edit/Redo");

static Hotkey cutHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Cut, "edit/cut", "Edit/Cut");

static Hotkey copyHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Copy, "edit/copy", "Edit/Copy");

static Hotkey pasteHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Paste, "edit/paste", "Edit/Paste");

static Hotkey selectAllHotkey = HotkeyManager::registerHotkey(
    QKeySequence::SelectAll, "edit/selectAll", "Edit/Select All");

static Hotkey findHotkey =
    HotkeyManager::registerHotkey(QKeySequence::Find, "edit/find", "Edit/Find");

static Hotkey findNextHotkey = HotkeyManager::registerHotkey(
    QKeySequence::FindNext, "edit/findNext", "Edit/Find Next");

static Hotkey findPreviousHotkey = HotkeyManager::registerHotkey(
    QKeySequence::FindPrevious, "edit/findPrevious", "Edit/Find Previous");

static Hotkey findSelectionHotkey = HotkeyManager::registerHotkey(
    "Ctrl+E", "edit/findSelection", "Edit/Use Selection for Find");

static Hotkey refreshHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Refresh, "view/refresh", "View/Refresh");

static Hotkey toggleLogHotkey =
    HotkeyManager::registerHotkey(nullptr, "view/toggleLog", "View/Toggle Log");

static Hotkey toggleMaximizeHotkey = HotkeyManager::registerHotkey(
    "Ctrl+M", "view/toggleMaximize", "View/Toggle Maximize");

static Hotkey toggleMenuBarHotkey = HotkeyManager::registerHotkey(
    "Ctrl+B", "view/toggleMenuBar", "View/Toggle Menu Bar");

static Hotkey configureRepositoryHotkey = HotkeyManager::registerHotkey(
    nullptr, "repository/configure", "Repository/Configure Repository");

static Hotkey stageAllHotkey = HotkeyManager::registerHotkey(
    "Ctrl++", "repository/stageAll", "Repository/Stage All");

static Hotkey unstageAllHotkey = HotkeyManager::registerHotkey(
    "Ctrl+-", "repository/unstageAll", "Repository/Unstage All");

static Hotkey commitHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+C", "repository/commit", "Repository/Commit");

static Hotkey amendCommitHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+A", "repository/amendCommit", "Repository/Amend Commit");

static Hotkey lfsUnlockHotkey = HotkeyManager::registerHotkey(
    nullptr, "repository/lfs/unlock", "Repository/Remove all LFS locks");

static Hotkey lfsInitializeHotkey = HotkeyManager::registerHotkey(
    nullptr, "repository/lfs/initialize", "Repository/Initialize LFS");

static Hotkey configureRemotesHotkey = HotkeyManager::registerHotkey(
    nullptr, "remote/configure", "Remote/Configure");

static Hotkey fetchHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+F", "remote/fetch", "Remote/Fetch");

static Hotkey fetchAllHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+A", "remote/fetchAll", "Remote/Fetch All");

static Hotkey fetchFromHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+F", "remote/fetchFrom", "Remote/Fetch From");

static Hotkey pullHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+L", "remote/pull", "Remote/Pull");

static Hotkey pullFromHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+L", "remote/pullFrom", "Remote/Pull From");

static Hotkey pushHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+P", "remote/push", "Remote/Push");

static Hotkey pushToHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+P", "remote/pushTo", "Remote/Push To");

static Hotkey configureBranchesHotkey = HotkeyManager::registerHotkey(
    nullptr, "branch/configure", "Branch/Configure");

static Hotkey newBranchHotkey =
    HotkeyManager::registerHotkey(nullptr, "branch/new", "Branch/New");

static Hotkey renameBranchHotkey =
    HotkeyManager::registerHotkey(nullptr, "branch/rename", "Branch/Rename");

static Hotkey checkoutCurrentHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+H", "branch/checkoutCurrent", "Branch/Checkout Current");

static Hotkey checkoutHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+H", "branch/checkout", "Branch/Checkout");

static Hotkey mergeHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+M", "branch/merge", "Branch/Merge");

static Hotkey rebaseHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+R", "branch/rebase", "Branch/Rebase");
static Hotkey interactiveRebaseHotkey = HotkeyManager::registerHotkey(
    nullptr, "branch/interactiveRebase", "Branch/Interactive Rebase");
static Hotkey bisectHotkey = HotkeyManager::registerHotkey(
    nullptr, "branch/bisect", "Branch/Bisect");

static Hotkey abortHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+A", "branch/abort", "Branch/Abort Merge");

static Hotkey configureSubmodulesHotkey = HotkeyManager::registerHotkey(
    nullptr, "branch/configure", "Branch/Configure");

static Hotkey updateSubmodulesHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Alt+U", "branch/update", "Branch/Update All");

static Hotkey initSubmodulesHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+U", "branch/init", "Branch/Update");

static Hotkey showStashesHotkey =
    HotkeyManager::registerHotkey(nullptr, "stash/show", "Stash/Show Stashes");

static Hotkey stashHotkey =
    HotkeyManager::registerHotkey("Ctrl+Shift+T", "stash/stash", "Stash/Stash");

static Hotkey stashPopHotkey =
    HotkeyManager::registerHotkey("Ctrl+Shift+Alt+T", "stash/pop", "Stash/Pop");

static Hotkey prevHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Back, "history/prev", "History/Back");

static Hotkey nextHotkey = HotkeyManager::registerHotkey(
    QKeySequence::Forward, "history/next", "History/Forward");

static Hotkey prevTabHotkey = HotkeyManager::registerHotkey(
    QKeySequence::PreviousChild, "window/prevTab", "Window/Show Previous Tab");

static Hotkey nextTabHotkey = HotkeyManager::registerHotkey(
    QKeySequence::NextChild, "window/nextTab", "Window/Show Next Tab");

static Hotkey chooserHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+O", "window/chooser", "Window/Show Repository Chooser");

static Hotkey preferencesHotkey = HotkeyManager::registerHotkey(
    nullptr, "tools/preferences", "Tools/Options");

static Hotkey squashHotkey = HotkeyManager::registerHotkey(
    "Ctrl+Shift+Q", "tools/preferences", "Tools/Options");

MenuBar::MenuBar(QWidget *parent) : QMenuBar(parent) {

  Settings *settings = Settings::instance();

  setHidden(settings->value(Setting::Id::HideMenuBar).toBool());

  // File
  QMenu *file = addMenu(tr("File"));

  QAction *newFile = file->addAction(tr("New File"));
  newFileHotkey.use(newFile);
  connect(newFile, &QAction::triggered, [] {
    if (MainWindow *window = MainWindow::activeWindow()) {
      if (RepoView *view = window->currentView()) {
        view->newEditor();
        return;
      }
    }

    EditorWindow *window = new EditorWindow;
    window->show();
  });

  QAction *newWin = file->addAction(tr("New Window"));
  newWinHotkey.use(newWin);
  connect(newWin, &QAction::triggered, [] { MainWindow::open(); });

  QAction *clone = file->addAction(tr("Clone Repository..."));
  cloneHotkey.use(clone);
  connect(clone, &QAction::triggered,
          [] { openCloneDialog(CloneDialog::Clone); });

  QAction *init = file->addAction(tr("Initialize New Repository..."));
  initHotkey.use(init);
  connect(init, &QAction::triggered,
          [] { openCloneDialog(CloneDialog::Init); });

  file->addSeparator();

  QAction *open = file->addAction(tr("Open Repository..."));
  openHotkey.use(open);
  connect(open, &QAction::triggered, [] {
    // FIXME: Filter out non-git dirs.
    Settings *settings = Settings::instance();
    QString title = tr("Open Repository");
    QString path = QFileDialog::getExistingDirectory(
        nullptr, title, settings->lastPath(), QFileDialog::ShowDirsOnly);
    MainWindow::open(path);
    settings->setLastPath(path);
  });

  QMenu *openRecent = file->addMenu(tr("Open Recent"));
  connect(openRecent, &QMenu::aboutToShow, [openRecent] {
    openRecent->clear();
    RecentRepositories *repos = RecentRepositories::instance();
    for (int i = 0; i < repos->count(); ++i) {
      RecentRepository *repo = repos->repository(i);
      QAction *action = openRecent->addAction(repo->name());
      connect(action, &QAction::triggered,
              [repo] { MainWindow::open(repo->gitpath()); });
    }
  });

  file->addSeparator();

  mClose = file->addAction(tr("Close"));
  closeHotkey.use(mClose);
  connect(mClose, &QAction::triggered, [] {
    QWidget *window = QApplication::activeWindow();
    if (!window)
      return;

    if (MainWindow *win = qobject_cast<MainWindow *>(window)) {
      if (win->count() > 0) {
        win->currentView()->close();
        return;
      }
    }

    window->close();
  });

  mSave = file->addAction(tr("Save"));
  saveHotkey.use(mSave);
  mSave->setEnabled(false);
  connect(mSave, &QAction::triggered,
          [this] { static_cast<EditorWindow *>(window())->widget()->save(); });

  file->addSeparator();

#ifndef Q_OS_MAC
  QAction *quit = file->addAction(tr("Exit"));
  quit->setMenuRole(QAction::QuitRole);
  quitHotkey.use(quit);
  connect(quit, &QAction::triggered, &QApplication::closeAllWindows);
#endif

  // Edit
  QMenu *edit = addMenu(tr("Edit"));

  mUndo = edit->addAction(tr("Undo"));
  undoHotkey.use(mUndo);
  connect(mUndo, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->undo();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->undo();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->undo();
    }
  });

  mRedo = edit->addAction(tr("Redo"));
  redoHotkey.use(mRedo);
  connect(mRedo, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->redo();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->redo();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->redo();
    }
  });

  edit->addSeparator();

  mCut = edit->addAction(tr("Cut"));
  cutHotkey.use(mCut);
  connect(mCut, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->cut();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->cut();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->cut();
    }
  });

  mCopy = edit->addAction(tr("Copy"));
  mCopy->setObjectName("command.copy");
  copyHotkey.use(mCopy);
  connect(mCopy, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->copy();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->copy();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->copy();
    } else if (LogView *logView = qobject_cast<LogView *>(widget)) {
      logView->copy();
    } else {
      copyObjectSelection(widget);
    }
  });

  mPaste = edit->addAction(tr("Paste"));
  pasteHotkey.use(mPaste);
  connect(mPaste, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->paste();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->paste();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->paste();
    }
  });

  mSelectAll = edit->addAction(tr("Select All"));
  selectAllHotkey.use(mSelectAll);
  connect(mSelectAll, &QAction::triggered, [] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      editor->selectAll();
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      editor->selectAll();
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      editor->selectAll();
    } else if (auto list = qobject_cast<QAbstractItemView *>(widget)) {
      list->selectAll();
    }
  });

  edit->addSeparator();

  mFind = edit->addAction(tr("Find..."));
  mFind->setObjectName("Find");
  findHotkey.use(mFind);
  connect(mFind, &QAction::triggered, [] {
    QWidget *widget = QApplication::activeWindow();
    if (MainWindow *window = qobject_cast<MainWindow *>(widget)) {
      window->currentView()->find();
    } else if (EditorWindow *window = qobject_cast<EditorWindow *>(widget)) {
      window->widget()->find();
    }
  });

  mFindNext = edit->addAction(tr("Find Next"));
  findNextHotkey.use(mFindNext);
  connect(mFindNext, &QAction::triggered, [] {
    QWidget *widget = QApplication::activeWindow();
    if (MainWindow *window = qobject_cast<MainWindow *>(widget)) {
      window->currentView()->findNext();
    } else if (EditorWindow *window = qobject_cast<EditorWindow *>(widget)) {
      window->widget()->findNext();
    }
  });

  mFindPrevious = edit->addAction(tr("Find Previous"));
  findPreviousHotkey.use(mFindPrevious);
  connect(mFindPrevious, &QAction::triggered, [] {
    QWidget *widget = QApplication::activeWindow();
    if (MainWindow *window = qobject_cast<MainWindow *>(widget)) {
      window->currentView()->findPrevious();
    } else if (EditorWindow *window = qobject_cast<EditorWindow *>(widget)) {
      window->widget()->findPrevious();
    }
  });

  mFindSelection = edit->addAction(tr("Use Selection for Find"));
  findSelectionHotkey.use(mFindSelection);
  connect(mFindSelection, &QAction::triggered, [this] {
    QWidget *widget = QApplication::focusWidget();
    if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
      FindWidget::setText(editor->getSelText());
    } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
      FindWidget::setText(editor->textCursor().selectedText());
    } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
      FindWidget::setText(editor->selectedText());
    }

    // Update next/prev.
    updateFind();
  });

  // View
  QMenu *viewMenu = addMenu(tr("View"));

  QAction *workingLayout = viewMenu->addAction(tr("Main Perspective"));
  workingLayout->setObjectName("command.main");
  workingLayout->setCheckable(true);
  workingLayout->setShortcut(QKeySequence("Ctrl+Alt+1"));
  connect(workingLayout, &QAction::triggered, this, [this] {
    if (view()) view()->setWorkspaceLayout(RepoView::WorkingTreeLayout);
  });
  QAction *historyLayout = viewMenu->addAction(Icons::get("command-history"), tr("History Perspective"));
  historyLayout->setObjectName("command.history");
  historyLayout->setCheckable(true);
  auto perspectiveGroup = new QActionGroup(this);
  perspectiveGroup->addAction(workingLayout);
  perspectiveGroup->addAction(historyLayout);
  historyLayout->setShortcut(QKeySequence("Ctrl+Alt+2"));
  connect(historyLayout, &QAction::triggered, this, [this] {
    if (view()) view()->setWorkspaceLayout(RepoView::HistoryLayout);
  });
  auto previousChange = viewMenu->addAction(tr("Previous Change"));
  previousChange->setShortcut(QKeySequence("Shift+F6"));
  connect(previousChange, &QAction::triggered, this, [this] {
    if (view()) view()->navigateChange(true);
  });
  auto nextChange = viewMenu->addAction(tr("Next Change"));
  nextChange->setShortcut(QKeySequence("F6"));
  connect(nextChange, &QAction::triggered, this, [this] {
    if (view()) view()->navigateChange();
  });
  viewMenu->addSeparator();

  mToggleNavigation = viewMenu->addAction(tr("Repository and Branch Sidebar"));
  mToggleNavigation->setObjectName("command.toggleNavigation");
  mToggleNavigation->setCheckable(true);
  mToggleNavigation->setShortcut(QKeySequence("Ctrl+Alt+0"));
  connect(mToggleNavigation, &QAction::triggered, this, [this](bool checked) {
    if (auto main = qobject_cast<MainWindow *>(window())) main->setSideBarVisible(checked);
  });

  auto configureToolbar = viewMenu->addAction(tr("Configure Toolbar..."));
  connect(configureToolbar, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->toolBar()->configureCommands();
  });
  mRefresh = viewMenu->addAction(tr("Refresh"));
  refreshHotkey.use(mRefresh);
  connect(mRefresh, &QAction::triggered, [this] { view()->refresh(); });

  viewMenu->addSeparator();

  mToggleLog = viewMenu->addAction(tr("Show Log"));
  toggleLogHotkey.use(mToggleLog);
  connect(mToggleLog, &QAction::triggered, [this] {
    RepoView *view = this->view();
    view->setLogVisible(!view->isLogVisible());
  });

  mToggleMaximize = new QAction(tr("Maximize View"), viewMenu);
  mToggleMaximize->setObjectName("command.maximizePanel");
  mToggleMaximize->setCheckable(true);
  viewMenu->addAction(mToggleMaximize);
  toggleMaximizeHotkey.use(mToggleMaximize);
  mToggleMaximize->setShortcuts({QKeySequence("Shift+F11"), QKeySequence("Ctrl+M")});
  connect(mToggleMaximize, &QAction::triggered, this, [this](bool checked) {
    if (auto main = qobject_cast<MainWindow *>(window())) main->setPanelMaximized(checked);
  });

  mToggleMenuBar = viewMenu->addAction(tr("Hide Menu Bar"));
  toggleMenuBarHotkey.use(mToggleMenuBar);
  connect(mToggleMenuBar, &QAction::triggered, [this] {
    setHidden(!isHidden());
    Settings::instance()->setValue(Setting::Id::HideMenuBar, isHidden());
  });

  viewMenu->addSeparator();
  mFileFilterActions = DoubleTreeWidget::createFileFilterActions(this, true);
  viewMenu->addActions(mFileFilterActions);

  // Repository
  QMenu *repository = addMenu(tr("Repository"));

  mConfigureRepository = repository->addAction(tr("Configure Repository..."));
  configureRepositoryHotkey.use(mConfigureRepository);
  connect(mConfigureRepository, &QAction::triggered,
          [this] { view()->configureSettings(); });

  mWorktrees = repository->addAction(tr("Worktrees…"));
  mWorktrees->setObjectName("command.worktrees");
  connect(mWorktrees, &QAction::triggered, this, [this] {
    if (auto current = view()) current->manageWorktrees();
  });

  mRecoverCommits = repository->addAction(tr("Reflog / Recover Commits…"));
  mRecoverCommits->setObjectName("command.recoverCommits");
  connect(mRecoverCommits, &QAction::triggered, this, [this] {
    if (auto current = view()) current->recoverCommits();
  });

  repository->addSeparator();

  mStageAll = repository->addAction(Icons::get("command-stage"), tr("Stage All"));
  stageAllHotkey.use(mStageAll);
  connect(mStageAll, &QAction::triggered, [this] { view()->stage(); });

  mUnstageAll = repository->addAction(Icons::get("command-unstage"), tr("Unstage All"));
  unstageAllHotkey.use(mUnstageAll);
  connect(mUnstageAll, &QAction::triggered, [this] { view()->unstage(); });

  mIndexEditor = repository->addAction(tr("Index Editor…"));
  mIndexEditor->setObjectName("command.indexEditor");
  connect(mIndexEditor, &QAction::triggered, this, [this] { view()->openIndexEditor(); });

  const QList<QPair<QString, QString>> fileCommands{
      {"conflictSolver", tr("Conflict Solver")}, {"blame", tr("Blame")}, {"ignore", tr("Ignore")}};
  for (const auto &command : fileCommands) {
    auto action = new QAction(command.second, this);
    action->setObjectName("command." + command.first);
    action->setEnabled(false);
    const auto contextName = command.first == "ignore" ? QString("IgnoreAction") : "file." + command.first;
    action->setData(contextName);
    mFileCommands.insert(command.first, action);
    connect(action, &QAction::triggered, this, [this, contextName] {
      const auto current = view();
      const auto panel = current ? current->findChild<DoubleTreeWidget *>() : nullptr;
      const auto files = panel ? panel->selectedFiles() : QStringList();
      if (files.isEmpty() || panel->isLoadingDiff()) return;
      FileContextMenu context(current, files, current->repo().index(), current,
                              panel->isWorkingTreeComparison());
      const auto source = context.findChild<QAction *>(contextName);
      if (source && source->isEnabled()) source->trigger();
    });
  }
  mCherryPick = new QAction(tr("Cherry-pick"), this);
  mCherryPick->setObjectName("command.cherryPick");
  connect(mCherryPick, &QAction::triggered, this, [this] {
    if (auto current = view()) current->cherryPick(current->commits());
  });
  mRevert = new QAction(tr("Revert"), this);
  mRevert->setObjectName("command.revert");
  connect(mRevert, &QAction::triggered, this, [this] {
    if (auto current = view()) current->revert(current->commits());
  });

  repository->addSeparator();

  mCommit = repository->addAction(tr("Commit"));
  mCommit->setObjectName("command.commit");
  commitHotkey.use(mCommit);
  connect(mCommit, &QAction::triggered, [this] { view()->commit(); });

  mAmendCommit = repository->addAction(Icons::get("command-amend"), tr("Amend Commit"));
  mAmendCommit->setObjectName("command.amend");
  amendCommitHotkey.use(mAmendCommit);
  connect(mAmendCommit, &QAction::triggered, [this] { view()->amendCommit(); });

  mUndoLastCommit = new QAction(tr("Undo Last Commit…"), this);
  mUndoLastCommit->setObjectName("command.undoLastCommit");
  undoLastCommitHotkey.use(mUndoLastCommit);
  window()->addAction(mUndoLastCommit);
  connect(mUndoLastCommit, &QAction::triggered, this, [this] {
    if (auto current = view()) current->undoLastCommit();
  });
  mRecoverIndex = new QAction(tr("Recover Saved Staging…"), this);
  mRecoverIndex->setObjectName("command.recoverStaging");
  connect(mRecoverIndex, &QAction::triggered, this, [this] {
    if (auto current = view()) current->promptToRecoverStaging();
  });

  mReset = new QAction(tr("Reset…"), this);
  mReset->setObjectName("command.reset");
  resetLocalHotkey.use(mReset);
  window()->addAction(mReset);
  connect(mReset, &QAction::triggered, this, [this] {
    if (auto current = view()) current->promptToReset();
  });

  repository->addSeparator();

  QMenu *lfs = repository->addMenu(tr("Git LFS"));
  mLfsUnlock = lfs->addAction(tr("Remove all locks"));
  lfsUnlockHotkey.use(mLfsUnlock);
  connect(mLfsUnlock, &QAction::triggered, [this] {
    view()->lfsSetLocked(view()->repo().lfsLocks().values(), false);
  });

  lfs->addSeparator();

  mLfsInitialize = lfs->addAction(tr("Initialize"));
  lfsInitializeHotkey.use(mLfsInitialize);
  connect(mLfsInitialize, &QAction::triggered,
          [this] { view()->lfsInitialize(); });

  QMenu *local = new QMenu(tr("Local"), this);
  local->setObjectName("LocalMenu");
  connect(local, &QMenu::aboutToShow, this, [this, local] {
    updateStash();
    local->clear();
    qDeleteAll(local->findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly));
    const auto current = view();
    if (!current) return;
    FileContextMenu *files = nullptr;
    if (current->commits().isEmpty() && !current->repo().isBare()) {
      const auto panel = current->findChild<DoubleTreeWidget *>();
      const auto paths = panel ? panel->selectedFiles() : QStringList();
      if (!paths.isEmpty()) files = new FileContextMenu(current, paths, current->repo().index(), local);
    }
    QList<QAction *> remaining = files ? files->actions() : QList<QAction *>();
    auto take = [local, &remaining](const QString &name) {
      for (auto action : remaining) {
        if (action->objectName() != name) continue;
        local->addAction(action);
        remaining.removeOne(action);
        return;
      }
    };
    for (const auto &name : {"file.fixLineEndings", "file.stage", "file.unstage", "file.indexEditor", "IgnoreAction", "file.indexFlags", "file.moveRename"})
      take(QString::fromLatin1(name));
    if (!local->isEmpty()) local->addSeparator();
    local->addAction(mCommit);
    local->addAction(mAmendCommit);
    local->addAction(mReset);
    local->addAction(mUndoLastCommit);
    local->addAction(mRecoverIndex);
    if (files) {
      local->addSeparator();
      take("file.discard");
      take("RemoveAction");
    }
    local->addSeparator();
    local->addAction(mStash);
    local->addAction(mStashSelection);
    local->addAction(mStashApply);
    local->addAction(mStashPop);
    QList<QAction *> other;
    for (auto action : remaining) if (!action->isSeparator()) other << action;
    if (!other.isEmpty()) {
      local->addSeparator();
      local->addMenu(tr("File Tools"))->addActions(other);
    }
  });

  // Remote
  QMenu *remote = addMenu(tr("Remote"));

  mConfigureRemotes = remote->addAction(tr("Configure Remotes..."));
  mConfigureRemotes->setMenuRole(QAction::NoRole);
  configureRemotesHotkey.use(mConfigureRemotes);
  connect(mConfigureRemotes, &QAction::triggered,
          [this] { view()->configureSettings(ConfigDialog::Remotes); });

  remote->addSeparator();

  mFetch = remote->addAction(tr("Fetch"));
  fetchHotkey.use(mFetch);
  connect(mFetch, &QAction::triggered, [this] { view()->fetch(); });

  mFetchAll = remote->addAction(tr("Fetch All"));
  fetchAllHotkey.use(mFetchAll);
  connect(mFetchAll, &QAction::triggered, [this] { view()->fetchAll(); });

  mFetchFrom = remote->addAction(tr("Fetch From..."));
  fetchFromHotkey.use(mFetchFrom);
  connect(mFetchFrom, &QAction::triggered, [this] {
    RemoteDialog *dialog = new RemoteDialog(RemoteDialog::Fetch, view());
    dialog->open();
  });

  mFetchMore = remote->addAction(tr("Fetch More…"));
  mFetchMore->setObjectName("command.fetchMore");
  connect(mFetchMore, &QAction::triggered, this, [this] { if (view()) view()->promptToFetchMore(); });
  mSetDepth = remote->addAction(tr("Set Depth…"));
  mSetDepth->setObjectName("command.setDepth");
  connect(mSetDepth, &QAction::triggered, this, [this] { if (view()) view()->promptToSetDepth(); });

  remote->addSeparator();

  mPull = remote->addAction(tr("Pull"));
  pullHotkey.use(mPull);
  connect(mPull, &QAction::triggered, [this] { view()->pull(); });

  mPullFrom = remote->addAction(tr("Pull From..."));
  pullFromHotkey.use(mPullFrom);
  connect(mPullFrom, &QAction::triggered, [this] {
    RemoteDialog *dialog = new RemoteDialog(RemoteDialog::Pull, view());
    dialog->open();
  });

  mSynchronize = remote->addAction(tr("Synchronize"));
  mSynchronize->setObjectName("command.sync");
  connect(mSynchronize, &QAction::triggered, this, [this] {
    if (view()) view()->synchronize(RemoteActions::pushFirst());
  });

  remote->addSeparator();

  mPush = remote->addAction(tr("Push"));
  pushHotkey.use(mPush);
  connect(mPush, &QAction::triggered, [this] { view()->push(); });

  mPushTo = remote->addAction(tr("Push To..."));
  pushToHotkey.use(mPushTo);
  connect(mPushTo, &QAction::triggered, [this] {
    RemoteDialog *dialog = new RemoteDialog(RemoteDialog::Push, view());
    dialog->open();
  });

  auto subtree = remote->addMenu(tr("Subtree"));
  subtree->setObjectName("SubtreeMenu");
  const QStringList subtreeNames{tr("Add…"), tr("Pull…"), tr("Split…"), tr("Push…")};
  const QStringList subtreeIds{"subtreeAdd", "subtreePull", "subtreeSplit", "subtreePush"};
  for (int i = 0; i < subtreeNames.size(); ++i) {
    auto action = subtree->addAction(Icons::get("git-branch"), subtreeNames[i]);
    action->setObjectName("command." + subtreeIds[i]);
    mSubtreeActions << action;
    connect(action, &QAction::triggered, this, [this, i] {
      if (auto current = view()) current->openSubtree(git::SubtreeWorkflow::Action(i));
    });
  }

  // Branch
  addMenu(local);
  QMenu *branch = addMenu(tr("Branch"));
  connect(branch, &QMenu::aboutToShow, this, &MenuBar::updateBranch);

  mConfigureBranches = branch->addAction(tr("Configure Branches..."));
  mConfigureBranches->setMenuRole(QAction::NoRole);
  configureBranchesHotkey.use(mConfigureBranches);
  connect(mConfigureBranches, &QAction::triggered,
          [this] { view()->configureSettings(ConfigDialog::Branches); });

  mNewBranch = branch->addAction(tr("New Branch..."));
  newBranchHotkey.use(mNewBranch);
  connect(mNewBranch, &QAction::triggered,
          [this] { view()->promptToCreateBranch(); });

  mRenameBranch = branch->addAction(tr("Rename Branch"));
  renameBranchHotkey.use(mRenameBranch);
  connect(mRenameBranch, &QAction::triggered, [this] {
    this->view()->promptToRenameBranch(this->view()->reference());
  });

  branch->addSeparator();

  mCheckoutCurrent = branch->addAction(Icons::get("arrow-right"), tr("Checkout Current"));
  checkoutCurrentHotkey.use(mCheckoutCurrent);
  connect(mCheckoutCurrent, &QAction::triggered, [this] {
    RepoView *view = this->view();
    git::Reference ref = view->reference();
    Q_ASSERT(ref.qualifiedName() != view->repo().head().qualifiedName());

    // FIXME: Disallow non-local branch?
    view->checkout(ref, !ref.isLocalBranch());
  });

  mCheckout = branch->addAction(Icons::get("arrow-right"), tr("Checkout..."));
  checkoutHotkey.use(mCheckout);
  connect(mCheckout, &QAction::triggered,
          [this] { view()->promptToCheckout(); });

  branch->addSeparator();

  mMerge = branch->addAction(Icons::get("command-merge"), tr("Merge..."));
  mergeHotkey.use(mMerge);
  connect(mMerge, &QAction::triggered, [this] {
    RepoView *view = this->view();
    MergeDialog *dialog = new MergeDialog(RepoView::Merge, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      const auto ref = dialog->reference();
      view->merge(dialog->flags(), ref, ref.isValid() ? git::AnnotatedCommit() : dialog->target().annotatedCommit());
    });

    dialog->open();
  });

  mRebase = branch->addAction(Icons::get("command-rebase"), tr("Rebase..."));
  rebaseHotkey.use(mRebase);
  connect(mRebase, &QAction::triggered, [this] {
    RepoView *view = this->view();
    MergeDialog *dialog = new MergeDialog(RepoView::Rebase, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      const auto ref = dialog->reference();
      view->merge(dialog->flags(), ref, ref.isValid() ? git::AnnotatedCommit() : dialog->target().annotatedCommit());
    });

    dialog->open();
  });

  mInteractiveRebase = branch->addAction(Icons::get("git-compare-arrows"), tr("Rebase Interactively…"));
  mInteractiveRebase->setObjectName("command.interactiveRebase");
  interactiveRebaseHotkey.use(mInteractiveRebase);
  connect(mInteractiveRebase, &QAction::triggered, this, [this] { if (view()) view()->openInteractiveRebase(); });
  mBisect = branch->addAction(Icons::get("git-branch"), tr("Bisect…"));
  mBisect->setObjectName("command.bisect");
  bisectHotkey.use(mBisect);
  connect(mBisect, &QAction::triggered, this, [this] { if (view()) view()->openBisect(); });

  mContinueRebase = branch->addAction(tr("Continue Rebase"));
  mContinueRebase->setObjectName("command.continueRebase");
  connect(mContinueRebase, &QAction::triggered, this, [this] { if (view()) view()->continueRebase(); });

  mStepRebase = branch->addAction(Icons::get("arrow-right"), tr("Step Rebase"));
  mStepRebase->setObjectName("command.stepRebase");
  connect(mStepRebase, &QAction::triggered, this, [this] { if (view()) view()->stepRebase(); });

  const QStringList historyIds{"modifyCommit", "splitCommit", "editCommitMessage", "editCommitAuthor", "squashCommits"};
  const QStringList historyPresets{"edit", "split", "reword", "author", "squash"};
  const QStringList historyLabels{tr("Modify Commit…"), tr("Split Commit…"), tr("Edit Commit Message…"),
      tr("Edit Commit Author…"), tr("Squash Selected Commits…")};
  const QStringList historyIcons{"pencil", "git-fork", "message-square", "user", "git-merge"};
  branch->addSeparator();
  for (int i = 0; i < historyIds.size(); ++i) {
    auto action = branch->addAction(Icons::get(historyIcons[i]), historyLabels[i]);
    action->setObjectName("command." + historyIds[i]);
    action->setData(historyPresets[i]);
    mHistoryActions << action;
    connect(action, &QAction::triggered, this, [this, preset = historyPresets[i]] {
      if (view()) view()->openInteractiveRebase({}, preset);
    });
  }

  mSquash = branch->addAction(tr("Squash Merge…"));
  squashHotkey.use(mSquash);
  connect(mSquash, &QAction::triggered, [this] {
    RepoView *view = this->view();
    MergeDialog *dialog = new MergeDialog(RepoView::Squash, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      const auto ref = dialog->reference();
      view->merge(dialog->flags(), ref, ref.isValid() ? git::AnnotatedCommit() : dialog->target().annotatedCommit());
    });

    dialog->open();
  });

  branch->addSeparator();

  mAbort = branch->addAction(tr("Abort Merge"));
  mAbort->setObjectName("command.abortMerge");
  abortHotkey.use(mAbort);
  connect(mAbort, &QAction::triggered, [this] { view()->mergeAbort(); });

  QMenu *gitFlow = new QMenu(tr("Git Flow"), branch);
  branch->insertMenu(branch->actions().first(), gitFlow);
  gitFlow->setObjectName("GitFlowMenu");
  gitFlow->setIcon(Icons::flow("start"));
  QAction *manageFlow = gitFlow->addAction(Icons::flow("configure"), tr("Manage Workflow..."));
  manageFlow->setShortcut(QKeySequence("Ctrl+Shift+G"));
  connect(gitFlow, &QMenu::aboutToShow, this, [this, manageFlow] {
    manageFlow->setEnabled(view() && !view()->repo().isBare());
  });
  connect(manageFlow, &QAction::triggered, this, [this] {
    if (auto repo = view())
      (new GitFlowDialog(repo))->open();
  });
  gitFlow->addSeparator();
  auto integrate = gitFlow->addAction(Icons::flow("update"), tr("Integrate Parent Branch..."));
  connect(gitFlow, &QMenu::aboutToShow, this, [this, integrate] {
    bool enabled = false;
    if (view() && !view()->repo().isBare()) {
      git::GitFlow flow(view()->repo().workdir().path());
      enabled = !flow.currentName("feature").isEmpty() && !flow.recovery().active;
    }
    integrate->setEnabled(enabled);
  });
  connect(integrate, &QAction::triggered, this, [this] {
    if (!view()) return;
    auto dialog = new GitFlowDialog(view());
    dialog->selectOperation("feature", "update");
    dialog->open();
  });
  for (const auto &topic : {"feature", "release", "hotfix", "support"}) {
    for (const auto &operation : {"start", "finish"}) {
      if (QString(topic) == "support" && QString(operation) == "finish") continue;
      QString title = QString("%1 %2...").arg(operation, topic);
      title[0] = title[0].toUpper();
      auto action = gitFlow->addAction(Icons::flow(operation), title);
      connect(gitFlow, &QMenu::aboutToShow, this, [this, action, topic, operation] {
        bool enabled = false;
        if (view() && !view()->repo().isBare()) {
          git::GitFlow flow(view()->repo().workdir().path());
          enabled = flow.configuration().topics.contains(topic);
          if (QString(operation) == "finish") enabled = enabled && !flow.currentName(topic).isEmpty();
          enabled = enabled && !flow.recovery().active;
        }
        action->setEnabled(enabled);
      });
      connect(action, &QAction::triggered, this, [this, topic, operation] {
        if (!view()) return;
        auto dialog = new GitFlowDialog(view());
        dialog->selectOperation(topic, operation);
        dialog->open();
      });
    }
  }

  // Submodule
  QMenu *submodule = addMenu(tr("Submodule"));

  mConfigureSubmodules = submodule->addAction(tr("Configure Submodules..."));
  mConfigureSubmodules->setMenuRole(QAction::NoRole);
  configureSubmodulesHotkey.use(mConfigureSubmodules);
  connect(mConfigureSubmodules, &QAction::triggered,
          [this] { view()->configureSettings(ConfigDialog::Submodules); });

  submodule->addSeparator();

  mUpdateSubmodules = submodule->addAction(tr("Update All"));
  updateSubmodulesHotkey.use(mUpdateSubmodules);
  connect(mUpdateSubmodules, &QAction::triggered,
          [this] { view()->updateSubmodules(view()->repo().submodules()); });

  mInitSubmodules = submodule->addAction(tr("Update..."));
  initSubmodulesHotkey.use(mInitSubmodules);
  connect(mInitSubmodules, &QAction::triggered, [this] {
    RepoView *view = this->view();
    git::Repository repo = view->repo();
    UpdateSubmodulesDialog *dialog = new UpdateSubmodulesDialog(repo, view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      view->updateSubmodules(dialog->submodules(), dialog->recursive(),
                             dialog->init());
    });

    dialog->open();
  });

  submodule->addSeparator();

  mOpenSubmodule = submodule->addMenu(tr("Open"));
  connect(mOpenSubmodule, &QMenu::aboutToShow, [this] {
    mOpenSubmodule->clear();

    // FIXME: Disabling the submenu doesn't actually work on Mac.
    MainWindow *win = qobject_cast<MainWindow *>(window());
    if (!win)
      return;

    RepoView *view = win->currentView();
    for (const git::Submodule &submodule : view->repo().submodules()) {
      QAction *action = mOpenSubmodule->addAction(submodule.name());
      connect(action, &QAction::triggered,
              [view, submodule] { view->openSubmodule(submodule); });
    }
  });

  // Stash
  QMenu *stash = addMenu(tr("Stash"));
  connect(stash, &QMenu::aboutToShow, this, &MenuBar::updateStash);

  mShowStashes = stash->addAction(tr("Show Stashes"));
  showStashesHotkey.use(mShowStashes);
  connect(mShowStashes, &QAction::triggered, [this] {
    RepoView *view = this->view();
    view->selectReference(view->repo().stashRef());
  });

  stash->addSeparator();

  mStash = stash->addAction(tr("Stash..."));
  stashHotkey.use(mStash);
  connect(mStash, &QAction::triggered, [this] { view()->promptToStash(); });

  mStashSelection = stash->addAction(tr("Stash Selection…"));
  mStashSelection->setObjectName("command.stashSelection");
  connect(mStashSelection, &QAction::triggered, this, [this] {
    QPointer<RepoView> current = view();
    if (!current || !current->commits().isEmpty() || current->repo().isBare()) return;
    const auto panel = current->findChild<DoubleTreeWidget *>();
    const auto paths = panel ? panel->selectedFiles() : QStringList();
    if (!paths.isEmpty()) current->promptToStashSelection(paths);
  });

  mStashPop = stash->addAction(tr("Pop Stash"));
  mStashPop->setObjectName("command.popStash");
  stashPopHotkey.use(mStashPop);
  connect(mStashPop, &QAction::triggered, [this] { view()->popStash(); });

  mStashApply = stash->addAction(tr("Apply Stash"));
  mStashApply->setObjectName("command.applyStash");
  connect(mStashApply, &QAction::triggered, this, [this] { RemoteActions::applyLatestStash(view()); });

  stash->addSeparator();
  mStashRename = stash->addAction(tr("Rename Stash…"));
  mStashRename->setObjectName("command.renameStash");
  connect(mStashRename, &QAction::triggered, this, [this] {
    if (auto current = view()) current->promptToRenameCurrentStash();
  });

  // History
  QMenu *historyMenu = addMenu(tr("History"));

  mPrev = historyMenu->addAction(tr("Back"));
  prevHotkey.use(mPrev);
  mPrev->setEnabled(false);
  connect(mPrev, &QAction::triggered, [this] { view()->history()->prev(); });

  mNext = historyMenu->addAction(tr("Forward"));
  nextHotkey.use(mNext);
  mNext->setEnabled(false);
  connect(mNext, &QAction::triggered, [this] { view()->history()->next(); });

  // Window
  QMenu *windowMenu = addMenu(tr("Window"));
  mFullScreen = windowMenu->addAction(tr("Full Screen"));
  mFullScreen->setObjectName("command.fullScreen");
  mFullScreen->setCheckable(true);
  mFullScreen->setShortcut(QKeySequence("F11"));
  connect(mFullScreen, &QAction::triggered, this, [this](bool checked) {
    auto win = window();
    win->setWindowState(checked ? win->windowState() | Qt::WindowFullScreen
                                : win->windowState() & ~Qt::WindowFullScreen);
  });
  windowMenu->addAction(mToggleMaximize);
  mHideView = windowMenu->addAction(tr("Hide View"));
  mHideView->setObjectName("command.hideView");
  connect(mHideView, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->hideView();
  });
  mOutputWindow = windowMenu->addAction(tr("Show Output Window"));
  mOutputWindow->setObjectName("command.outputWindow");
  connect(mOutputWindow, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->showOutputWindow();
  });
  mAttachOutput = windowMenu->addAction(tr("Attach Output"));
  mAttachOutput->setObjectName("command.attachOutput");
  connect(mAttachOutput, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->attachOutput();
  });
  windowMenu->addSeparator();
  mFocusRepositories = windowMenu->addAction(tr("Repositories"));
  mFocusRepositories->setObjectName("command.focusRepositories");
  mFocusRepositories->setShortcut(QKeySequence("Ctrl+Shift+1"));
  connect(mFocusRepositories, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->focusRepositories();
  });
  auto panelAction = [this, windowMenu](const QString &label, const QString &id,
                                        int number, RepoView::WorkspacePanel panel) {
    auto action = windowMenu->addAction(label);
    action->setObjectName("command.focus" + id);
    action->setShortcut(QKeySequence(QString("Ctrl+Shift+%1").arg(number)));
    connect(action, &QAction::triggered, this, [this, panel] {
      if (panel == RepoView::OutputPanel) {
        if (auto main = qobject_cast<MainWindow *>(window())) main->focusOutput();
      } else if (view()) view()->focusPanel(panel);
    });
    mPanelActions << action;
  };
  panelAction(tr("Branches"), "Branches", 2, RepoView::BranchesPanel);
  panelAction(tr("Files"), "Files", 3, RepoView::FilesPanel);
  panelAction(tr("Changes"), "Changes", 4, RepoView::ChangesPanel);
  panelAction(tr("Journal"), "Journal", 5, RepoView::JournalPanel);
  panelAction(tr("Commit"), "Commit", 6, RepoView::CommitPanel);
  panelAction(tr("Output"), "Output", 7, RepoView::OutputPanel);
  windowMenu->addSeparator();
  mResetPerspective = windowMenu->addAction(tr("Reset Perspective"));
  mResetPerspective->setObjectName("command.resetPerspective");
  connect(mResetPerspective, &QAction::triggered, this, [this] {
    if (auto main = qobject_cast<MainWindow *>(window())) main->resetPerspective();
  });
  windowMenu->addAction(workingLayout);
  windowMenu->addAction(historyLayout);
  windowMenu->addSeparator();
  mPrevTab = windowMenu->addAction(tr("Show Previous Tab"));
  prevTabHotkey.use(mPrevTab);
  connect(mPrevTab, &QAction::triggered, [this] {
    MainWindow *win = static_cast<MainWindow *>(window());
    TabWidget *tabs = win->tabWidget();
    int index = tabs->currentIndex();
    tabs->setCurrentIndex((index ? index : tabs->count()) - 1);
  });

  mNextTab = windowMenu->addAction(tr("Show Next Tab"));
  nextTabHotkey.use(mNextTab);
  connect(mNextTab, &QAction::triggered, [this] {
    MainWindow *win = static_cast<MainWindow *>(window());
    TabWidget *tabs = win->tabWidget();
    int index = tabs->currentIndex();
    tabs->setCurrentIndex((index == tabs->count() - 1) ? 0 : index + 1);
  });

  windowMenu->addSeparator();

  QAction *chooser = windowMenu->addAction(tr("Show Repository Chooser..."));
  chooserHotkey.use(chooser);
  connect(chooser, &QAction::triggered, &StartDialog::openSharedInstance);

  edit->addSeparator();
  QAction *preferences = edit->addAction(tr("Options..."));
  preferences->setObjectName("command.preferences");
  preferences->setMenuRole(QAction::PreferencesRole);
  preferencesHotkey.use(preferences);
  connect(preferences, &QAction::triggered,
          [] { SettingsDialog::openSharedInstance(); });

  // Help
  QMenu *help = addMenu(tr("Help"));
  QString name = QCoreApplication::applicationName();
  QAction *about = help->addAction(tr("About %1").arg(name));
  about->setMenuRole(QAction::AboutRole);
  connect(about, &QAction::triggered,
          [] { AboutDialog::openSharedInstance(); });

#ifdef ENABLE_UPDATE_OVER_GUI
  QAction *update = help->addAction(tr("Check For Updates..."));
  update->setMenuRole(QAction::ApplicationSpecificRole);
  connect(update, &QAction::triggered, Updater::instance(), &Updater::update);
#endif

  // Debug
  if (sDebugMenuVisible) {
    QMenu *debug = addMenu(tr("Debug"));
    QAction *abort = debug->addAction(tr("Abort"));
    connect(abort, &QAction::triggered, [] {
#ifdef Q_OS_WIN
      // Cause a crash.
      int *crash = nullptr;
      *crash = 0;
#endif

      ::abort();
    });

    debug->addSeparator();

    QAction *indexer = debug->addAction(tr("Log Indexer Progress"));
    indexer->setCheckable(true);
    indexer->setChecked(Index::isLoggingEnabled());
    connect(indexer, &QAction::triggered,
            [](bool checked) { Index::setLoggingEnabled(checked); });

    QAction *cred = debug->addAction(tr("Log Credential Helper"));
    cred->setCheckable(true);
    cred->setChecked(CredentialHelper::isLoggingEnabled());
    connect(cred, &QAction::triggered,
            [](bool checked) { CredentialHelper::setLoggingEnabled(checked); });

    QAction *remote = debug->addAction(tr("Log Remote Connection"));
    remote->setCheckable(true);
    remote->setChecked(git::Remote::isLoggingEnabled());
    connect(remote, &QAction::triggered,
            [](bool checked) { git::Remote::setLoggingEnabled(checked); });

    QAction *debugMessages = debug->addAction(tr("Log Debug Messages"));
    debugMessages->setCheckable(true);
    debugMessages->setChecked(Debug::isLogging());
    connect(debugMessages, &QAction::triggered,
            [](bool checked) { Debug::setLogging(checked); });

    debug->addSeparator();

    QAction *diffs = debug->addAction(tr("Load All Diffs"));
    connect(diffs, &QAction::triggered, [this] {
      if (MainWindow *win = qobject_cast<MainWindow *>(window())) {
        RepoView *view = win->currentView();
        CommitList *commits = view->commitList();
        QAbstractItemModel *model = commits->model();
        for (int i = 0; i < model->rowCount(); ++i) {
          commits->setCurrentIndex(model->index(i, 0));
          view->find(); // Force editors to load.
          QCoreApplication::processEvents();
        }
      }
    });

    QAction *walk = debug->addAction(tr("Walk Commits"));
    connect(walk, &QAction::triggered, [this] {
      if (MainWindow *win = qobject_cast<MainWindow *>(window())) {
        git::RevWalk walker = win->currentView()->repo().walker();
        while (git::Commit commit = walker.next())
          (void)commit;
      }
    });
  }

  // Respond to window activation.
  connect(qApp, &QApplication::focusChanged, this, &MenuBar::update);
}

void MenuBar::update() {
  updateFile();
  updateSave();
  updateUndoRedo();
  updateCutCopyPaste();
  updateSelectAll();
  updateFind();
  updateView();
  updateRepository();
  updateRemote();
  updateBranch();
  updateSubmodules();
  updateStash();
  updateHistory();
  updateWindow();
}

void MenuBar::updateFile() { mClose->setEnabled(QApplication::activeWindow()); }

void MenuBar::updateSave() {
  EditorWindow *win = qobject_cast<EditorWindow *>(window());
  mSave->setEnabled(win && win->widget()->editor()->modify());
}

void MenuBar::updateUndoRedo() {
  mUndo->setEnabled(false);
  mRedo->setEnabled(false);

  QWidget *widget = QApplication::focusWidget();
  if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
    mUndo->setEnabled(editor->canUndo());
    mRedo->setEnabled(editor->canRedo());
  } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
    mUndo->setEnabled(editor->document()->isUndoAvailable());
    mRedo->setEnabled(editor->document()->isRedoAvailable());
  } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
    mUndo->setEnabled(editor->isUndoAvailable());
    mRedo->setEnabled(editor->isRedoAvailable());
  }
}

void MenuBar::updateCutCopyPaste() {
  mCut->setEnabled(false);
  mCopy->setEnabled(false);
  mPaste->setEnabled(false);
  mFindSelection->setEnabled(false);

  QWidget *widget = QApplication::focusWidget();
  bool canPaste = !QApplication::clipboard()->text().isEmpty();
  if (TextEditor *editor = qobject_cast<TextEditor *>(widget)) {
    mCut->setEnabled(!editor->selectionEmpty() && !editor->readOnly());
    mCopy->setEnabled(!editor->selectionEmpty());
    mPaste->setEnabled(canPaste && editor->canPaste());
    mFindSelection->setEnabled(!editor->selectionEmpty());
  } else if (QTextEdit *editor = qobject_cast<QTextEdit *>(widget)) {
    bool selection = editor->textCursor().hasSelection();
    mCut->setEnabled(selection && !editor->isReadOnly());
    mCopy->setEnabled(selection);
    mPaste->setEnabled(canPaste && !editor->isReadOnly());
    mFindSelection->setEnabled(selection);
  } else if (QLineEdit *editor = qobject_cast<QLineEdit *>(widget)) {
    mCut->setEnabled(editor->hasSelectedText());
    mCopy->setEnabled(editor->hasSelectedText());
    mPaste->setEnabled(canPaste);
    mFindSelection->setEnabled(editor->hasSelectedText());
  } else if (LogView *logView = qobject_cast<LogView *>(widget)) {
    (void)logView; // unused
    mCopy->setEnabled(true);
  } else {
    mCopy->setEnabled(qobject_cast<ReferenceView *>(widget) || qobject_cast<CommitList *>(widget) ||
        qobject_cast<TreeView *>(widget) || (widget && widget->property("clipboardPathRole").isValid()));
  }
}

void MenuBar::updateSelectAll() {
  QWidget *widget = QApplication::focusWidget();
  mSelectAll->setEnabled(qobject_cast<TextEditor *>(widget) ||
                         qobject_cast<QTextEdit *>(widget) ||
                         qobject_cast<QLineEdit *>(widget) || qobject_cast<QAbstractItemView *>(widget));
}

void MenuBar::updateFind() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  EditorWindow *editor = qobject_cast<EditorWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  bool empty = FindWidget::text().isEmpty();
  mFind->setEnabled(view || editor);
  mFindNext->setEnabled((view || editor) && !empty);
  mFindPrevious->setEnabled((view || editor) && !empty);
}

void MenuBar::updateView() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  mRefresh->setEnabled(view);
  mToggleNavigation->setEnabled(win);
  mToggleNavigation->setChecked(win && win->isSideBarVisible());
  for (auto action : mFileFilterActions) action->setEnabled(view && view->commits().isEmpty());
  mToggleLog->setEnabled(view);
  mToggleMaximize->setEnabled(view);
  mToggleMaximize->setChecked(win && win->isPanelMaximized());
  mToggleMaximize->setText(win && win->isPanelMaximized() ? tr("Restore View") : tr("Maximize View"));
  for (auto name : {"command.main", "command.history"})
    findChild<QAction *>(name)->setEnabled(view);
  findChild<QAction *>("command.main")->setChecked(view && view->workspaceLayout() == RepoView::WorkingTreeLayout);
  findChild<QAction *>("command.history")->setChecked(view && view->workspaceLayout() == RepoView::HistoryLayout);
  mFullScreen->setChecked(window()->isFullScreen());

  if (!view)
    return;

  mToggleLog->setText(view->isLogVisible() ? tr("Hide Log") : tr("Show Log"));
}

void MenuBar::updateRepository() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  if (win) win->toolBar()->updateRepository();
  mConfigureRepository->setEnabled(view);
  mWorktrees->setEnabled(view);
  mRecoverCommits->setEnabled(view);
  mCommit->setEnabled(view && view->isCommitEnabled());
  mStageAll->setEnabled(view && view->isStageEnabled());
  mUnstageAll->setEnabled(view && view->isUnstageEnabled());
  mIndexEditor->setEnabled(view && !view->repo().isBare());
  mAmendCommit->setEnabled(view);
  mUndoLastCommit->setEnabled(view && !view->repo().isBare() && view->repo().head().isValid());
  mRecoverIndex->setEnabled(view && !view->repo().isBare());
  mReset->setEnabled(view && !view->repo().isBare() && view->repo().head().isValid());

  bool lfs = view && view->repo().lfsIsInitialized();
  mLfsUnlock->setEnabled(lfs);
  mLfsInitialize->setEnabled(view && !lfs);
}

void MenuBar::updateFileCommands() {
  const auto current = view();
  const auto panel = current ? current->findChild<DoubleTreeWidget *>() : nullptr;
  const auto files = panel ? panel->selectedFiles() : QStringList();
  for (auto action : mFileCommands) action->setEnabled(false);
  if (!current || files.isEmpty() || panel->isLoadingDiff()) return;
  FileContextMenu context(current, files, current->repo().index(), current,
                          panel->isWorkingTreeComparison());
  for (auto action : mFileCommands) {
    const auto source = context.findChild<QAction *>(action->data().toString());
    action->setEnabled(source && source->isEnabled());
  }
}

void MenuBar::updateRemote() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  mConfigureRemotes->setEnabled(view);
  mFetch->setEnabled(view);
  mFetchAll->setEnabled(view);
  mPull->setEnabled(view && !view->repo().isBare());
  mPush->setEnabled(view);
  mFetchFrom->setEnabled(view);
  mFetchMore->setEnabled(view && !view->repo().remotes().isEmpty());
  mSetDepth->setEnabled(view && !view->repo().remotes().isEmpty() && git::Remote::supportsFetchDepth());
  mSynchronize->setEnabled(view && !view->repo().isBare());
  mPullFrom->setEnabled(view);
  mPushTo->setEnabled(view);
  for (auto action : mSubtreeActions) action->setEnabled(view && !view->repo().isBare());
}

void MenuBar::updateBranch() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  mConfigureBranches->setEnabled(view);

  git::Reference ref = view ? view->reference() : git::Reference();
  git::Reference head = view ? view->repo().head() : git::Reference();
  mCheckoutCurrent->setEnabled(ref.isValid() && head.isValid() &&
                               ref.qualifiedName() != head.qualifiedName());
  mCheckout->setEnabled(head.isValid() && !view->repo().isBare());
  mRenameBranch->setEnabled(ref.isValid() && ref.isLocalBranch());
  mNewBranch->setEnabled(head.isValid());

  mMerge->setEnabled(head.isValid());
  mRebase->setEnabled(head.isValid());
  mInteractiveRebase->setEnabled(view && !view->repo().isBare() && (head.isValid() || view->nativeInteractiveRebaseActive()));
  mBisect->setEnabled(view && !view->repo().isBare() && head.isValid());
  mContinueRebase->setEnabled(view && view->rebaseOngoing());
  mStepRebase->setEnabled(view && view->nativeInteractiveRebaseActive());
  const auto selected = view ? view->commits() : QList<git::Commit>();
  const bool replayAvailable = view && !view->repo().isBare() && !selected.isEmpty() &&
      view->repo().state() == GIT_REPOSITORY_STATE_NONE && !view->nativeReplayActive() &&
      !view->nativeInteractiveRebaseActive() && !view->hasSubtreeIntegrationPending();
  mCherryPick->setEnabled(replayAvailable);
  mRevert->setEnabled(replayAvailable);
  const bool editableHistory = view && head.isValid() && head.isLocalBranch() &&
      !view->repo().isBare() && view->repo().state() == GIT_REPOSITORY_STATE_NONE &&
      !view->hasSubtreeIntegrationPending();
  for (auto action : mHistoryActions)
    action->setEnabled(editableHistory &&
        (action->data().toString() == "squash" ? selected.size() >= 2 : selected.size() == 1));
  mSquash->setEnabled(head.isValid());

  bool merging = false;
  QString text = tr("Merge");
  if (view) {
    switch (view->repo().state()) {
      case GIT_REPOSITORY_STATE_MERGE:
        merging = true;
        break;

      case GIT_REPOSITORY_STATE_REVERT:
      case GIT_REPOSITORY_STATE_REVERT_SEQUENCE:
        merging = true;
        text = tr("Revert");
        break;

      case GIT_REPOSITORY_STATE_CHERRYPICK:
      case GIT_REPOSITORY_STATE_CHERRYPICK_SEQUENCE:
        merging = true;
        text = tr("Cherry-pick");
        break;

      case GIT_REPOSITORY_STATE_REBASE:
      case GIT_REPOSITORY_STATE_REBASE_INTERACTIVE:
      case GIT_REPOSITORY_STATE_REBASE_MERGE:
        text = tr("Rebase");
        break;
    }
  }

  git::Branch headBranch = head;
  const bool nativeRebase = view && view->nativeInteractiveRebaseActive();
  const bool subtreePending = view && view->hasSubtreeIntegrationPending();
  if (nativeRebase) text = tr("Rebase");
  else if (subtreePending) text = tr("Subtree Integration");
  mAbort->setText(tr("Abort %1").arg(text));
  mAbort->setEnabled(nativeRebase || subtreePending || (headBranch.isValid() && merging));
}

void MenuBar::updateSubmodules() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  QList<git::Submodule> submodules =
      view ? view->repo().submodules() : QList<git::Submodule>();

  mConfigureSubmodules->setEnabled(view);
  mUpdateSubmodules->setEnabled(!submodules.isEmpty());
  mInitSubmodules->setEnabled(!submodules.isEmpty());

  // FIXME: This doesn't actually work on Mac.
  mOpenSubmodule->setEnabled(!submodules.isEmpty());
}

void MenuBar::updateStash() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  bool stash = view && view->repo().stashRef().isValid();
  mShowStashes->setEnabled(stash);
  mStash->setEnabled(view && view->canStashChanges());
  mStashPop->setEnabled(stash);
  mStashApply->setEnabled(stash && !view->repo().isBare());
  const auto files = view ? view->findChild<DoubleTreeWidget *>() : nullptr;
  mStashSelection->setEnabled(view && !view->repo().isBare() && view->commits().isEmpty() &&
                              files && !files->selectedFiles().isEmpty());
  mStashRename->setEnabled(view && view->selectedStash().isValid());
}

void MenuBar::updateHistory() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  RepoView *view = win ? win->currentView() : nullptr;
  mPrev->setEnabled(view && view->history()->hasPrev());
  mNext->setEnabled(view && view->history()->hasNext());
}

void MenuBar::updateWindow() {
  MainWindow *win = qobject_cast<MainWindow *>(window());
  mHideView->setEnabled(win && win->canHideView());
  mOutputWindow->setEnabled(win && win->currentView());
  mAttachOutput->setEnabled(win && win->isOutputDetached());
  mFocusRepositories->setEnabled(win);
  for (auto action : mPanelActions) action->setEnabled(win && win->currentView());
  mResetPerspective->setEnabled(win && win->currentView());
  mPrevTab->setEnabled(win && win->count() > 1);
  mNextTab->setEnabled(win && win->count() > 1);
}

QWidget *MenuBar::window() const {
  QWidget *parent = parentWidget();
  return parent ? parent : QApplication::activeWindow();
}

RepoView *MenuBar::view() const {
  return static_cast<MainWindow *>(window())->currentView();
}

QList<RepoView *> MenuBar::views() const {
  MainWindow *win = static_cast<MainWindow *>(window());

  QList<RepoView *> repos;
  for (int i = 0; i < win->count(); i++) {
    repos.append(win->view(i));
  }
  return repos;
}

void MenuBar::setDebugMenuVisible(bool visible) { sDebugMenuVisible = visible; }
bool MenuBar::isDebugMenuVisible() { return sDebugMenuVisible; }

MenuBar *MenuBar::instance(QWidget *widget) {
#ifdef Q_OS_MAC
  static MenuBar *instance = nullptr;
  if (!instance)
    instance = new MenuBar;
  return instance;
#else
  Q_ASSERT(widget);

  QMainWindow *window = nullptr;
  for (auto parent = widget; parent && !window; parent = parent->parentWidget())
    window = qobject_cast<QMainWindow *>(parent);
  if (!window)
    return nullptr;

  if (!qobject_cast<MenuBar *>(window->menuBar()))
    window->setMenuBar(new MenuBar(window));

  return static_cast<MenuBar *>(window->menuBar());
#endif
}

bool MenuBar::isMaximized() { return mToggleMaximize->isChecked(); }

void MenuBar::registerActions(QWidget *parent) const {
  parent->addActions(actions());
}

QList<QPair<QString, QAction *>> MenuBar::toolbarCommands() const {
  return {{"fetch", mFetch}, {"fetchAll", mFetchAll}, {"pull", mPull},
          {"push", mPush}, {"checkout", mCheckout}, {"newBranch", mNewBranch},
          {"merge", mMerge}, {"rebase", mRebase}, {"interactiveRebase", mInteractiveRebase},
          {"bisect", mBisect},
          {"stepRebase", mStepRebase},
          {"modifyCommit", mHistoryActions[0]}, {"splitCommit", mHistoryActions[1]},
          {"editCommitMessage", mHistoryActions[2]}, {"editCommitAuthor", mHistoryActions[3]},
          {"squashCommits", mHistoryActions[4]},
          {"subtreeAdd", mSubtreeActions[0]}, {"subtreePull", mSubtreeActions[1]},
          {"subtreeSplit", mSubtreeActions[2]}, {"subtreePush", mSubtreeActions[3]},
          {"stageAll", mStageAll},
          {"conflictSolver", mFileCommands.value("conflictSolver")},
          {"blame", mFileCommands.value("blame")}, {"ignore", mFileCommands.value("ignore")},
          {"cherryPick", mCherryPick}, {"revert", mRevert},
          {"unstageAll", mUnstageAll}, {"amend", mAmendCommit},
          {"indexEditor", mIndexEditor}, {"reset", mReset},
          {"stash", mStash}, {"applyStash", mStashApply}, {"popStash", mStashPop},
          {"stashSelection", mStashSelection}, {"renameStash", mStashRename},
          {"sync", mSynchronize}, {"fetchMore", mFetchMore}, {"setDepth", mSetDepth},
          {"recoverStaging", mRecoverIndex}, {"refresh", mRefresh},
          {"output", mToggleLog},
          {"main", findChild<QAction *>("command.main")},
          {"history", findChild<QAction *>("command.history")}};
}
