//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "FileContextMenu.h"
#include "DialogParent.h"
#include "RepoView.h"
#include "MainWindow.h"
#include "IgnoreDialog.h"
#include "ConflictSolverDialog.h"
#include "conf/Settings.h"
#include "Debug.h"
#include "dialogs/SettingsDialog.h"
#include "git/Diff.h"
#include "git/Index.h"
#include "git/WorkingTreeFiles.h"
#include "git/WorkingFileOperations.h"
#include "log/LogEntry.h"
#include <QFutureWatcher>
#include <QtConcurrent>
#include <algorithm>
#include "git/Tree.h"
#include "host/Repository.h"
#include "tools/EditTool.h"
#include "tools/ShowTool.h"
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QFileDialog>
#include <QDesktopServices>
#include <QFileInfo>
#include <QInputDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QVBoxLayout>
#include <qfileinfo.h>

namespace {

using WorkingSnapshot = git::WorkingFileSnapshot;
using WorkingResult = git::WorkingFileResult;
struct PreparedWorkingFiles { QList<WorkingSnapshot> snapshots; QString error; };

void workingFileError(RepoView *view, const QString &title, const QString &error) {
  view->addLogEntry(FileContextMenu::tr("Working files"), title)->addEntry(LogEntry::Error, error);
  if (!qobject_cast<MainWindow *>(view->window()))
    MainWindow::showOperationError(view, title, error, view->repo().workdir().path());
}

void inspectWorkingFiles(QPointer<RepoView> view, const QStringList &paths, const QString &title,
                         const std::function<void(const QList<WorkingSnapshot> &)> &ready) {
  if (!view) return;
  const auto root = view->repo().workdir().path();
  auto watcher = new QFutureWatcher<PreparedWorkingFiles>(view);
  QObject::connect(watcher, &QFutureWatcher<PreparedWorkingFiles>::finished, view, [view, watcher, title, ready] {
    const auto prepared = watcher->result(); watcher->deleteLater();
    if (!view) return;
    if (!prepared.error.isEmpty()) { workingFileError(view, title, prepared.error); return; }
    ready(prepared.snapshots);
  });
  watcher->setFuture(QtConcurrent::run([root, paths] {
    PreparedWorkingFiles result;
    for (const auto &path : paths) {
      const auto inspected = git::WorkingFileOperations::inspect(root, path);
      if (!inspected.ok()) { result.error = path + ": " + inspected.error; return result; }
      result.snapshots << inspected.snapshot;
    }
    return result;
  }));
}

void applyWorkingOperation(QPointer<RepoView> view, const QString &title, bool indexChanged,
                            const std::function<WorkingResult()> &operation) {
  if (!view) return;
  QPointer<LogEntry> entry = view->addLogEntry(FileContextMenu::tr("Working files"), title);
  entry->setBusy(true);
  auto watcher = new QFutureWatcher<WorkingResult>(view);
  QObject::connect(watcher, &QFutureWatcher<WorkingResult>::finished, view, [view, watcher, entry, title, indexChanged] {
    const auto result = watcher->result(); watcher->deleteLater();
    if (entry) entry->setBusy(false);
    if (!view) return;
    if (!result.ok()) {
      auto description = result.failedPath.isEmpty() ? result.error : result.failedPath + ": " + result.error;
      if (!result.changedPaths.isEmpty()) description += '\n' + FileContextMenu::tr("Successfully changed paths:\n%1").arg(result.changedPaths.join('\n'));
      if (!result.recoveryPath.isEmpty()) description += '\n' + FileContextMenu::tr("The moved file remains at '%1'; its original index entry was kept. Review both paths before staging.").arg(result.recoveryPath);
      workingFileError(view, title, description);
    } else if (entry) entry->addEntry(FileContextMenu::tr("Completed. %n path(s) changed.", nullptr, result.changedPaths.size()));
    if (!result.changedPaths.isEmpty()) {
      if (indexChanged) emit view->repo().notifier()->indexChanged(result.changedPaths, false);
      emit view->repo().notifier()->workdirChanged();
      view->refresh(true);
    }
  });
  watcher->setFuture(QtConcurrent::run(operation));
}

void promptMove(QPointer<RepoView> view, const QString &path) {
  const auto title = FileContextMenu::tr("Move or Rename");
  inspectWorkingFiles(view, {path}, title, [view, title](const QList<WorkingSnapshot> &snapshots) {
    if (!view || snapshots.isEmpty()) return;
    const auto snapshot = snapshots.first();
    auto dialog = new QInputDialog(operationDialogParent(view));
    dialog->setObjectName("MoveRenameDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    dialog->setLabelText(snapshot.tracked
        ? FileContextMenu::tr("New path relative to this repository:\nThe working file and its staged version move separately. Other staging is kept; existing targets are never overwritten.")
        : FileContextMenu::tr("New path relative to this repository:\nThis untracked file will move without staging. Existing targets are never overwritten."));
    dialog->setTextValue(snapshot.path);
    if (auto input = dialog->findChild<QLineEdit *>()) input->setObjectName("MoveRenameTarget");
    dialog->setOkButtonText(FileContextMenu::tr("Move"));
    QObject::connect(dialog, &QInputDialog::textValueSelected, view, [view, title, snapshot](const QString &target) {
      applyWorkingOperation(view, title, snapshot.tracked, [snapshot, target] { return git::WorkingFileOperations::move(snapshot, target); });
    });
    dialog->open();
  });
}

void promptLineEndings(QPointer<RepoView> view, const QStringList &paths) {
  const auto title = FileContextMenu::tr("Fix Line-Endings");
  inspectWorkingFiles(view, paths, title, [view, title](const QList<WorkingSnapshot> &snapshots) {
    if (!view || snapshots.isEmpty()) return;
    for (const auto &s : snapshots) {
      QByteArray converted; QString error;
      if (!git::WorkingFileOperations::convertedLineEndings(s, git::WorkingFileOperations::LF, converted, error)) {
        workingFileError(view, title, error); return;
      }
    }
    auto dialog = new QDialog(view);
    dialog->setObjectName("FixLineEndingsDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(title);
    auto layout = new QVBoxLayout(dialog);
    auto explanation = new QLabel(FileContextMenu::tr("Only working-file line endings will change. BOM, encoding, other content and the final-newline state are preserved. The index stays unchanged; stage these changes separately."), dialog);
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto files = new QListWidget(dialog);
    for (const auto &s : snapshots) files->addItem(s.path);
    files->setSelectionMode(QAbstractItemView::NoSelection); layout->addWidget(files);
    auto ending = new QComboBox(dialog);
    ending->setObjectName("LineEndingMode");
    ending->addItem(FileContextMenu::tr("LF (Unix)"), int(git::WorkingFileOperations::LF));
    ending->addItem(FileContextMenu::tr("CRLF (Windows)"), int(git::WorkingFileOperations::CRLF));
    layout->addWidget(ending);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(FileContextMenu::tr("Convert Working Files"));
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::accepted, view, [view, title, snapshots, ending] {
      const auto mode = static_cast<git::WorkingFileOperations::LineEnding>(ending->currentData().toInt());
      applyWorkingOperation(view, title, false, [snapshots, mode] { return git::WorkingFileOperations::fixLineEndings(snapshots, mode); });
    });
    dialog->resize(560, 300); dialog->open();
  });
}

void warnRevisionNotFound(QWidget *parent, const QString &fragment,
                          const QString &file) {
  QString title = FileContextMenu::tr("Revision Not Found");
  QString text =
      FileContextMenu::tr("The selected file doesn't have a %1 revision.")
          .arg(fragment);
  QMessageBox msg(QMessageBox::Warning, title, text, QMessageBox::Ok, parent);
  msg.setInformativeText(file);
  msg.exec();
}

void handlePath(const git::Repository &repo, const QString &path,
                const git::Diff &diff, QStringList &modified,
                QStringList &untracked) {
  auto fullPath = repo.workdir().absoluteFilePath(path);
  Debug("FileContextMenu handlePath()" << path);

  if (QFileInfo(fullPath).isDir()) {
    auto dir = QDir(path);

    for (auto entry : QDir(fullPath).entryList(
             QDir::NoDotAndDotDot | QDir::Hidden | QDir::Dirs | QDir::Files)) {
      handlePath(repo, dir.filePath(entry), diff, modified, untracked);
    }

  } else {
    int index = diff.indexOf(path);
    if (index < 0)
      return;

    switch (diff.status(index)) {
      case GIT_DELTA_DELETED:
      case GIT_DELTA_MODIFIED:
        modified.append(path);
        break;

      case GIT_DELTA_UNTRACKED:
        untracked.append(path);
        break;

      case GIT_DELTA_UNMODIFIED: // fall through
      case GIT_DELTA_ADDED:      // fall through
      case GIT_DELTA_RENAMED:    // fall through
      case GIT_DELTA_COPIED:     // fall through
      case GIT_DELTA_IGNORED:    // fall through
      case GIT_DELTA_TYPECHANGE: // fall through
      case GIT_DELTA_UNREADABLE: // fall through
      case GIT_DELTA_CONFLICTED: // fall through
        break;
    }
  }
}

} // namespace

FileContextMenu::FileContextMenu(RepoView *view, const QStringList &files,
                                 const git::Index &index, QWidget *parent, bool workingTreeContext)
    : QMenu(parent), mView(view), mFiles(files),
      mContextDiff(workingTreeContext ? view->workingTreeDiff() : view->diff()),
      mWorkingContext(workingTreeContext || view->commits().isEmpty()) {
  // Show diff and merge tools for the currently selected diff.
  git::Diff diff = mContextDiff;
  git::Repository repo = view->repo();

  if (mWorkingContext && !repo.isBare() && !files.isEmpty()) {
    QPointer<RepoView> owner(view);
    if (files.size() == 1) {
      auto move = addAction(tr("Move or Rename…"), this, [owner, path = files.first()] { promptMove(owner, path); });
      move->setObjectName("file.moveRename");
    }
    auto endings = addAction(tr("Fix Line-Endings…"), this, [owner, files] { promptLineEndings(owner, files); });
    endings->setObjectName("file.fixLineEndings");
  }

  if (mWorkingContext && files.size() == 1 && !repo.isBare() &&
      !QFileInfo(repo.workdir().filePath(files.first())).isDir()) {
    auto editor = addAction(tr("Index Editor…"), this, [view, path = files.first()] {
      view->openIndexEditor(path);
    });
    editor->setObjectName("file.indexEditor");
  }

  if (mWorkingContext) addIndexFlagsActions(files);
  if (files.size() == 1) {
    const auto path = files.first();
    const auto commits = view->commits();
    const auto commit = !mWorkingContext && commits.size() == 1 ? commits.first() : git::Commit();
    const auto blob = commit.isValid() ? commit.blob(path) : git::Blob();
    const auto workingFile = QFileInfo(repo.workdir().filePath(path));
    auto blame = addAction(tr("Blame"), this, [owner = QPointer<RepoView>(view), path, blob, commit] {
      if (owner) owner->openEditor(path, -1, blob, commit);
    });
    blame->setObjectName("file.blame");
    blame->setEnabled(commit.isValid() ? blob.isValid() && !blob.isBinary()
        : mWorkingContext && repo.index().isTracked(path) && workingFile.isFile());
    const int patchIndex = diff.isValid() ? diff.indexOf(path) : -1;
    if (mWorkingContext && patchIndex >= 0 && diff.status(patchIndex) == GIT_DELTA_CONFLICTED) {
      auto solver = addAction(tr("Conflict Solver"), this, [owner = QPointer<RepoView>(view), path] {
        if (!owner) return;
        auto dialog = new ConflictSolverDialog(owner->repo(), path, operationDialogParent(owner));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &ConflictSolverDialog::resolved, owner, [owner] { if (owner) owner->refresh(); });
        connect(dialog, &ConflictSolverDialog::workingSaved, owner, [owner] { if (owner) owner->refresh(); });
        dialog->open();
      });
      solver->setObjectName("file.conflictSolver");
    }
  }
  const bool supplemental = std::any_of(files.begin(), files.end(), [&diff](const auto &file) {
    if (!diff.isValid()) return true;
    if (diff.indexOf(file) >= 0) return false;
    for (int i = 0; i < diff.count(); ++i)
      if (diff.name(i).startsWith(file + "/")) return false;
    return true;
  });
  if (supplemental) {
    if (files.size() == 1) {
      const QString path = repo.workdir().filePath(files.first());
      auto open = addAction(tr("Open File"), this, [path] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
      });
      open->setEnabled(QFileInfo::exists(path));
      addAction(tr("Copy Relative Path"), this, [files] { QApplication::clipboard()->setText(files.first()); });
    }
    return;
  }
  if (!diff.isValid()) return;

  QList<ExternalTool *> showTools, editTools;
  for (const QString &file : files) {
    const auto path = repo.workdir().filePath(file);
    showTools.append(new ShowTool(path, this));
    editTools.append(new EditTool(path, this));
  }
  addExternalToolsAction(showTools);
  addExternalToolsAction(editTools);

  if (!isEmpty())
    addSeparator();

  QList<git::Commit> commits = view->commits();
  if (mWorkingContext) {
    handleUncommittedChanges(index, files);
  } else {
    handleCommits(commits, files);
  }

  // TODO: moving this into handleWorkingDirChanges()? Because
  // Locking committed files does not make sense or?
  // LFS
  if (repo.lfsIsInitialized()) {
    addSeparator();

    bool locked = false;
    for (const QString &file : files) {
      if (repo.lfsIsLocked(file)) {
        locked = true;
        break;
      }
    }

    addAction(locked ? tr("Unlock") : tr("Lock"),
              [view, files, locked] { view->lfsSetLocked(files, !locked); });
  }

  // Add single selection actions.
  if (files.size() == 1) {
    addSeparator();

    // Copy File Name
    QDir dir = repo.workdir();
    QString file = files.first();
    QString rel = QDir::toNativeSeparators(file);
    QString abs = QDir::toNativeSeparators(dir.filePath(file));
    QString name = QFileInfo(file).fileName();
    QMenu *copy = addMenu(tr("Copy File Name"));
    if (!name.isEmpty() && name != file) {
      copy->addAction(name,
                      [name] { QApplication::clipboard()->setText(name); });
    }
    copy->addAction(rel, [rel] { QApplication::clipboard()->setText(rel); });
    copy->addAction(abs, [abs] { QApplication::clipboard()->setText(abs); });

    addSeparator();

    // History
    addAction(tr("Filter History"), [view, file] { view->setPathspec(file); });

    // Navigate
    QMenu *navigate = addMenu(tr("Navigate to"));
    QAction *nextAct = navigate->addAction(tr("Next Revision"));
    connect(nextAct, &QAction::triggered, [view, file] {
      if (git::Commit next = view->nextRevision(file)) {
        view->selectCommit(next, file);
      } else {
        warnRevisionNotFound(view, tr("next"), file);
      }
    });

    QAction *prevAct = navigate->addAction(tr("Previous Revision"));
    connect(prevAct, &QAction::triggered, [view, file] {
      if (git::Commit prev = view->previousRevision(file)) {
        view->selectCommit(prev, file);
      } else {
        warnRevisionNotFound(view, tr("previous"), file);
      }
    });

    if (index.isValid() && index.isStaged(file)) {
      addSeparator();

      // Executable
      git_filemode_t mode = index.mode(file);
      bool exe = (mode == GIT_FILEMODE_BLOB_EXECUTABLE);
      QString exeName = exe ? tr("Unset Executable") : tr("Set Executable");
      QAction *exeAct = addAction(exeName, [index, file, exe] {
        git::Index(index).setMode(file, exe ? GIT_FILEMODE_BLOB
                                            : GIT_FILEMODE_BLOB_EXECUTABLE);
      });

      exeAct->setEnabled(exe || mode == GIT_FILEMODE_BLOB);
    }
  }
}

void FileContextMenu::handleUncommittedChanges(const git::Index &index,
                                               const QStringList &files) {
  git::Diff diff = mContextDiff;
  git::Repository repo = mView->repo();
  const auto view = mView;
  if (index.isValid()) {
    // Stage/Unstage
    QAction *stage = addAction(tr("Stage"), [index, files] {
      git::Index(index).setStaged(files, true);
    });
    stage->setObjectName("file.stage");

    QAction *unstage = addAction(tr("Unstage"), [index, files] {
      git::Index(index).setStaged(files, false);
    });
    unstage->setObjectName("file.unstage");

    int staged = 0;
    int unstaged = 0;
    for (const QString &file : files) {
      switch (index.isStaged(file)) {
        case git::Index::Disabled:
          break;

        case git::Index::Unstaged:
          ++unstaged;
          break;

        case git::Index::PartiallyStaged:
          ++staged;
          ++unstaged;
          break;

        case git::Index::Staged:
          ++staged;
          break;

        case git::Index::Conflicted:
          // FIXME: Resolve conflicts?
          break;
      }
    }

    stage->setEnabled(unstaged > 0);
    unstage->setEnabled(staged > 0);

    addSeparator();
  }

  // Discard
  QStringList modified;
  QStringList untracked;
  // copied from DiffTreeModel.cpp
  // handle submodules
  auto s = repo.submodules();
  QList<git::Submodule> submodules;
  QStringList filePatches;
  for (auto trackedPatch : files) {
    bool is_submodule = false;
    for (auto submodule : s) {
      if (submodule.path() == trackedPatch) {
        is_submodule = true;
        submodules.append(submodule);
        break;
      }
    }
    if (!is_submodule)
      filePatches.append(trackedPatch);
  }

  // handle files not submodules
  for (const QString &file : filePatches) {
    handlePath(repo, file, diff, modified, untracked);
  }

  QAction *discard =
      addAction(tr("Discard Changes"), [view, files, modified, submodules] {
        if (submodules.isEmpty() || files.size() != submodules.size()) { view->promptToDiscardFiles(files); return; }
        QMessageBox *dialog =
            new QMessageBox(QMessageBox::Warning, tr("Discard Changes?"),
                            tr("Are you sure you want to discard changes in "
                               "the selected files?"),
                            QMessageBox::Cancel, operationDialogParent(view));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setInformativeText(tr("This action cannot be undone."));
        QString detailedText = modified.join('\n');
        for (const auto &s : submodules)
          detailedText += s.path() + " " + tr("(Submodule)") + "\n";
        dialog->setDetailedText(detailedText);

        // Expand the Show Details
        for (QAbstractButton *button : dialog->buttons()) {
          if (dialog->buttonRole(button) == QMessageBox::ActionRole) {
            button->click(); // click it to expand the text
            break;
          }
        }

        QString text = tr("Discard Changes");
        QPushButton *discard = dialog->addButton(text, QMessageBox::AcceptRole);
        discard->setObjectName("DiscardButton");
        connect(discard, &QPushButton::clicked, [view, modified, submodules] {
          git::Repository repo = view->repo();
          int strategy = GIT_CHECKOUT_FORCE;
          if (modified.count() &&
              !repo.checkout(git::Commit(), nullptr, modified, strategy)) {
            QString text = tr("%1 files").arg(modified.size());
            LogEntry *parent = view->addLogEntry(text, tr("Discard"));
            view->error(parent, tr("discard"), text);
          }
          view->updateSubmodules(submodules, true, false, true);

          if (submodules.isEmpty())
            view->refresh();
        });

        dialog->open();
      });
  discard->setEnabled(mWorkingContext && (!files.isEmpty() || submodules.count()));
  discard->setObjectName("file.discard");

  QAction *remove = addAction(tr("Remove Untracked Files"),
                              [view, untracked] { view->clean(untracked); });
  remove->setObjectName("RemoveAction");
  remove->setEnabled(!untracked.isEmpty());

  // Ignore
  QAction *ignore = addAction(tr("Ignore"));
  ignore->setObjectName("IgnoreAction");
  connect(ignore, &QAction::triggered, this, &FileContextMenu::ignoreFile);
  for (const QString &file : files) {
    int index = diff.indexOf(file);
    if (index < 0)
      continue;

    if (diff.status(index) != GIT_DELTA_UNTRACKED) {
      ignore->setEnabled(false);
      break;
    }
  }
}

void FileContextMenu::handleCommits(const QList<git::Commit> &commits,
                                    const QStringList &files) {
  // because this might not live anymore
  // when the lambdas are handled
  const auto view = mView;
  git::Repository repo = view->repo();

  QPointer<RepoView> owner(view);
  const auto source = commits.size() == 1 ? commits.first().id().toString() : QString();
  auto selectedChanges = addAction(tr("Cherry-pick Selected Changes…"), this, [owner, source, files] {
    if (owner) owner->openHistoricalChanges(source, files);
  });
  selectedChanges->setObjectName("file.cherryPickSelectedChanges");
  selectedChanges->setEnabled(!repo.isBare() && !source.isEmpty() && !files.isEmpty());
  if (commits.size() != 1) selectedChanges->setToolTip(tr("Select one source commit to apply its selected parent-to-commit changes."));

  // Checkout
  QAction *checkout = addAction(tr("Checkout"), [view, files] {
    view->checkout(view->commits().first(), files);
  });

  // Checkout to ...
  QAction *checkoutTo =
      addAction(tr("Save Selected Version as ..."), [this, view, files] {
        QFileDialog d(this); // TODO: this might not live anymore??
        d.setFileMode(QFileDialog::FileMode::Directory);
        d.setOption(QFileDialog::ShowDirsOnly);
        d.setWindowTitle(tr("Select new file directory"));
        if (d.exec()) {
          const auto folder = d.selectedFiles().first();
          const auto save =
              view->addLogEntry(tr("Saving files"),
                                tr("Saving files of selected version to disk"));
          for (const auto &file : files) {
            const auto saveFile = view->addLogEntry(
                tr("Save file %1").arg(file), "Save file", save);
            // assumption. file is a file not a folder!
            if (!exportFile(view, folder, file))
              view->error(saveFile, "save file", file, tr("Invalid Blob"));
          }
        }
        return true;
      });

  QAction *open = addAction(tr("Open this version"), [this, view, files] {
    QString folder = QDir::tempPath();
    const auto &file = files.first();
    auto filename = file.split("/").last();

    auto logentry =
        view->addLogEntry(tr("Opening file"), tr("Open %1").arg(filename));

    if (exportFile(view, folder, file))
      QDesktopServices::openUrl(QUrl::fromLocalFile(
          QFileInfo(folder + "/" + filename).absoluteFilePath()));
    else
      view->error(logentry, tr("open file"), filename, tr("Blob is invalid."));
  });

  // should show a dialog to select an application
  // Don't forgett to uncomment "openWith->setEnabled(!isBare);" below
  //	QAction *openWith = addAction(tr("Open this Version with ..."),
  //[this,
  // view, files] { 	  QString folder = QDir::tempPath(); const auto&
  // file = files.first(); 	  auto filename = file.split("/").last();

  //	  auto logentry = view->addLogEntry(tr("Opening file with ..."),
  // tr("Open ") + filename);

  //	  if (exportFile(view, folder, file))
  //		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(folder
  //+
  //"/"
  //+ filename).absoluteFilePath())); 	  else
  // view->error(logentry, tr("open file"), filename, tr("Blob is
  // invalid."));
  //	});

  auto isBare = view->repo().isBare();
  const auto blob = view->commits().first().blob(files.first());
  checkout->setEnabled(!isBare);
  checkout->setToolTip(!isBare ? ""
                               : tr("Unable to checkout bare repositories"));
  checkoutTo->setEnabled(!isBare && blob.isValid());
  checkoutTo->setToolTip(!isBare ? ""
                                 : tr("Unable to checkout bare repositories"));
  open->setEnabled(!isBare && blob.isValid());
  open->setToolTip(!isBare ? ""
                           : tr("Unable to open files from bare repository"));
  // openWith->setEnabled(!isBare && blob.isValid());

  /* disable checkout if the file is already
   * in the current working directory */
  git::Commit commit = commits.first();
  for (const QString &file : files) {
    if (commit.tree().id(file) == repo.workdirId(file)) {
      checkout->setEnabled(false);
      checkout->setToolTip(
          tr("The file is already in the current working directory"));
      break;
    }
  }
}

void FileContextMenu::ignoreFile() {
  if (!mFiles.count())
    return;

  auto d = new IgnoreDialog(mFiles.join('\n'), parentWidget());
  d->setAttribute(Qt::WA_DeleteOnClose);

  auto *view = mView;
  connect(d, &QDialog::accepted, [d, view]() {
    auto ignore = d->ignoreText();
    if (!ignore.isEmpty())
      view->ignore(ignore);
  });

  d->open();
}

bool FileContextMenu::exportFile(const RepoView *view, const QString &folder,
                                 const QString &file) {
  const auto blob = view->commits().first().blob(file);
  if (!blob.isValid())
    return false;

  auto filename = file.split("/").last();
  QFile f(folder + "/" + filename);
  if (!f.open(QFile::ReadWrite))
    return false;

  f.write(blob.content());
  f.close();
  return true;
}

QAction *
FileContextMenu::addExternalToolsAction(const QList<ExternalTool *> &tools) {
  if (tools.isEmpty())
    return nullptr;

  // Add action.
  QAction *action = addAction(tools.first()->name(), [this, tools] {
    for (ExternalTool *tool : tools) {
      if (tool->start())
        return;

      QString kind;
      switch (tool->kind()) {
        case ExternalTool::Show:
          return;

        case ExternalTool::Edit:
          kind = tr("edit");
          break;

      }

      QString title = tr("External Tool Not Found");
      QString text = tr("Failed to execute external %1 tool.");
      QMessageBox::warning(this, title, text.arg(kind), QMessageBox::Ok);
      SettingsDialog::openSharedInstance(SettingsDialog::Tools);
    }
  });

  // Disable if any tools are invalid.
  for (ExternalTool *tool : tools) {
    if (!tool->isValid()) {
      action->setEnabled(false);
      break;
    }
  }
  return action->isEnabled() ? action : nullptr;
}

void FileContextMenu::addIndexFlagsActions(const QStringList &files) {
  auto repo = mView->repo();
  bool tracked = !files.isEmpty(), assumed = true, skipped = true;
  for (const auto &file : files) {
    tracked &= repo.index().isTracked(file);
    assumed &= repo.index().assumeUnchanged(file);
    skipped &= repo.index().skipWorktree(file);
  }
  auto menu = addMenu(tr("Index Flags"));
  menu->menuAction()->setObjectName("file.indexFlags");
  const auto addFlag = [this, menu, files, tracked](const QString &text, const QString &id,
                                                  git::WorkingTreeFiles::Flag flag, bool checked) {
    auto action = menu->addAction(text);
    action->setObjectName(id);
    action->setCheckable(true);
    action->setChecked(checked);
    action->setEnabled(tracked);
    auto view = mView;
    connect(action, &QAction::triggered, view, [view, files, flag](bool enabled) {
      const auto workdir = view->repo().workdir().path();
      auto watcher = new QFutureWatcher<QString>(view);
      connect(watcher, &QFutureWatcherBase::finished, view, [view, watcher] {
        const auto error = watcher->result();
        watcher->deleteLater();
        view->refresh();
        if (!error.isEmpty()) QMessageBox::warning(view, tr("Unable to Change Index Flags"), error);
      });
      watcher->setFuture(QtConcurrent::run([workdir, files, flag, enabled] {
        return git::WorkingTreeFiles::setFlag(workdir, files, flag, enabled);
      }));
    });
    return action;
  };
  addFlag(tr("Assume Unchanged"), "file.assumeUnchanged", git::WorkingTreeFiles::AssumeUnchanged, assumed)
      ->setToolTip(tr("Tell Git to assume the tracked working file matches the index. Clear this flag to detect edits again."));
  addFlag(tr("Skip Worktree"), "file.skipWorktree", git::WorkingTreeFiles::SkipWorktree, skipped)
      ->setToolTip(tr("Set Git's skip-worktree index bit. The file may be absent from the working tree; this does not change its staged content."));
}
