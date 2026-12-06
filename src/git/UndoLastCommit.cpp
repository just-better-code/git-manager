// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "UndoLastCommit.h"
#include "ApplicationOperation.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>

namespace {
QProcessEnvironment environment(const QString &index = {}) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"})
    env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  return env;
}
QString run(const QString &workdir, const QStringList &args, QByteArray &out,
            const QString &index = {}, bool allowOne = false) {
  QProcess process;
  process.setProcessEnvironment(environment(index));
  process.setWorkingDirectory(workdir);
  process.start("git", args);
  process.closeWriteChannel();
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished();
    return QObject::tr("Undo Last Commit timed out.");
  }
  out = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit &&
      (process.exitCode() == 0 || (allowOne && process.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Undo Last Commit Git operation failed.") : error;
}
QString read(const QString &path, QByteArray &bytes, bool &exists) {
  QFile file(path);
  exists = QFileInfo::exists(path);
  bytes.clear();
  if (!exists) return {};
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString write(const QString &path, const QByteArray &bytes) {
  AtomicSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly)) return file.errorString();
  if (file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
  return {};
}
QString pending(const QString &workdir, const QString &gitdir) {
  if (git::hasPendingApplicationOperation(gitdir))
    return QObject::tr("Finish or abort the pending history operation before undoing a commit.");
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD",
                            "rebase-merge", "rebase-apply", "sequencer", "BISECT_LOG",
                            "gitflow/state/merge.json"}) {
    if (QFileInfo::exists(QDir(gitdir).filePath(marker)))
      return QObject::tr("Finish or abort the pending Git operation before undoing a commit.");
  }
  QByteArray out;
  auto error = run(workdir, {"ls-files", "--unmerged", "-z"}, out);
  if (error.isEmpty() && !out.isEmpty())
    error = QObject::tr("Resolve index conflicts before undoing a commit.");
  return error;
}
QString published(const git::UndoLastCommitSnapshot &s) {
  QByteArray refs;
  auto error = run(s.workdir, {"for-each-ref", "--format=%(refname)",
                               "--contains=" + QString::fromLatin1(s.head), "refs/remotes"}, refs);
  if (!error.isEmpty()) return error;
  if (!refs.trimmed().isEmpty())
    return QObject::tr("This commit is already present in a known remote-tracking branch. "
                       "Undo Last Commit only removes unpublished local commits. Use Revert instead.");
  QByteArray upstream;
  // An unset upstream is normal; remote-tracking refs above remain checked.
  if (run(s.workdir, {"rev-parse", "--verify", "--quiet", "@{upstream}"}, upstream).isEmpty()) {
    QByteArray contains;
    error = run(s.workdir, {"rev-list", "--max-count=1", QString::fromLatin1(s.head),
                            "--not", QString::fromLatin1(upstream.trimmed())}, contains);
    if (!error.isEmpty()) return error;
    if (contains.trimmed().isEmpty())
      return QObject::tr("This commit is already reachable from the configured upstream branch. "
                         "Use Revert instead of removing published history.");
  }
  return {};
}
QString command(QProcess &process, const QByteArray &instruction, const QByteArray &reply) {
  process.write(instruction + '\n');
  if (!process.waitForBytesWritten(10000)) return process.errorString();
  QByteArray response;
  while (!response.contains('\n')) {
    if (!process.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Could not lock or update the current branch.") : error;
    }
    response += process.readAllStandardOutput();
  }
  return response.trimmed() == reply ? QString()
      : QObject::tr("Git did not confirm the branch transaction.");
}
}

git::UndoLastCommitResult git::UndoLastCommit::inspect(const QString &workdir) {
  UndoLastCommitResult result;
  auto &s = result.snapshot;
  auto &error = result.error;
  s.workdir = QFileInfo(workdir).canonicalFilePath();
  if (s.workdir.isEmpty()) {
    error = QObject::tr("Select an existing repository working-tree root."); return result;
  }
  QByteArray out;
  error = run(s.workdir, {"rev-parse", "--show-toplevel"}, out);
  if (!error.isEmpty()) return result;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) {
    error = QObject::tr("Undo Last Commit requires a repository working-tree root."); return result;
  }
  error = run(s.workdir, {"symbolic-ref", "-q", "HEAD"}, out, {}, true);
  if (!error.isEmpty()) return result;
  s.branch = QString::fromUtf8(out).trimmed();
  if (!s.branch.startsWith("refs/heads/")) {
    error = QObject::tr("Check out a local branch before using Undo Last Commit; detached HEAD is not supported.");
    return result;
  }
  error = run(s.workdir, {"symbolic-ref", "-q", s.branch}, out, {}, true);
  if (!error.isEmpty()) return result;
  if (!out.trimmed().isEmpty()) {
    error = QObject::tr("Undo Last Commit requires a direct local branch reference."); return result;
  }
  error = run(s.workdir, {"rev-parse", "--verify", "HEAD^{commit}"}, out);
  if (!error.isEmpty()) return result;
  s.head = out.trimmed();
  error = run(s.workdir, {"cat-file", "-p", QString::fromLatin1(s.head)}, out);
  if (!error.isEmpty()) return result;
  QList<QByteArray> parents;
  for (const auto &line : out.split('\n')) {
    if (line.isEmpty()) break;
    if (line.startsWith("parent ")) parents << line.mid(7);
  }
  if (!parents.isEmpty()) s.parent = parents.first();
  s.merge = parents.size() > 1;
  if (!s.parent.isEmpty()) {
    error = run(s.workdir, {"cat-file", "-e", QString::fromLatin1(s.parent) + "^{commit}"}, out);
    if (!error.isEmpty()) {
      error = QObject::tr("The parent commit is not available locally. "
                          "Deepen the shallow clone or fetch the missing history before undoing this commit.");
      return result;
    }
  }
  error = run(s.workdir, {"show", "-s", "--format=%h %s", QString::fromLatin1(s.head)}, out);
  if (!error.isEmpty()) return result;
  s.summary = QString::fromUtf8(out).trimmed();
  error = run(s.workdir, {"show", "-s", "--format=%B", "--encoding=UTF-8", "--no-notes",
                          QString::fromLatin1(s.head)}, out);
  if (!error.isEmpty()) return result;
  if (out.endsWith('\n')) out.chop(1);
  s.message = QString::fromUtf8(out);
  error = run(s.workdir, {"rev-parse", "--absolute-git-dir"}, out);
  if (!error.isEmpty()) return result;
  s.gitdir = QString::fromUtf8(out).trimmed();
  s.headPath = QDir(s.gitdir).filePath("HEAD");
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return result;
  s.indexPath = QString::fromUtf8(out).trimmed();
  bool exists = false;
  error = read(s.headPath, s.headBytes, exists);
  if (!error.isEmpty()) return result;
  error = read(s.indexPath, s.indexBytes, s.indexExists);
  if (!error.isEmpty()) return result;
  error = run(s.workdir, {"diff", "--cached", "--name-only", "-z", "HEAD"}, out);
  if (!error.isEmpty()) return result;
  s.hasStaging = !out.isEmpty();
  error = pending(s.workdir, s.gitdir);
  if (error.isEmpty()) error = published(s);
  return result;
}

git::UndoLastCommitResult git::UndoLastCommit::apply(const UndoLastCommitSnapshot &snapshot) {
  UndoLastCommitResult result;
  result.snapshot = snapshot;
  auto &error = result.error;
  QFile indexLock(snapshot.indexPath + ".lock");
  if (!indexLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    error = QObject::tr("The index is locked by another Git operation. Try again after it finishes."); return result;
  }
  const auto releaseIndex = qScopeGuard([&] { indexLock.close(); indexLock.remove(); });
  auto current = inspect(snapshot.workdir);
  if (!current.ok()) { error = current.error; return result; }
  const auto &now = current.snapshot;
  if (now.head != snapshot.head || now.branch != snapshot.branch ||
      now.headBytes != snapshot.headBytes || now.indexBytes != snapshot.indexBytes ||
      now.indexExists != snapshot.indexExists || now.indexPath != snapshot.indexPath ||
      now.headPath != snapshot.headPath || now.parent != snapshot.parent) {
    error = QObject::tr("The current branch, HEAD or index changed. Review the latest state before undoing.");
    return result;
  }
  QTemporaryFile alternate(QDir(snapshot.gitdir).filePath("undo-index-XXXXXX"));
  if (!alternate.open()) { error = alternate.errorString(); return result; }
  const auto alternatePath = alternate.fileName();
  alternate.remove();
  const auto removeAlternate = qScopeGuard([&] {
    QFile::remove(alternatePath); QFile::remove(alternatePath + ".lock");
  });
  QByteArray out;
  const QString target = snapshot.parent.isEmpty() ? "--empty" : QString::fromLatin1(snapshot.parent);
  error = run(snapshot.workdir, {"-c", "core.splitIndex=false", "read-tree", target}, out, alternatePath);
  if (!error.isEmpty()) return result;
  QByteArray newIndex;
  bool exists = false;
  error = read(alternatePath, newIndex, exists);
  if (!error.isEmpty() || !exists) {
    if (error.isEmpty()) error = QObject::tr("Could not prepare the unstaged index.");
    return result;
  }
  QProcess refs;
  refs.setProcessEnvironment(environment());
  refs.setWorkingDirectory(snapshot.workdir);
  refs.start("git", {"update-ref", "--no-deref", "-m", "undo last commit", "--stdin"});
  if (!refs.waitForStarted(10000)) { error = refs.errorString(); return result; }
  const auto stopTransaction = qScopeGuard([&] {
    if (refs.state() != QProcess::NotRunning) { refs.kill(); refs.waitForFinished(); }
  });
  error = command(refs, "start", "start: ok");
  if (!error.isEmpty()) return result;
  const auto instruction = snapshot.parent.isEmpty()
      ? "delete " + snapshot.branch.toUtf8() + ' ' + snapshot.head
      : "update " + snapshot.branch.toUtf8() + ' ' + snapshot.parent + ' ' + snapshot.head;
  refs.write(instruction + '\n');
  error = command(refs, "prepare", "prepare: ok");
  if (!error.isEmpty()) return result;
  current = inspect(snapshot.workdir);
  if (!current.ok()) { error = current.error; return result; }
  if (current.snapshot.head != snapshot.head || current.snapshot.branch != snapshot.branch ||
      current.snapshot.headBytes != snapshot.headBytes ||
      current.snapshot.indexBytes != snapshot.indexBytes ||
      current.snapshot.indexExists != snapshot.indexExists) {
    error = QObject::tr("HEAD or the index changed before the branch could be locked. Review and retry.");
    return result;
  }
  QTemporaryFile backup(QDir(snapshot.gitdir).filePath("undo-index-backup-XXXXXX"));
  if (!backup.open() || backup.write(snapshot.indexBytes) != snapshot.indexBytes.size() || !backup.flush()) {
    error = QObject::tr("Could not save the original staging area before undoing the commit.");
    return result;
  }
  backup.close();
  if (snapshot.indexExists) {
    error = run(snapshot.workdir, {"update-index", "--no-split-index"}, out, backup.fileName());
    if (!error.isEmpty()) return result;
  }
  backup.setAutoRemove(false);
  error = write(snapshot.indexPath, newIndex);
  if (!error.isEmpty()) { backup.remove(); return result; }
  error = command(refs, "commit", "commit: ok");
  if (!error.isEmpty()) {
    QByteArray branch;
    const auto check = run(snapshot.workdir, {"rev-parse", "--verify", "--quiet", snapshot.branch}, branch, {}, true);
    if (!check.isEmpty() || branch.trimmed() != snapshot.head) {
      result.changed = branch.trimmed() == snapshot.parent;
      error += '\n' + QObject::tr("The branch may already have moved. Refresh before continuing. "
                                  "The original staging area is saved at %1.").arg(backup.fileName());
      return result;
    }
    const auto rollback = snapshot.indexExists ? write(snapshot.indexPath, snapshot.indexBytes)
        : QFile::remove(snapshot.indexPath) ? QString() : QObject::tr("Could not restore the original index.");
    if (!rollback.isEmpty())
      error += '\n' + rollback + '\n' + QObject::tr("Original staging area saved at %1.").arg(backup.fileName());
    else backup.remove();
    return result;
  }
  if (snapshot.hasStaging) result.recoveryPath = backup.fileName();
  else backup.remove();
  result.changed = true;
  refs.closeWriteChannel();
  refs.waitForFinished(10000);
  return result;
}
