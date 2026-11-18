//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "DeleteBranchDialog.h"
#include "git/Branch.h"
#include "git/BranchDeletion.h"
#include "git/Config.h"
#include "git/Remote.h"
#include "log/LogEntry.h"
#include "ui/RemoteCallbacks.h"
#include "ui/RepoView.h"
#include "ui/MainWindow.h"
#include <QCheckBox>
#include <QApplication>
#include <QFutureWatcher>
#include <QPushButton>
#include <QPointer>
#include <QtConcurrent>

namespace {

const QString kBranchMergeFmt = "branch.%1.merge";

} // namespace

DeleteBranchDialog::DeleteBranchDialog(const git::Branch &branch,
                                       QWidget *parent)
    : QMessageBox(parent) {
  QString text = tr("Are you sure you want to delete local branch '%1'?");
  setWindowTitle(tr("Delete Branch?"));
  setText(text.arg(branch.name()));
  setStandardButtons(QMessageBox::Cancel);

  auto inspection = new QFutureWatcher<git::BranchDeletionSnapshot>(this);
  setInformativeText(tr("Checking branch and worktrees…"));
  connect(inspection, &QFutureWatcher<git::BranchDeletionSnapshot>::finished, this, [this, inspection, branch] {
  const auto reviewed = inspection->result(); inspection->deleteLater();
  setInformativeText({});
  if (!reviewed.error.isEmpty()) {
    setInformativeText(reviewed.error);
    return;
  }
  if (!reviewed.worktrees.isEmpty())
    setInformativeText(tr("This branch is checked out in a linked worktree:\n%1\n\nDeleting it also requires removing that worktree directory.")
                           .arg(reviewed.worktrees.join('\n')));

  git::Branch upstream = branch.upstream();
  if (upstream.isValid()) {
    QString text = tr("Also delete the upstream branch from its remote");
    setCheckBox(new QCheckBox(text, this));
  }

  QPushButton *remove = addButton(reviewed.worktrees.isEmpty() ? tr("Delete") : tr("Remove Worktree and Delete Branch"), QMessageBox::AcceptRole);
  connect(remove, &QPushButton::clicked, this, [this, branch, upstream, reviewed] {
    if (reviewed.dirty && QMessageBox::warning(this, tr("Discard Worktree Changes?"),
        tr("Permanently remove '%1', including all modified, untracked and ignored files? These files cannot be recovered by Git.")
            .arg(reviewed.worktrees.join('\n')), QMessageBox::Yes | QMessageBox::Cancel,
        QMessageBox::Cancel) != QMessageBox::Yes) return;

    const auto upstreamName = branch.repo().gitConfig().value<QString>(kBranchMergeFmt.arg(branch.name()));
    auto removal = new QFutureWatcher<git::BranchDeletionResult>(qApp);
    connect(removal, &QFutureWatcher<git::BranchDeletionResult>::finished, removal, [removal, branch, upstream, upstreamName, deleteUpstream = upstream.isValid() && checkBox()->isChecked(), parent = QPointer<QWidget>(parentWidget())] {
    const auto result = removal->result(); removal->deleteLater();
    const auto error = result.error;
    if (result.changed) {
      auto repo = branch.repo();
      emit repo.notifier()->referenceAboutToBeRemoved(branch);
      emit repo.notifier()->referenceRemoved(branch.name());
    }
    if (!error.isEmpty()) {
      MainWindow::showOperationError(parent, tr("Delete Branch"),
          tr("Unable to delete branch '%1': %2").arg(branch.name(), error), branch.repo().workdir().path());
      return;
    }
    if (deleteUpstream) {
      RepoView *view = RepoView::parentView(parent);
      if (!view) return;
      git::Repository repo = view->repo();

      QString name = upstream.name().section('/', 1);
      git::Remote remote = upstream.remote();
      QString remoteName = remote.name();
      QString text = tr("delete '%1' from '%2'").arg(name, remoteName);
      LogEntry *entry = view->addLogEntry(text, tr("Push"));
      QFutureWatcher<git::Result> *watcher =
          new QFutureWatcher<git::Result>(view);
      RemoteCallbacks *callbacks =
          new RemoteCallbacks(RemoteCallbacks::Send, entry, remote.url(),
                              remoteName, watcher, repo);

      entry->setBusy(true);
      QStringList refspecs(QString(":%1").arg(upstreamName));
      git::Result (git::Remote::*push)(
          git::Remote::Callbacks *, const QStringList &) = &git::Remote::push;
      watcher->setFuture(QtConcurrent::run(push, remote, callbacks, refspecs));

      connect(watcher, &QFutureWatcher<git::Result>::finished, watcher,
              [entry = QPointer<LogEntry>(entry), watcher, callbacks, remoteName] {
                if (entry) entry->setBusy(false);
                git::Result result = watcher->result();
                if (callbacks->isCanceled()) {
                  if (entry) entry->addEntry(LogEntry::Entry, tr("Push canceled."));
                } else if (!result) {
                  QString err = result.errorString();
                  QString fmt = tr("Unable to push to %1 - %2");
                  if (entry) entry->addEntry(LogEntry::Error, fmt.arg(remoteName, err));
                }

                watcher->deleteLater();
              });
    }

    });
    const auto directory = branch.repo().workdir().path();
    removal->setFuture(QtConcurrent::run([directory, reviewed] {
      return git::BranchDeletion::remove(directory, reviewed, !reviewed.worktrees.isEmpty(), reviewed.dirty);
    }));
  });

  remove->setFocus();

  if (!branch.isMerged()) {
    setInformativeText(informativeText() + (informativeText().isEmpty() ? QString() : QString("\n\n")) +
        tr("The branch is not fully merged. Deleting it may cause some commits to be lost."));
    setDefaultButton(QMessageBox::Cancel);
  }
  });
  const auto directory = branch.repo().workdir().path();
  const auto ref = branch.qualifiedName();
  inspection->setFuture(QtConcurrent::run([directory, ref] { return git::BranchDeletion::inspect(directory, ref); }));
}
