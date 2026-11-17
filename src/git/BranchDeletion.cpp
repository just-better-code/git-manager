// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "BranchDeletion.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QScopeGuard>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("LC_ALL", "C"); env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_NO_LAZY_FETCH", "1");
  process.setProcessEnvironment(env); process.setWorkingDirectory(root);
  process.start("git", args); process.closeWriteChannel();
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished(); return QObject::tr("Branch deletion timed out.");
  }
  out = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) return {};
  auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not inspect or delete the branch.") : error;
}
QString canonical(const QString &path) { return QFileInfo(path).canonicalFilePath(); }
QString transactionCommand(QProcess &process, const QByteArray &instruction, const QByteArray &expected) {
  process.write(instruction + '\n');
  if (!process.waitForBytesWritten(10000)) return process.errorString();
  QByteArray response;
  while (!response.contains('\n')) {
    if (!process.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Git did not confirm branch deletion.") : error;
    }
    response += process.readAllStandardOutput();
  }
  return response.trimmed() == expected ? QString() : QObject::tr("Git did not confirm branch deletion.");
}
QString fingerprint(const QString &root, QCryptographicHash &hash) {
  // Include ignored files too: native worktree remove --force deletes them.
  QDir directory(root);
  for (const auto &entry : directory.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name)) {
    if (entry.fileName() == ".git") continue;
    hash.addData(entry.fileName().toUtf8()); hash.addData(QByteArray(1, '\0'));
    if (entry.isSymLink()) { hash.addData(QByteArray("link")); hash.addData(entry.symLinkTarget().toUtf8()); }
    else if (entry.isDir()) {
      hash.addData(QByteArray("dir")); auto error = fingerprint(entry.absoluteFilePath(), hash);
      if (!error.isEmpty()) return error;
    } else if (entry.isFile()) {
      hash.addData(QByteArray::number(entry.permissions()));
      QFile file(entry.absoluteFilePath());
      if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return QObject::tr("Cannot review worktree file: %1").arg(entry.absoluteFilePath());
    } else return QObject::tr("Unsupported worktree entry: %1").arg(entry.absoluteFilePath());
    hash.addData(QByteArray(1, '\0'));
  }
  return {};
}
}

git::BranchDeletionSnapshot git::BranchDeletion::inspect(const QString &directory, const QString &branch) {
  BranchDeletionSnapshot result; result.branch = branch;
  auto &error = result.error; QByteArray out;
  if (!branch.startsWith("refs/heads/")) { error = QObject::tr("Select a local branch."); return result; }
  error = run(directory, {"check-ref-format", branch}, out);
  if (!error.isEmpty()) return result;
  error = run(directory, {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(symref)", branch}, out);
  if (!error.isEmpty()) return result;
  for (const auto &line : out.split('\n')) {
    const auto fields = line.split('\0');
    if (QString::fromUtf8(fields.value(0)) != branch) continue;
    if (!fields.value(2).isEmpty()) { error = QObject::tr("Symbolic branches cannot be deleted."); return result; }
    result.oid = QString::fromLatin1(fields.value(1));
  }
  if (result.oid.isEmpty()) { error = QObject::tr("The branch no longer exists."); return result; }
  error = run(directory, {"worktree", "list", "--porcelain", "-z"}, result.topology);
  if (!error.isEmpty()) return result;
  QString path; bool first = true, owner = false, locked = false, prunable = false;
  const auto finish = [&]() {
    if (!owner) return;
    result.worktrees << path;
    if (first || canonical(path) == canonical(directory)) error = QObject::tr("The branch is checked out in the main or current worktree: %1. Switch branches there first.").arg(path);
    else if (locked || prunable || !QFileInfo(path).isDir()) error = QObject::tr("The branch is owned by a locked or unavailable worktree: %1.").arg(path);
  };
  for (const auto &field : result.topology.split('\0')) {
    if (field.startsWith("worktree ")) { path = QString::fromUtf8(field.mid(9)); owner = locked = prunable = false; }
    else if (field == "branch " + branch.toUtf8()) owner = true;
    else if (field == "locked" || field.startsWith("locked ")) locked = true;
    else if (field == "prunable" || field.startsWith("prunable ")) prunable = true;
    else if (field.isEmpty() && !path.isEmpty()) { finish(); first = false; path.clear(); }
  }
  if (!error.isEmpty()) return result;
  error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!error.isEmpty()) return result;
  const QDir common(QString::fromUtf8(out).trimmed());
  QStringList gitdirs{common.absolutePath()};
  for (const auto &entry : QDir(common.filePath("worktrees")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    gitdirs << entry.absoluteFilePath();
  // Detached rebase/bisect sessions can still own the reviewed branch.
  for (const auto &gitdir : gitdirs) {
    bool owns = false;
    QFile flow(QDir(gitdir).filePath("gitflow/state/merge.json"));
    if (flow.exists()) {
      if (!flow.open(QIODevice::ReadOnly)) { error = flow.errorString(); return result; }
      const auto document = QJsonDocument::fromJson(flow.readAll());
      if (!document.isObject()) { error = QObject::tr("Cannot review the pending Git Flow journal: %1.").arg(gitdir); return result; }
      const auto state = document.object();
      for (const auto key : {"branchName", "fullBranchName", "parentBranch", "currentChildBranch"}) {
        const auto name = state.value(QString::fromLatin1(key)).toString();
        if (name == branch || name == branch.mid(11)) {
          error = QObject::tr("A pending Git Flow operation owns this branch: %1.").arg(gitdir); return result;
        }
      }
    }
    for (const auto marker : {"HEAD", "rebase-merge/head-name", "rebase-apply/head-name", "BISECT_START"}) {
      QFile file(QDir(gitdir).filePath(marker));
      if (!file.exists()) continue;
      if (!file.open(QIODevice::ReadOnly)) { error = file.errorString(); return result; }
      const auto value = QString::fromUtf8(file.readAll()).trimmed();
      if (value == branch || value == branch.mid(11) || value == "ref: " + branch) owns = true;
      if (QString::fromLatin1(marker) != "HEAD" && (value == branch || value == branch.mid(11))) {
        error = QObject::tr("A pending operation owns this branch: %1.").arg(gitdir); return result;
      }
    }
    if (owns) for (const auto marker : {"HEAD.lock", "index.lock", "MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "BISECT_START", "rebase-merge", "rebase-apply", "sequencer", "gitflow/state/merge.json"}) {
      if (QFileInfo::exists(QDir(gitdir).filePath(marker))) {
        error = QObject::tr("A locked or pending operation prevents worktree removal: %1.").arg(gitdir); return result;
      }
    }
  }
  if (result.worktrees.size() > 1) { error = QObject::tr("The branch is checked out in multiple worktrees. Switch them first."); return result; }
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const auto &worktree : result.worktrees) {
    error = run(worktree, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignored=matching"}, out);
    if (!error.isEmpty()) return result;
    result.dirty = result.dirty || !out.isEmpty(); hash.addData(out);
    error = run(worktree, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
    if (!error.isEmpty()) return result;
    QFile index(QString::fromUtf8(out).trimmed());
    if (index.exists() && (!index.open(QIODevice::ReadOnly) || !hash.addData(&index))) {
      error = QObject::tr("Cannot review the worktree index."); return result;
    }
    error = fingerprint(worktree, hash);
    if (!error.isEmpty()) return result;
  }
  result.contents = hash.result(); return result;
}

git::BranchDeletionResult git::BranchDeletion::remove(const QString &directory,
    const BranchDeletionSnapshot &reviewed, bool removeWorktree, bool discardWorktreeChanges) {
  BranchDeletionResult result;
  const auto fresh = inspect(directory, reviewed.branch);
  if (!reviewed.error.isEmpty() || !fresh.error.isEmpty()) {
    result.error = fresh.error.isEmpty() ? reviewed.error : fresh.error; return result;
  }
  if (reviewed.oid != fresh.oid || reviewed.topology != fresh.topology || reviewed.contents != fresh.contents || reviewed.dirty != fresh.dirty) {
    result.error = QObject::tr("The branch or worktree changed. Review deletion again."); return result;
  }
  if (!fresh.worktrees.isEmpty() && (!removeWorktree || (fresh.dirty && !discardWorktreeChanges))) {
    result.error = QObject::tr("Explicit worktree removal and separate confirmation of lost changes are required."); return result;
  }
  QByteArray out;
  // Hold the expected branch ref before removing any worktree files. A moved
  // or locked branch must fail before a destructive directory removal.
  QProcess transaction;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("LC_ALL", "C");
  transaction.setProcessEnvironment(env); transaction.setWorkingDirectory(directory);
  transaction.start("git", {"update-ref", "--no-deref", "--stdin"});
  if (!transaction.waitForStarted(10000)) { result.error = transaction.errorString(); return result; }
  auto stop = qScopeGuard([&] { if (transaction.state() != QProcess::NotRunning) { transaction.kill(); transaction.waitForFinished(); } });
  result.error = transactionCommand(transaction, "start", "start: ok");
  if (!result.error.isEmpty()) return result;
  transaction.write("delete " + fresh.branch.toUtf8() + ' ' + fresh.oid.toLatin1() + '\n');
  result.error = transactionCommand(transaction, "prepare", "prepare: ok");
  if (!result.error.isEmpty()) return result;
  const auto lockedReview = inspect(directory, reviewed.branch);
  if (!lockedReview.error.isEmpty() || lockedReview.oid != fresh.oid || lockedReview.topology != fresh.topology || lockedReview.contents != fresh.contents) {
    result.error = lockedReview.error.isEmpty() ? QObject::tr("The branch or worktree changed. Review deletion again.") : lockedReview.error; return result;
  }
  for (const auto &path : fresh.worktrees) {
    QStringList args{"worktree", "remove"};
    if (fresh.dirty && discardWorktreeChanges) args << "--force";
    args << "--" << path;
    result.error = run(directory, args, out);
    if (!result.error.isEmpty()) return result;
    result.changed = true;
  }
  const auto beforeCommit = inspect(directory, reviewed.branch);
  if (!beforeCommit.error.isEmpty() || !beforeCommit.worktrees.isEmpty()) {
    result.error = beforeCommit.error.isEmpty() ? QObject::tr("Another worktree now owns the branch. Review deletion again.") : beforeCommit.error; return result;
  }
  result.error = transactionCommand(transaction, "commit", "commit: ok");
  if (!result.error.isEmpty()) return result;
  result.changed = true;
  // Git's ref transaction leaves config untouched. Clean only this branch's
  // section using Git's own config lock; retain an honest partial-success error.
  result.error = run(directory, {"config", "--local", "--null", "--list"}, out);
  if (!result.error.isEmpty()) return result;
  const auto prefix = "branch." + fresh.branch.mid(11).toUtf8() + '.';
  for (const auto &entry : out.split('\0')) if (entry.startsWith(prefix)) {
    result.error = run(directory, {"config", "--local", "--remove-section", "branch." + fresh.branch.mid(11)}, out);
    if (!result.error.isEmpty()) result.error = QObject::tr("The branch was deleted, but its configuration could not be removed: %1").arg(result.error);
    break;
  }
  return result;
}
