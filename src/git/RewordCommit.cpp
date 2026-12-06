// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "RewordCommit.h"
#include "ApplicationOperation.h"
#include "CommitHooks.h"
#include "Commit.h"
#include "Repository.h"
#include "Signature.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryFile>
#include <QUuid>
#include <algorithm>

namespace {
QProcessEnvironment environment() {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX", "GIT_OBJECT_DIRECTORY", "GIT_ALTERNATE_OBJECT_DIRECTORIES"}) env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_NO_REPLACE_OBJECTS", "1");
  return env;
}
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, bool allowOne = false, const QString &indexPath = {}) {
  auto env = environment(); if (!indexPath.isEmpty()) env.insert("GIT_INDEX_FILE", indexPath);
  QProcess p; p.setProcessEnvironment(env); p.setWorkingDirectory(root);
  p.start("git", QStringList{"--no-pager", "-c", "color.ui=false"} + args);
  if (!p.waitForStarted(10000)) return p.errorString();
  if (!input.isEmpty()) p.write(input);
  p.closeWriteChannel();
  if (!p.waitForFinished(120000)) { p.kill(); p.waitForFinished(); return QObject::tr("Editing the commit message timed out. The branch was not updated by this step."); }
  out = p.readAllStandardOutput();
  if (p.exitStatus() == QProcess::NormalExit && (p.exitCode() == 0 || (allowOne && p.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not edit the commit message.") : error;
}
QString read(const QString &path, QByteArray &out, bool *exists = nullptr) {
  const bool present = QFileInfo::exists(path); if (exists) *exists = present;
  out.clear(); if (!present) return {};
  QFile f(path); if (!f.open(QIODevice::ReadOnly)) return f.errorString();
  out = f.readAll(); return f.error() == QFileDevice::NoError ? QString() : f.errorString();
}
QList<QByteArray> headers(const QByteArray &raw) {
  QList<QByteArray> result;
  for (const auto &line : raw.left(raw.indexOf("\n\n")).split('\n')) {
    if (line.startsWith(' ') && !result.isEmpty()) result.last() += '\n' + line;
    else result << line;
  }
  return result;
}
bool signature(const QByteArray &header) {
  return header.startsWith("gpgsig ") || header.startsWith("gpgsig-sha256 ") || header.startsWith("mergetag ");
}
QString working(const QString &root, QByteArray &digest) {
  QByteArray files, flags, status;
  auto error = run(root, {"ls-files", "--cached", "--others", "--exclude-standard", "-z"}, files); if (!error.isEmpty()) return error;
  error = run(root, {"ls-files", "-v", "-z"}, flags); if (!error.isEmpty()) return error;
  error = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignore-submodules=none"}, status); if (!error.isEmpty()) return error;
  auto paths = files.split('\0'); std::sort(paths.begin(), paths.end());
  QCryptographicHash hash(QCryptographicHash::Sha256); hash.addData(flags); hash.addData(status);
  QSet<QByteArray> seen;
  for (const auto &path : paths) {
    if (path.isEmpty() || seen.contains(path)) continue;
    seen.insert(path);
    if (QString::fromUtf8(path).toUtf8() != path) return QObject::tr("A working filename cannot be represented safely. Rename it before editing history; no branch was changed.");
    hash.addData(path); hash.addData(QByteArray(1, '\0'));
    const QString name = QDir(root).filePath(QString::fromUtf8(path)); const QFileInfo info(name);
    if (info.isSymLink()) { hash.addData("link"); hash.addData(info.symLinkTarget().toUtf8()); }
    else if (info.isFile()) {
      hash.addData("file"); hash.addData(QByteArray::number(int(info.permissions())));
      QFile f(name); if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f)) return f.errorString();
    } else hash.addData(info.isDir() ? "directory" : "missing");
    hash.addData(QByteArray(1, '\0'));
  }
  digest = hash.result(); return {};
}
bool same(const git::RewordCommitSnapshot &a, const git::RewordCommitSnapshot &b) {
  return a.workdir == b.workdir && a.gitdir == b.gitdir && a.head == b.head && a.branch == b.branch &&
      a.headBytes == b.headBytes && a.indexPath == b.indexPath && a.indexBytes == b.indexBytes &&
      a.indexExists == b.indexExists && a.working == b.working && a.refs == b.refs && a.config == b.config &&
      a.shallow == b.shallow && a.commits == b.commits && a.published == b.published && a.signatures == b.signatures;
}
QString command(QProcess &p, const QByteArray &line, const QByteArray &expected) {
  p.write(line + '\n'); if (!p.waitForBytesWritten(10000)) return p.errorString();
  QByteArray reply;
  while (!reply.contains('\n')) {
    if (!p.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Could not lock or update the branch. Review and retry.") : error;
    }
    reply += p.readAllStandardOutput();
  }
  return reply.trimmed() == expected ? QString() : QObject::tr("Git did not confirm the history transaction.");
}
}

git::RewordCommitResult git::RewordCommit::inspect(const QString &workdir, const QString &selected) {
  RewordCommitResult r; auto &s = r.snapshot; s.workdir = QFileInfo(workdir).canonicalFilePath(); s.selected = selected;
  if (!QRegularExpression("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z").match(selected).hasMatch()) { r.error = QObject::tr("Choose a full local commit ID before editing its message."); return r; }
  QByteArray out;
  r.error = run(s.workdir, {"rev-parse", "--show-toplevel"}, out); if (!r.ok()) return r;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) { r.error = QObject::tr("Editing a commit message requires the repository working-tree root."); return r; }
  r.error = run(s.workdir, {"rev-parse", "--absolute-git-dir"}, out); if (!r.ok()) return r; s.gitdir = QString::fromUtf8(out).trimmed();
  if (git::hasPendingApplicationOperation(s.gitdir)) { r.error = QObject::tr("Finish or abort the pending history operation before editing a commit message."); return r; }
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer", "BISECT_START", "BISECT_LOG", "gitflow/state/merge.json"})
    if (QFileInfo::exists(QDir(s.gitdir).filePath(marker))) { r.error = QObject::tr("Finish or abort the pending Git operation before editing a commit message."); return r; }
  r.error = run(s.workdir, {"ls-files", "--unmerged", "-z"}, out); if (!r.ok()) return r;
  if (!out.isEmpty()) { r.error = QObject::tr("Resolve index conflicts before editing a commit message."); return r; }
  r.error = run(s.workdir, {"symbolic-ref", "-q", "HEAD"}, out); if (!r.ok()) return r; s.branch = QString::fromUtf8(out).trimmed();
  if (!s.branch.startsWith("refs/heads/")) { r.error = QObject::tr("Check out a local branch before editing a commit message."); return r; }
  r.error = run(s.workdir, {"worktree", "list", "--porcelain", "-z"}, out); if (!r.ok()) return r;
  QString otherWorktree;
  for (const auto &field : out.split('\0')) {
    if (field.startsWith("worktree ")) otherWorktree = QString::fromUtf8(field.mid(9));
    if (field == "branch " + s.branch.toUtf8() && QFileInfo(otherWorktree).canonicalFilePath() != s.workdir) {
      r.error = QObject::tr("This branch is also checked out in another worktree. Check out another branch there before rewriting history."); return r;
    }
  }
  r.error = run(s.workdir, {"symbolic-ref", "-q", s.branch}, out, {}, true); if (!r.ok()) return r;
  if (!out.trimmed().isEmpty()) { r.error = QObject::tr("Editing a commit message requires a direct local branch reference."); return r; }
  r.error = run(s.workdir, {"rev-parse", "--verify", "HEAD^{commit}"}, out); if (!r.ok()) return r; s.head = QString::fromLatin1(out).trimmed();
  r.error = read(QDir(s.gitdir).filePath("HEAD"), s.headBytes); if (!r.ok()) return r;
  r.error = run(s.workdir, {"merge-base", "--is-ancestor", selected, s.head}, out); if (!r.ok()) { r.error = QObject::tr("The selected commit is not an ancestor of the checked-out branch."); return r; }
  r.error = run(s.workdir, {"rev-list", "--reverse", "--topo-order", "--ancestry-path", selected + ".." + s.head}, out); if (!r.ok()) return r;
  s.commits << selected.toLatin1();
  for (const auto &id : out.split('\n')) if (!id.isEmpty()) s.commits << id;
  if (s.commits.size() > 500) { r.error = QObject::tr("This rewrite exceeds 500 commits. Select a closer commit before editing its message."); return r; }
  for (const auto &id : s.commits) {
    r.error = run(s.workdir, {"cat-file", "commit", QString::fromLatin1(id)}, out); if (!r.ok()) return r;
    if (out.indexOf("\n\n") < 0) { r.error = QObject::tr("A commit has invalid raw metadata. No history was changed."); return r; }
    for (const auto &header : headers(out)) {
      if (signature(header)) s.signatures = true;
      if (header.startsWith("parent ")) {
        QByteArray parent; r.error = run(s.workdir, {"cat-file", "-e", QString::fromLatin1(header.mid(7)) + "^{commit}"}, parent);
        if (!r.ok()) { r.error = QObject::tr("A raw parent is missing from local history. Fetch more history before rewriting this shallow range."); return r; }
      }
    }
    r.error = run(s.workdir, {"for-each-ref", "--format=%(refname)", "--contains=" + QString::fromLatin1(id), "refs/remotes/"}, out); if (!r.ok()) return r;
    s.published |= !out.trimmed().isEmpty();
  }
  r.error = run(s.workdir, {"show", "-s", "--format=%B", "--encoding=UTF-8", "--no-notes", selected}, out); if (!r.ok()) return r;
  if (out.endsWith('\n')) out.chop(1);
  s.message = QString::fromUtf8(out);
  r.error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out); if (!r.ok()) return r; s.indexPath = QString::fromUtf8(out).trimmed();
  r.error = read(s.indexPath, s.indexBytes, &s.indexExists); if (!r.ok()) return r;
  r.error = working(s.workdir, s.working); if (!r.ok()) return r;
  r.error = run(s.workdir, {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(symref)"}, s.refs); if (!r.ok()) return r;
  r.error = run(s.workdir, {"config", "--null", "--list", "--show-origin"}, s.config); if (!r.ok()) return r;
  r.error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "shallow"}, out); if (!r.ok()) return r;
  r.error = read(QString::fromUtf8(out).trimmed(), s.shallow); return r;
}

git::RewordCommitResult git::RewordCommit::apply(const RewordCommitSnapshot &s, const QString &message, bool acceptPublished, bool acceptSignatures) {
  RewordCommitResult r; r.snapshot = s; r.message = message;
  if (message.trimmed().isEmpty() || message.contains(QChar::Null)) { r.error = QObject::tr("Enter a nonempty commit message without NUL characters."); return r; }
  QFile indexLock(s.indexPath + ".lock");
  if (!indexLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { r.error = QObject::tr("The index is locked by another Git operation. Retry after it finishes."); return r; }
  bool holdsIndex = true;
  const auto releaseIndex = qScopeGuard([&] { if (holdsIndex) { indexLock.close(); indexLock.remove(); } });
  auto fresh = inspect(s.workdir, s.selected);
  if (!fresh.ok()) { r.error = fresh.error; return r; }
  if (!same(s, fresh.snapshot)) { r.error = QObject::tr("The branch, index, working files or repository metadata changed. Reload and review the message again."); return r; }
  if ((s.published && !acceptPublished) || (s.signatures && !acceptSignatures)) {
    r.error = QObject::tr("Confirm rewriting known published history and removing invalidated signatures before saving this message."); return r;
  }
  QTemporaryFile index(QDir(s.gitdir).filePath("reword-index-XXXXXX"));
  if (!index.open()) { r.error = QObject::tr("Could not prepare an isolated hook index."); return r; }
  const auto hookIndex = index.fileName(); index.remove();
  const auto releaseHookIndex = qScopeGuard([&] { QFile::remove(hookIndex); QFile::remove(hookIndex + ".lock"); });
  QByteArray out;
  r.error = run(s.workdir, {"-c", "core.splitIndex=false", "read-tree", s.selected + "^{tree}"}, out, {}, false, hookIndex);
  if (!r.ok()) return r;
  const auto repo = Repository::open(s.workdir);
  const auto selected = repo.lookupCommit(s.selected);
  if (!selected.isValid()) { r.error = QObject::tr("The selected commit could not be loaded for message hooks."); return r; }
  const auto hookIdentity = CommitHooks::identity(selected.author(), selected.committer());
  const auto hook = CommitHooks::prepare(repo, message, hookIndex, "commit", s.selected, false, hookIdentity);
  r.output = hook.output; r.message = hook.message;
  if (!hook.error.isEmpty()) { r.error = hook.error; return r; }
  if (r.message.trimmed().isEmpty() || r.message.contains(QChar::Null)) { r.error = QObject::tr("The commit hook produced an invalid empty message or NUL characters."); return r; }
  fresh = inspect(s.workdir, s.selected);
  if (!fresh.ok() || !same(s, fresh.snapshot)) { r.error = QObject::tr("A hook or another process changed repository files or metadata. Those changes were kept; review them before retrying. The branch was not rewritten."); return r; }
  QHash<QByteArray, QByteArray> replacements; QByteArray mappings;
  for (const auto &id : s.commits) {
    QByteArray raw; r.error = run(s.workdir, {"cat-file", "commit", QString::fromLatin1(id)}, raw); if (!r.ok()) return r;
    QByteArray rewritten;
    for (auto header : headers(raw)) {
      if (signature(header) || (id == s.selected.toLatin1() && header.startsWith("encoding "))) continue;
      if (header.startsWith("parent ") && replacements.contains(header.mid(7))) header = "parent " + replacements.value(header.mid(7));
      rewritten += header + '\n';
    }
    rewritten += '\n'; rewritten += id == s.selected.toLatin1() ? r.message.toUtf8() : raw.mid(raw.indexOf("\n\n") + 2);
    QByteArray replacement;
    r.error = run(s.workdir, {"hash-object", "-t", "commit", "-w", "--stdin"}, replacement, rewritten); if (!r.ok()) return r;
    replacements[id] = replacement.trimmed(); mappings += id + ' ' + replacement.trimmed() + '\n';
  }
  fresh = inspect(s.workdir, s.selected);
  if (!fresh.ok() || !same(s, fresh.snapshot)) { r.error = QObject::tr("The repository changed while preparing the message rewrite. No branch was updated. Review and retry."); return r; }
  r.backupRef = "refs/git-manager/reword-backup/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  QProcess refs; refs.setProcessEnvironment(environment()); refs.setWorkingDirectory(s.workdir);
  refs.start("git", {"update-ref", "--no-deref", "-m", "edit commit message", "--stdin"});
  if (!refs.waitForStarted(10000)) { r.error = refs.errorString(); return r; }
  const auto stop = qScopeGuard([&] { if (refs.state() != QProcess::NotRunning) { refs.kill(); refs.waitForFinished(); } });
  r.error = command(refs, "start", "start: ok"); if (!r.ok()) return r;
  refs.write("update " + s.branch.toUtf8() + ' ' + replacements.value(s.head.toLatin1()) + ' ' + s.head.toLatin1() + '\n');
  refs.write("create " + r.backupRef.toUtf8() + ' ' + s.head.toLatin1() + '\n');
  r.error = command(refs, "prepare", "prepare: ok"); if (!r.ok()) return r;
  fresh = inspect(s.workdir, s.selected);
  if (!fresh.ok() || !same(s, fresh.snapshot)) { r.error = QObject::tr("HEAD or repository files changed before the branch was locked. Review and retry; the prepared update was cancelled."); return r; }
  r.error = command(refs, "commit", "commit: ok");
  const bool committed = r.ok();
  refs.closeWriteChannel(); refs.waitForFinished(10000);
  QByteArray actual;
  const auto verify = run(s.workdir, {"rev-parse", "--verify", s.branch}, actual);
  const bool verified = verify.isEmpty() && actual.trimmed() == replacements.value(s.head.toLatin1());
  r.changed = committed || verified;
  if (!verified) { if (r.error.isEmpty()) r.error = QObject::tr("The branch update could not be verified. Inspect the branch and its backup before retrying."); return r; }
  indexLock.close();
  if (!indexLock.remove()) { r.error = QObject::tr("The message was saved, but its index lock could not be released. Inspect the lock and original history backup before continuing."); return r; }
  holdsIndex = false;
  const auto notesError = CommitHooks::rewriteNotes(repo, mappings, {});
  if (!notesError.isEmpty()) r.error = QObject::tr("The message was saved, but configured commit notes could not be copied: %1\nOriginal history backup: %2. Do not repeat the rewrite.").arg(notesError, r.backupRef);
  const auto post = CommitHooks::run(repo, "post-rewrite", {"amend"}, {}, mappings, hookIdentity);
  r.output += post.output;
  if (!post.error.isEmpty()) r.error += (r.error.isEmpty() ? QString() : QString("\n")) + QObject::tr("The message was saved, but the post-rewrite hook failed: %1\nOriginal history backup: %2. Do not repeat the rewrite.").arg(post.error, r.backupRef);
  r.output += QObject::tr("\nOriginal history backup: %1. Nothing was pushed.").arg(r.backupRef);
  return r;
}
