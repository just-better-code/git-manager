// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SelectiveStash.h"
#include "Id.h"
#include "git2/commit.h"
#include "git2/errors.h"
#include "git2/reflog.h"
#include "git2/refs.h"
#include "git2/repository.h"
#include "git2/signature.h"
#include "git2/transaction.h"
#include "git2/tree.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryFile>

namespace {
QString run(const QString &workdir, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, const QString &index = {}, bool allowOne = false) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(workdir);
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished();
    return QObject::tr("The stash Git operation timed out.");
  }
  out = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit &&
      (process.exitCode() == 0 || (allowOne && process.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("The stash Git operation failed.") : error;
}
QString read(const QString &path, QByteArray &bytes) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QByteArray pathInput(const QStringList &paths) {
  QByteArray input;
  for (const auto &path : paths) input += path.toUtf8() + '\0';
  return input;
}
QString headKey(const QString &workdir, QByteArray &key) {
  QByteArray branch, head;
  auto error = run(workdir, {"symbolic-ref", "-q", "HEAD"}, branch, {}, {}, true);
  if (!error.isEmpty()) return error;
  error = run(workdir, {"rev-parse", "--verify", "HEAD^{commit}"}, head);
  if (!error.isEmpty()) return QObject::tr("Create an initial commit before stashing selected files.");
  key = branch.trimmed() + '\0' + head.trimmed();
  return {};
}
QString pending(const QString &workdir, const QString &gitdir) {
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply",
                            "sequencer", "BISECT_LOG", "gitflow/state/merge.json"})
    if (QFileInfo::exists(QDir(gitdir).filePath(marker)))
      return QObject::tr("Finish or abort the pending Git operation before stashing selected files.");
  QByteArray unmerged;
  auto error = run(workdir, {"ls-files", "--unmerged", "-z"}, unmerged);
  if (error.isEmpty() && !unmerged.isEmpty()) error = QObject::tr("Resolve index conflicts before stashing selected files.");
  return error;
}
QString nativeError() {
  const auto error = git_error_last();
  return error ? QString::fromUtf8(error->message) : QObject::tr("The stash reference could not be updated.");
}
}

git::SelectiveStashResult git::SelectiveStash::inspect(const QString &workdir, const QStringList &paths) {
  SelectiveStashResult result;
  auto &s = result.snapshot;
  auto &error = result.error;
  s.workdir = QFileInfo(workdir).canonicalFilePath();
  if (s.workdir.isEmpty() || paths.isEmpty()) {
    error = QObject::tr("Select changed files in the working tree to stash."); return result;
  }
  QByteArray out;
  error = run(s.workdir, {"rev-parse", "--show-toplevel"}, out);
  if (!error.isEmpty()) return result;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) {
    error = QObject::tr("Stash Selection requires the repository working-tree root."); return result;
  }
  error = run(s.workdir, {"rev-parse", "--absolute-git-dir"}, out);
  if (!error.isEmpty()) return result;
  s.gitdir = QString::fromUtf8(out).trimmed();
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return result;
  s.indexPath = QString::fromUtf8(out).trimmed();
  error = headKey(s.workdir, s.headKey);
  if (!error.isEmpty()) return result;
  error = read(s.indexPath, s.indexBytes);
  if (!error.isEmpty()) return result;
  s.paths = paths;
  s.paths.removeDuplicates();
  for (const auto &path : s.paths) {
    if (path.isEmpty() || path.contains(QChar::Null) || QDir::isAbsolutePath(path) ||
        path == "." || path == ".." || QDir::cleanPath(path) != path || path.startsWith("../") ||
        path.compare(".git", Qt::CaseInsensitive) == 0 || path.startsWith(".git/", Qt::CaseInsensitive)) {
      error = QObject::tr("Select literal file paths inside this repository."); return result;
    }
    auto absolute = s.workdir;
    for (const auto &part : path.split('/')) {
      absolute = QDir(absolute).filePath(part);
      if (QFileInfo(absolute).isSymLink()) {
        error = QObject::tr("Stash Selection does not support symbolic links. Use Stash All instead."); return result;
      }
    }
    StashWorkingFile file;
    file.path = path;
    const QFileInfo info(absolute);
    file.exists = info.exists();
    if (file.exists) {
      if (!info.isFile()) { error = QObject::tr("Select files rather than directories or submodules."); return result; }
      file.permissions = info.permissions();
      error = read(absolute, file.bytes);
      if (!error.isEmpty()) return result;
    }
    s.working << file;
  }
  error = pending(s.workdir, s.gitdir);
  if (!error.isEmpty()) return result;
  error = run(s.workdir, QStringList{"ls-files", "--stage", "-v", "-z", "--"} + s.paths, s.selectedIndex);
  if (!error.isEmpty()) return result;
  for (const auto &record : s.selectedIndex.split('\0')) {
    if (record.isEmpty()) continue;
    const auto tab = record.indexOf('\t');
    const auto fields = record.left(tab).split(' ');
    if (tab < 0 || fields.size() != 4 || fields[0] != "H" || fields[3] != "0" ||
        (fields[1] != "100644" && fields[1] != "100755")) {
      error = QObject::tr("Selected files must have ordinary, unconflicted index entries without Assume Unchanged or Skip Worktree.");
      return result;
    }
  }
  error = run(s.workdir, QStringList{"status", "--porcelain=v1", "-z", "--untracked-files=all", "--"} + s.paths, out);
  if (!error.isEmpty()) return result;
  if (out.isEmpty()) { error = QObject::tr("The selected files have no changes to stash."); return result; }
  QByteArray after, head;
  error = read(s.indexPath, after);
  if (error.isEmpty()) error = headKey(s.workdir, head);
  if (error.isEmpty() && (after != s.indexBytes || head != s.headKey))
    error = QObject::tr("HEAD or the index changed while preparing the stash. Refresh and try again.");
  return result;
}

git::SelectiveStashResult git::SelectiveStash::save(const SelectiveStashSnapshot &snapshot, const QString &message) {
  SelectiveStashResult result;
  result.snapshot = snapshot;
  auto &error = result.error;
  QFile indexLock(snapshot.indexPath + ".lock");
  if (!indexLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    error = QObject::tr("The index is locked by another Git operation. Wait for it to finish, then try again."); return result;
  }
  const auto unlock = qScopeGuard([&] { indexLock.close(); indexLock.remove(); });
  const auto current = inspect(snapshot.workdir, snapshot.paths);
  if (!current.ok()) { error = current.error; return result; }
  const auto &now = current.snapshot;
  if (now.indexPath != snapshot.indexPath || now.gitdir != snapshot.gitdir || now.headKey != snapshot.headKey ||
      now.indexBytes != snapshot.indexBytes || now.selectedIndex != snapshot.selectedIndex || now.working != snapshot.working) {
    error = QObject::tr("HEAD, the index or selected working files changed. Review the selection before stashing."); return result;
  }
  const auto input = pathInput(snapshot.paths);
  QTemporaryFile isolated(QDir(snapshot.gitdir).filePath("git-manager-stash-selected-XXXXXX"));
  QTemporaryFile updated(QDir(snapshot.gitdir).filePath("git-manager-stash-index-XXXXXX"));
  if (!isolated.open() || !updated.open() || updated.write(snapshot.indexBytes) != snapshot.indexBytes.size()) {
    error = QObject::tr("Could not prepare the private stash indexes."); return result;
  }
  const auto isolatedPath = isolated.fileName(), updatedPath = updated.fileName();
  isolated.close(); updated.close();
  QFile::remove(isolatedPath);
  const auto cleanupLocks = qScopeGuard([&] {
    QFile::remove(isolatedPath + ".lock"); QFile::remove(updatedPath + ".lock");
  });
  QByteArray out;
  error = run(snapshot.workdir, {"read-tree", "HEAD"}, out, {}, isolatedPath);
  if (error.isEmpty()) error = run(snapshot.workdir, {"update-index", "--force-remove", "-z", "--stdin"}, out, input, isolatedPath);
  QByteArray records;
  for (const auto &record : snapshot.selectedIndex.split('\0'))
    if (!record.isEmpty()) records += record.mid(2) + '\0';
  if (error.isEmpty()) error = run(snapshot.workdir, {"update-index", "-z", "--index-info"}, out, records, isolatedPath);
  if (error.isEmpty()) error = run(snapshot.workdir,
      {"reset", "-q", "HEAD", "--pathspec-from-file=-", "--pathspec-file-nul"}, out, input, updatedPath);
  if (!error.isEmpty()) return result;
  QByteArray indexBytes;
  error = read(updatedPath, indexBytes);
  if (!error.isEmpty()) return result;
  // Native Git saves the stash before removing any selected working changes.
  // The private index contains only selected staging, so the stash itself also
  // excludes unrelated staged files rather than only limiting its cleanup.
  QStringList args{"stash", "push", "--include-untracked"};
  if (!message.isEmpty()) args << "--message" << message;
  args << "--pathspec-from-file=-" << "--pathspec-file-nul";
  QByteArray before;
  run(snapshot.workdir, {"reflog", "show", "--format=%H", "refs/stash"}, before, {}, {}, true);
  error = run(snapshot.workdir, args, out, input, isolatedPath);
  QByteArray after, id;
  const auto idError = run(snapshot.workdir, {"rev-parse", "--verify", "--quiet", "refs/stash"}, id, {}, {}, true);
  run(snapshot.workdir, {"reflog", "show", "--format=%H", "refs/stash"}, after, {}, {}, true);
  if (idError.isEmpty() && after != before) {
    result.stashId = id.trimmed();
    result.changed = !result.stashId.isEmpty();
  }
  if (!error.isEmpty()) return result;
  if (result.stashId.isEmpty()) { error = QObject::tr("Git did not create a stash for the selected files."); return result; }
  QByteArray head, index;
  error = headKey(snapshot.workdir, head);
  if (error.isEmpty()) error = read(snapshot.indexPath, index);
  if (error.isEmpty() && (head != snapshot.headKey || index != snapshot.indexBytes))
    error = QObject::tr("HEAD or the index changed during stashing. The saved stash is available for recovery; the original index was kept.");
  if (!error.isEmpty()) return result;
  QSaveFile save(snapshot.indexPath);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(indexBytes) != indexBytes.size() || !save.commit())
    error = save.errorString();
  return result;
}

git::SelectiveStashResult git::SelectiveStash::rename(const QString &workdir, const QByteArray &stashId, const QString &message) {
  SelectiveStashResult result;
  auto &error = result.error;
  const auto text = message.trimmed();
  if (text.isEmpty() || text.contains('\n') || text.contains('\r') || text.contains(QChar::Null)) {
    error = QObject::tr("Enter a nonempty, single-line stash name."); return result;
  }
  git_repository *repo = nullptr;
  git_transaction *transaction = nullptr;
  git_reflog *reflog = nullptr;
  git_reference *reference = nullptr;
  git_commit *commit = nullptr;
  git_tree *tree = nullptr;
  QList<git_commit *> parents;
  QList<const git_commit *> parentPointers;
  QList<git_signature *> signatures;
  const auto cleanup = qScopeGuard([&] {
    for (auto parent : parents) git_commit_free(parent);
    for (auto signature : signatures) git_signature_free(signature);
    git_tree_free(tree); git_commit_free(commit); git_reference_free(reference);
    git_reflog_free(reflog); git_transaction_free(transaction); git_repository_free(repo);
  });
  git_oid selected;
  if (git_repository_open(&repo, workdir.toUtf8()) || git_oid_fromstr(&selected, stashId.constData()) ||
      git_transaction_new(&transaction, repo) || git_transaction_lock_ref(transaction, "refs/stash") ||
      git_reference_lookup(&reference, repo, "refs/stash") || git_reflog_read(&reflog, repo, "refs/stash")) {
    error = nativeError(); return result;
  }
  if (git_reference_type(reference) != GIT_REFERENCE_DIRECT) {
    error = QObject::tr("Rename Stash requires a direct stash reference."); return result;
  }
  struct Entry { git_oid id; QByteArray message; git_signature *signature; };
  QList<Entry> entries;
  int selectedIndex = -1;
  for (size_t i = 0; i < git_reflog_entrycount(reflog); ++i) {
    const auto entry = git_reflog_entry_byindex(reflog, i);
    git_signature *signature = nullptr;
    if (git_signature_dup(&signature, git_reflog_entry_committer(entry))) { error = nativeError(); return result; }
    signatures << signature;
    entries << Entry{*git_reflog_entry_id_new(entry), QByteArray(git_reflog_entry_message(entry)), signature};
    if (git_oid_equal(&entries.last().id, &selected)) {
      if (selectedIndex >= 0) { error = QObject::tr("This commit appears in more than one stash entry. Rename an unambiguous stash instead."); return result; }
      selectedIndex = int(i);
    }
  }
  if (selectedIndex < 0) { error = QObject::tr("This stash no longer exists. Refresh the stash list."); return result; }
  if (entries.isEmpty() || !git_oid_equal(git_reference_target(reference), &entries.first().id)) {
    error = QObject::tr("The stash reference and its log disagree. Refresh and inspect the stash list before renaming."); return result;
  }
  if (git_commit_lookup(&commit, repo, &selected) || git_commit_tree(&tree, commit)) { error = nativeError(); return result; }
  if (git_commit_parentcount(commit) < 2) { error = QObject::tr("The selected entry is not a stash commit."); return result; }
  for (unsigned i = 0; i < git_commit_parentcount(commit); ++i) {
    git_commit *parent = nullptr;
    if (git_commit_parent(&parent, commit, i)) { error = nativeError(); return result; }
    parents << parent;
    parentPointers << parent;
  }
  git_oid replacement;
  const auto bytes = text.toUtf8();
  if (git_commit_create(&replacement, repo, nullptr, git_commit_author(commit), git_commit_committer(commit),
      nullptr, bytes.constData(), tree, size_t(parentPointers.size()), parentPointers.data())) {
    error = nativeError(); return result;
  }
  result.stashId = git::Id(replacement).toString().toLatin1();
  if (git_oid_equal(&selected, &replacement)) return result;
  entries[selectedIndex].id = replacement;
  entries[selectedIndex].message = bytes;
  while (git_reflog_entrycount(reflog))
    if (git_reflog_drop(reflog, 0, 0)) { error = nativeError(); return result; }
  for (auto it = entries.crbegin(); it != entries.crend(); ++it)
    if (git_reflog_append(reflog, &it->id, it->signature, it->message.constData())) { error = nativeError(); return result; }
  if (git_transaction_set_reflog(transaction, "refs/stash", reflog) ||
      (selectedIndex == 0 && git_transaction_set_target(transaction, "refs/stash", &replacement, nullptr, nullptr)) ||
      git_transaction_commit(transaction)) {
    error = nativeError(); return result;
  }
  result.changed = true;
  return result;
}
