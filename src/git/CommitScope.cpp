// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "CommitScope.h"
#include "Index.h"
#include "CommitHooks.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryFile>

namespace {
QProcessEnvironment environment(const QString &index = {}) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  return env;
}
QString run(const QString &directory, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, const QString &index = {}, bool allowOne = false,
            QProcessEnvironment env = {}) {
  QProcess p;
  p.setProcessEnvironment(env.isEmpty() ? environment(index) : env);
  p.setWorkingDirectory(directory);
  p.start("git", args);
  if (!p.waitForStarted(10000)) return p.errorString();
  p.write(input); p.closeWriteChannel();
  if (!p.waitForFinished(30000)) {
    p.kill(); p.waitForFinished(); return QObject::tr("The commit operation timed out.");
  }
  out = p.readAllStandardOutput();
  if (p.exitStatus() == QProcess::NormalExit && (p.exitCode() == 0 || (allowOne && p.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("The commit operation failed.") : error;
}
QString validate(const QStringList &paths) {
  for (const auto &path : paths)
    if (path.isEmpty() || path.contains(QChar::Null) || QDir::isAbsolutePath(path) ||
        path == "." || path == ".." || path.startsWith("../") || QDir::cleanPath(path) != path)
      return QObject::tr("Select files inside this repository.");
  return {};
}
QString headKey(const QString &directory, QByteArray &key) {
  QByteArray branch, head;
  auto error = run(directory, {"symbolic-ref", "-q", "HEAD"}, branch, {}, {}, true);
  if (error.isEmpty()) error = run(directory, {"rev-parse", "--verify", "--quiet", "HEAD"}, head, {}, {}, true);
  key = branch.trimmed() + '\0' + head.trimmed();
  return error;
}
QString pending(const QString &gitdir) {
  for (const auto name : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer", "BISECT_START"})
    if (QFileInfo::exists(QDir(gitdir).filePath(name)))
      return QObject::tr("Finish or abort the pending operation before committing selected files.");
  return {};
}
QString command(QProcess &p, const QByteArray &line, const QByteArray &expected) {
  p.write(line + '\n');
  if (!p.waitForBytesWritten(10000)) return p.errorString();
  QByteArray response;
  while (!response.contains('\n')) {
    if (!p.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Could not lock or update the current branch.") : error;
    }
    response += p.readAllStandardOutput();
  }
  return response.trimmed() == expected ? QString() : QObject::tr("Git did not confirm the commit transaction.");
}
}

QString git::CommitScope::stageSelected(const Repository &repo, const QStringList &paths) {
  auto error = validate(paths);
  if (!error.isEmpty() || paths.isEmpty()) return error;
  QByteArray out;
  error = run(repo.workdir().path(), {"rev-parse", "--absolute-git-dir"}, out);
  if (!error.isEmpty()) return error;
  error = pending(QString::fromUtf8(out).trimmed());
  if (!error.isEmpty()) return error;
  QByteArray input;
  for (const auto &path : paths) {
    QByteArray tracked;
    error = run(repo.workdir().path(), {"ls-files", "--stage", "-z", "--", path}, tracked);
    if (!error.isEmpty()) return error;
    const QFileInfo file(repo.workdir().filePath(path));
    // An already-staged deletion has no remaining index/worktree path to add.
    if (!tracked.isEmpty() || file.exists() || file.isSymLink()) input += path.toUtf8() + '\0';
  }
  if (!input.isEmpty()) error = run(repo.workdir().path(), {"add", "-A", "--pathspec-from-file=-", "--pathspec-file-nul"}, out, input);
  if (error.isEmpty() && !repo.index().reload()) error = QObject::tr("Could not reload the staged selection.");
  return error;
}

git::CommitScopeReview git::CommitScope::review(const Repository &repo, const QStringList &paths, bool amend) {
  CommitScopeReview s;
  s.workdir = repo.workdir().path(); s.paths = paths; s.paths.removeDuplicates(); s.amend = amend;
  auto &error = s.error;
  error = validate(paths);
  if (!error.isEmpty()) return s;
  QByteArray out;
  error = run(s.workdir, {"rev-parse", "--absolute-git-dir"}, out);
  if (!error.isEmpty()) return s;
  s.gitdir = QString::fromUtf8(out).trimmed();
  if (!paths.isEmpty()) error = pending(s.gitdir);
  if (error.isEmpty()) error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return s;
  s.indexPath = QString::fromUtf8(out).trimmed();
  QFile index(s.indexPath);
  if (index.exists()) {
    if (!index.open(QIODevice::ReadOnly)) { error = index.errorString(); return s; }
    s.indexBytes = index.readAll();
  }
  error = headKey(s.workdir, s.headKey);
  if (!error.isEmpty()) return s;
  const auto head = s.headKey.split('\0').value(1);
  QTemporaryFile alternate(QDir(s.gitdir).filePath("commit-index-XXXXXX"));
  if (!alternate.open()) { error = alternate.errorString(); return s; }
  const auto file = alternate.fileName();
  alternate.remove();
  auto cleanup = qScopeGuard([&] { QFile::remove(file); QFile::remove(file + ".lock"); });
  if (paths.isEmpty()) {
    if (!s.indexBytes.isEmpty()) {
      QFile copy(file);
      if (!copy.open(QIODevice::WriteOnly) || copy.write(s.indexBytes) != s.indexBytes.size()) {
        error = QObject::tr("Could not snapshot the staging area."); return s;
      }
    } else error = run(s.workdir, {"read-tree", "--empty"}, out, {}, file);
  } else {
    error = run(s.workdir, {"-c", "core.splitIndex=false", "read-tree", head.isEmpty() ? "--empty" : QString::fromLatin1(head)}, out, {}, file);
    QByteArray records;
    if (error.isEmpty()) error = run(s.workdir, QStringList{"ls-files", "--stage", "-z", "--"} + paths, records);
    QByteArray input;
    for (const auto &path : paths) input += "0 " + QByteArray(40, '0') + '\t' + path.toUtf8() + '\0';
    input += records;
    if (error.isEmpty()) error = run(s.workdir, {"update-index", "-z", "--index-info"}, out, input, file);
  }
  if (error.isEmpty()) error = run(s.workdir, {"write-tree"}, s.tree, {}, file);
  s.tree = s.tree.trimmed();
  QByteArray base = head;
  if (error.isEmpty() && amend && !head.isEmpty()) {
    error = run(s.workdir, {"cat-file", "-p", QString::fromLatin1(head)}, out);
    base.clear();
    for (const auto &line : out.split('\n')) {
      if (line.isEmpty()) break;
      if (line.startsWith("parent ") && base.isEmpty()) base = line.mid(7);
    }
  }
  if (error.isEmpty() && base.isEmpty()) error = run(s.workdir, {"hash-object", "-w", "-t", "tree", "--stdin"}, base);
  if (error.isEmpty()) error = run(s.workdir, {"diff", "--no-ext-diff", "--no-textconv", "--no-renames", "--binary", QString::fromLatin1(base.trimmed()), QString::fromLatin1(s.tree)}, s.diff);
  QByteArray current;
  if (error.isEmpty()) error = headKey(s.workdir, current);
  if (error.isEmpty() && current != s.headKey) error = QObject::tr("HEAD changed while preparing the commit. Review again.");
  QFile currentIndex(s.indexPath);
  if (error.isEmpty() && ((!currentIndex.exists() && !s.indexBytes.isEmpty()) ||
      (currentIndex.exists() && (!currentIndex.open(QIODevice::ReadOnly) || currentIndex.readAll() != s.indexBytes))))
    error = QObject::tr("Staging changed while preparing the commit. Review again.");
  return s;
}

QString git::CommitScope::commit(const CommitScopeReview &s, const QString &message,
                                const Signature &author, const Signature &committer, bool amend, QString *hookWarning) {
  if (hookWarning) hookWarning->clear();
  if (!s.error.isEmpty()) return s.error;
  if (s.paths.isEmpty() || message.trimmed().isEmpty() || !author || !committer || amend != s.amend)
    return QObject::tr("Review the selected files and a valid commit message before committing.");
  if (!amend && s.diff.isEmpty()) return QObject::tr("No selected changes are staged for this commit.");
  auto error = pending(s.gitdir);
  if (!error.isEmpty()) return error;
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return QObject::tr("The index is locked by another operation.");
  auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  QFile index(s.indexPath);
  if (!index.open(QIODevice::ReadOnly) || index.readAll() != s.indexBytes)
    return QObject::tr("Staging changed after review. Reopen Commit to review the latest selection.");
  QByteArray key;
  error = headKey(s.workdir, key);
  if (!error.isEmpty()) return error;
  if (key != s.headKey) return QObject::tr("HEAD changed after review. Reopen Commit before submitting.");
  const auto parts = key.split('\0');
  const auto branch = parts.value(0), head = parts.value(1);
  if (!branch.isEmpty() && !branch.startsWith("refs/heads/")) return QObject::tr("Checkout a local branch before committing selected files.");
  QTemporaryFile alternate(QDir(s.gitdir).filePath("undo-index-backup-hook-XXXXXX"));
  if (!alternate.open()) return alternate.errorString();
  const auto hookIndex = alternate.fileName(); alternate.remove();
  bool retainIndex = false;
  auto cleanupIndex = qScopeGuard([&] {
    if (!retainIndex) { QFile::remove(hookIndex); QFile::remove(hookIndex + ".lock"); }
  });
  QByteArray out;
  error = run(s.workdir, {"-c", "core.splitIndex=false", "read-tree", QString::fromLatin1(s.tree)}, out, {}, hookIndex);
  if (!error.isEmpty()) return error;
  auto repository = Repository::open(s.workdir);
  const auto hooks = CommitHooks::prepare(repository, message, hookIndex,
      amend ? QString("commit") : QString("message"), amend ? QString::fromLatin1(head) : QString(), true, CommitHooks::identity(author, committer));
  QByteArray hookTree;
  auto treeError = run(s.workdir, {"write-tree"}, hookTree, {}, hookIndex);
  if (!hooks.error.isEmpty() || !treeError.isEmpty() || hookTree.trimmed() != s.tree) {
    retainIndex = true;
    const auto reason = !hooks.error.isEmpty() ? hooks.error : !treeError.isEmpty() ? treeError
        : QObject::tr("A Git hook changed the reviewed staging. No commit was created. Review the hook's changes and stage the intended files before retrying.");
    return reason + QObject::tr("\nThe hook's isolated staging is saved at '%1'. The original Index is kept.").arg(hookIndex);
  }
  QStringList args{"commit-tree", QString::fromLatin1(s.tree)};
  if (amend) {
    error = run(s.workdir, {"cat-file", "-p", QString::fromLatin1(head)}, out);
    if (!error.isEmpty()) return error;
    for (const auto &line : out.split('\n')) {
      if (line.isEmpty()) break;
      if (line.startsWith("parent ")) args << "-p" << QString::fromLatin1(line.mid(7));
    }
  } else if (!head.isEmpty()) args << "-p" << QString::fromLatin1(head);
  auto env = environment();
  for (const auto &pair : {qMakePair(QString("AUTHOR"), author), qMakePair(QString("COMMITTER"), committer)}) {
    env.insert("GIT_" + pair.first + "_NAME", pair.second.name());
    env.insert("GIT_" + pair.first + "_EMAIL", pair.second.email());
    env.insert("GIT_" + pair.first + "_DATE", pair.second.date().toString(Qt::ISODate));
  }
  error = run(s.workdir, args, out, hooks.message.toUtf8(), {}, false, env);
  if (!error.isEmpty()) return error;
  const auto oid = out.trimmed();
  QProcess refs;
  refs.setProcessEnvironment(environment()); refs.setWorkingDirectory(s.workdir);
  refs.start("git", {"update-ref", "--no-deref", "-m", amend ? "commit (amend)" : "commit", "--stdin"});
  if (!refs.waitForStarted(10000)) return refs.errorString();
  auto stop = qScopeGuard([&] { if (refs.state() != QProcess::NotRunning) { refs.kill(); refs.waitForFinished(); } });
  error = command(refs, "start", "start: ok");
  if (!error.isEmpty()) return error;
  refs.write("update " + (branch.isEmpty() ? QByteArray("HEAD") : branch) + ' ' + oid + ' ' + (head.isEmpty() ? QByteArray(40, '0') : head) + '\n');
  error = command(refs, "prepare", "prepare: ok");
  if (!error.isEmpty()) return error;
  error = headKey(s.workdir, key);
  if (!error.isEmpty()) return error;
  if (key != s.headKey) return QObject::tr("HEAD changed before committing the selection. Review again.");
  error = pending(s.gitdir);
  if (!error.isEmpty()) return error;
  error = command(refs, "commit", "commit: ok");
  if (!error.isEmpty()) return error;
  QByteArray beforePostBytes;
  const bool beforeRead = CommitHooks::readIndexSnapshot(hookIndex, beforePostBytes);
  QString warnings;
  const auto post = CommitHooks::run(repository, "post-commit", {}, hookIndex, {}, CommitHooks::identity(author, committer));
  if (!post.error.isEmpty()) warnings = post.error;
  if (amend) {
    const auto mapping = head + ' ' + oid + '\n';
    const auto notes = CommitHooks::rewriteNotes(repository, mapping, hookIndex);
    if (!notes.isEmpty()) warnings += (warnings.isEmpty() ? QString() : QString("\n")) + notes;
    const auto rewritten = CommitHooks::run(repository, "post-rewrite", {"amend"}, hookIndex, mapping, CommitHooks::identity(author, committer));
    if (!rewritten.error.isEmpty()) warnings += (warnings.isEmpty() ? QString() : QString("\n")) + rewritten.error;
  }
  QByteArray afterPostBytes;
  const bool afterRead = CommitHooks::readIndexSnapshot(hookIndex, afterPostBytes);
  if (!beforeRead || !afterRead)
    warnings += QObject::tr("\nCould not verify the isolated Index after post-commit hooks.");
  if (QFileInfo::exists(hookIndex) && (!warnings.isEmpty() || afterPostBytes != beforePostBytes)) {
    retainIndex = true;
    warnings += QObject::tr("\nPost-commit hook staging is saved at '%1'. The original Index is kept.").arg(hookIndex);
  }
  if (!warnings.isEmpty() && hookWarning)
    *hookWarning = QObject::tr("The commit was created; review the post-commit hook result:\n%1").arg(warnings);
  return {};
}
