// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SelectiveStash.h"
#include "ApplicationOperation.h"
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
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryFile>
#include <algorithm>
#ifdef Q_OS_UNIX
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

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
QString readWorking(const QString &path, git::StashWorkingFile &file) {
#ifdef Q_OS_UNIX
  const auto native = QFile::encodeName(path);
  struct stat info;
  if (::lstat(native.constData(), &info))
    return errno == ENOENT ? QString() : QString::fromLocal8Bit(std::strerror(errno));
  file.exists = true;
  file.symbolicLink = S_ISLNK(info.st_mode);
  if (file.symbolicLink) {
    file.mode = 0120000;
    // readlink returns the stored target bytes, including dangling, relative,
    // absolute and non-UTF-8 targets. Opening this path would read its target.
    QByteArray target(qMax<qint64>(256, info.st_size + 1), Qt::Uninitialized);
    while (true) {
      const auto size = ::readlink(native.constData(), target.data(), size_t(target.size()));
      if (size < 0) return QString::fromLocal8Bit(std::strerror(errno));
      if (size < target.size()) { target.resize(size); file.bytes = target; return {}; }
      target.resize(target.size() * 2);
    }
  }
  if (!S_ISREG(info.st_mode)) return QObject::tr("Select files or symbolic links rather than directories or submodules.");
  const int fd = ::open(native.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return QString::fromLocal8Bit(std::strerror(errno));
  struct stat opened;
  if (::fstat(fd, &opened) || !S_ISREG(opened.st_mode)) {
    ::close(fd); return QObject::tr("The working file changed type while preparing the stash. Review it again.");
  }
  QFile source;
  if (!source.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
    ::close(fd); return source.errorString();
  }
  file.mode = (opened.st_mode & 0111) ? 0100755 : 0100644;
  file.permissions = source.permissions();
  file.bytes = source.readAll();
  return source.error() == QFileDevice::NoError ? QString() : source.errorString();
#else
  const QFileInfo info(path);
  if (info.isSymLink()) return QObject::tr("Native symbolic-link snapshots are not supported on this platform.");
  file.exists = info.exists();
  if (!file.exists) return {};
  if (!info.isFile()) return QObject::tr("Select files rather than directories or submodules.");
  file.permissions = info.permissions();
  file.mode = info.isExecutable() ? 0100755 : 0100644;
  return read(path, file.bytes);
#endif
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
  if (git::hasPendingApplicationOperation(gitdir))
    return QObject::tr("Finish or abort the pending history operation before applying or creating a stash.");
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply",
                            "sequencer", "BISECT_START", "BISECT_LOG", "gitflow/state/merge.json"})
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

git::SelectiveStashResult git::SelectiveStash::inspectAll(const QString &workdir) {
  SelectiveStashResult result;
  QByteArray status;
  result.error = run(workdir, {"status", "--porcelain=v1", "-z", "--no-renames", "--untracked-files=all"}, status);
  if (!result.ok()) return result;
  QStringList paths;
  for (const auto &record : status.split('\0')) {
    if (record.isEmpty()) continue;
    if (record.size() < 4 || record[2] != ' ') {
      result.error = QObject::tr("Git returned an invalid file status. Refresh before stashing."); return result;
    }
    const auto path = QString::fromUtf8(record.mid(3));
    if (path.toUtf8() != record.mid(3)) {
      result.error = QObject::tr("A changed filename is not valid UTF-8. Save these changes with Git before continuing."); return result;
    }
    paths << path;
  }
  if (paths.isEmpty()) {
    result.error = QObject::tr("There are no changes to stash. Ignored files are not included."); return result;
  }
  result = inspect(workdir, paths);
  result.snapshot.allChanges = true;
  return result;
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
    const auto parts = path.split('/');
    for (int part = 0; part < parts.size(); ++part) {
      absolute = QDir(absolute).filePath(parts[part]);
      if (part + 1 < parts.size() && QFileInfo(absolute).isSymLink()) {
        error = QObject::tr("A selected path traverses a symbolic-link directory. Select the link itself instead."); return result;
      }
    }
    StashWorkingFile file;
    file.path = path;
    error = readWorking(absolute, file);
    if (!error.isEmpty()) return result;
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
        (fields[1] != "100644" && fields[1] != "100755" && fields[1] != "120000")) {
      error = QObject::tr("Selected files must have ordinary or symbolic-link, unconflicted index entries without Assume Unchanged or Skip Worktree.");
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
  if (message.contains(QChar::Null)) {
    error = QObject::tr("The stash description cannot contain a NUL character."); return result;
  }
  QFile indexLock(snapshot.indexPath + ".lock");
  if (!indexLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    error = QObject::tr("The index is locked by another Git operation. Wait for it to finish, then try again."); return result;
  }
  const auto unlock = qScopeGuard([&] { indexLock.close(); indexLock.remove(); });
  const auto current = snapshot.allChanges ? inspectAll(snapshot.workdir) : inspect(snapshot.workdir, snapshot.paths);
  if (!current.ok()) { error = current.error; return result; }
  const auto &now = current.snapshot;
  if (now.indexPath != snapshot.indexPath || now.gitdir != snapshot.gitdir || now.headKey != snapshot.headKey ||
      now.paths != snapshot.paths || now.indexBytes != snapshot.indexBytes || now.selectedIndex != snapshot.selectedIndex || now.working != snapshot.working) {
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
  QByteArray expectedIndexTree;
  if (error.isEmpty()) error = run(snapshot.workdir, {"write-tree"}, expectedIndexTree, {}, isolatedPath);
  if (error.isEmpty()) error = run(snapshot.workdir,
      {"reset", "-q", "HEAD", "--pathspec-from-file=-", "--pathspec-file-nul"}, out, input, updatedPath);
  if (!error.isEmpty()) return result;
  QByteArray indexBytes;
  error = read(updatedPath, indexBytes);
  if (!error.isEmpty()) return result;
  QList<QByteArray> expectedWorking;
  QList<QByteArray> expectedModes;
  QByteArray filemode;
  error = run(snapshot.workdir, {"config", "--bool", "core.filemode"}, filemode, {}, {}, true);
  if (!error.isEmpty()) return result;
  for (const auto &file : snapshot.working) {
    auto mode = QByteArray::number(file.mode, 8);
    if (!file.symbolicLink && filemode.trimmed() == "false") {
      for (const auto &record : snapshot.selectedIndex.split('\0')) {
        const auto tab = record.indexOf('\t');
        if (tab < 0 || record.mid(tab + 1) != file.path.toUtf8()) continue;
        const auto fields = record.left(tab).split(' ');
        if (fields.size() == 4 && (fields[1] == "100644" || fields[1] == "100755")) mode = fields[1];
      }
    }
    QByteArray hash;
    if (file.exists) {
      QStringList args{"hash-object"};
      // Git stores link targets as raw blobs; attributes and clean filters
      // apply only to ordinary file contents.
      if (file.symbolicLink) args << "--no-filters";
      else args << "--path=" + file.path;
      args << "--stdin";
      error = run(snapshot.workdir, args, hash, file.bytes, isolatedPath);
    }
    if (!error.isEmpty()) return result;
    expectedWorking << hash.trimmed();
    expectedModes << mode;
  }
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
  QByteArray actualIndexTree;
  error = run(snapshot.workdir, {"rev-parse", QString::fromLatin1(result.stashId) + "^2^{tree}"}, actualIndexTree);
  if (error.isEmpty() && actualIndexTree != expectedIndexTree)
    error = QObject::tr("The saved stash index does not match the reviewed staging. The stash was retained for recovery.");
  // Read actual saved blobs, rather than treating a new refs/stash as proof that
  // all reviewed working content was captured. Git's clean filters define the
  // stored blob; snapshot bytes remain the source for this verification.
  for (int i = 0; i < snapshot.working.size(); ++i) {
    const auto &file = snapshot.working[i];
    if (!error.isEmpty()) break;
    const auto id = QString::fromLatin1(result.stashId);
    QByteArray tracked;
    error = run(snapshot.workdir, {"ls-tree", "-z", id, "--", file.path}, tracked);
    if (!error.isEmpty()) break;
    const auto target = tracked.isEmpty() ? id + "^3" : id;
    QByteArray entry;
    if (tracked.isEmpty()) {
      // A third parent exists only when there were untracked files.
      QByteArray third;
      run(snapshot.workdir, {"rev-parse", "--verify", "--quiet", id + "^3"}, third, {}, {}, true);
      if (!third.trimmed().isEmpty()) error = run(snapshot.workdir, {"ls-tree", "-z", target, "--", file.path}, entry);
    } else entry = tracked;
    if (!error.isEmpty()) break;
    if (!file.exists) {
      if (!entry.isEmpty()) error = QObject::tr("The saved stash did not retain a reviewed file deletion.");
      continue;
    }
    const auto tab = entry.indexOf('\t');
    const auto fields = entry.left(tab).split(' ');
    if (tab < 0 || fields.size() != 3 || fields[2] != expectedWorking[i] || fields[0] != expectedModes[i])
      error = QObject::tr("The saved stash does not contain the reviewed content of %1. The stash was retained for recovery.").arg(file.path);
  }
  if (!error.isEmpty()) return result;
  QByteArray head, index;
  error = headKey(snapshot.workdir, head);
  if (error.isEmpty()) error = read(snapshot.indexPath, index);
  if (error.isEmpty() && (head != snapshot.headKey || index != snapshot.indexBytes))
    error = QObject::tr("HEAD or the index changed during stashing. The saved stash is available for recovery; the original index was kept.");
  if (!error.isEmpty()) return result;
  AtomicSaveFile save(snapshot.indexPath);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(indexBytes) != indexBytes.size() || !save.commit())
    error = save.errorString();
  return result;
}

git::SelectiveStashResult git::SelectiveStash::inspectApply(const QString &workdir, const QByteArray &stashId) {
  SelectiveStashResult result; auto &s = result.applySnapshot; s.workdir = workdir; s.stashId = stashId;
  if (!QRegularExpression("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z").match(QString::fromLatin1(stashId)).hasMatch()) {
    result.error = QObject::tr("Select a complete stash ID before applying changes."); return result;
  }
  QByteArray out;
  result.error = run(workdir, {"reflog", "show", "--format=%H", "refs/stash"}, out); if (!result.ok()) return result;
  if (out.split('\n').count(stashId) != 1) { result.error = QObject::tr("This stash no longer exists or its identity is ambiguous. Refresh the stash list."); return result; }
  result.error = run(workdir, {"rev-parse", "--absolute-git-dir"}, out); if (!result.ok()) return result;
  result.error = pending(workdir, QString::fromUtf8(out).trimmed()); if (!result.ok()) return result;
  result.error = headKey(workdir, s.headKey); if (!result.ok()) return result;
  result.error = run(workdir, {"ls-files", "--stage", "-v", "-z"}, s.indexEntries); if (!result.ok()) return result;
  result.error = run(workdir, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignore-submodules=none"}, s.status); if (!result.ok()) return result;
  QSet<QByteArray> paths;
  const auto id = QString::fromLatin1(stashId);
  for (const auto &target : {id, id + "^2"}) {
    result.error = run(workdir, {"diff-tree", "--no-commit-id", "--no-renames", "--name-only", "-r", "-z", id + "^1", target}, out);
    if (!result.ok()) return result;
    for (const auto &path : out.split('\0')) if (!path.isEmpty()) paths.insert(path);
  }
  result.error = run(workdir, {"rev-parse", "--verify", "--quiet", id + "^3"}, out, {}, {}, true); if (!result.ok()) return result;
  if (!out.trimmed().isEmpty()) {
    result.error = run(workdir, {"ls-tree", "-r", "--name-only", "-z", id + "^3"}, out); if (!result.ok()) return result;
    for (const auto &path : out.split('\0')) if (!path.isEmpty()) paths.insert(path);
  }
  auto sorted = paths.values(); std::sort(sorted.begin(), sorted.end());
  for (const auto &path : sorted) {
    StashWorkingFile file; file.path = QString::fromUtf8(path);
    if (file.path.toUtf8() != path || QDir::isAbsolutePath(file.path) || file.path.startsWith("../") || QDir::cleanPath(file.path) != file.path ||
        file.path.compare(".git", Qt::CaseInsensitive) == 0 || file.path.startsWith(".git/", Qt::CaseInsensitive)) {
      result.error = QObject::tr("A stash path cannot be reviewed safely. Inspect it with Git before applying."); return result;
    }
    auto absolute = workdir; const auto parts = file.path.split('/');
    for (int i = 0; i < parts.size(); ++i) {
      absolute = QDir(absolute).filePath(parts[i]);
      if (i + 1 < parts.size() && QFileInfo(absolute).isSymLink()) { result.error = QObject::tr("A stash path traverses a symbolic-link directory. Inspect it before applying."); return result; }
    }
    result.error = readWorking(absolute, file); if (!result.ok()) return result;
    s.working << file;
  }
  return result;
}

git::SelectiveStashResult git::SelectiveStash::applyReviewed(const StashApplySnapshot &snapshot, bool pop, bool restoreIndex) {
  const auto same = [](const StashApplySnapshot &a, const StashApplySnapshot &b) {
    return a.workdir == b.workdir && a.stashId == b.stashId && a.headKey == b.headKey &&
        a.indexEntries == b.indexEntries && a.status == b.status && a.working == b.working;
  };
  auto reviewed = inspectApply(snapshot.workdir, snapshot.stashId);
  if (!reviewed.ok()) return reviewed;
  if (!same(snapshot, reviewed.applySnapshot)) {
    reviewed.error = QObject::tr("HEAD, staging or working files changed after review. The stash was not applied. Review the current files before retrying."); return reviewed;
  }
  auto result = apply(snapshot.workdir, snapshot.stashId, pop, restoreIndex);
  result.applySnapshot = snapshot;
  if (!result.ok()) {
    const auto after = inspectApply(snapshot.workdir, snapshot.stashId);
    if (after.ok() && same(snapshot, after.applySnapshot)) {
      result.changed = false;
      result.retryWithoutIndex = restoreIndex;
    }
  }
  return result;
}

git::SelectiveStashResult git::SelectiveStash::apply(const QString &workdir, const QByteArray &stashId, bool pop, bool restoreIndex) {
  SelectiveStashResult result;
  result.stashId = stashId;
  QByteArray before;
  // Recovery refs keep a saved stash reachable even after a manual Drop.
  // Missing refs/stash is therefore valid for a non-dropping recovery Apply.
  QByteArray stashRef;
  result.error = run(workdir, {"rev-parse", "--verify", "--quiet", "refs/stash"}, stashRef, {}, {}, true);
  if (result.ok() && !stashRef.trimmed().isEmpty())
    result.error = run(workdir, {"reflog", "show", "--format=%H", "refs/stash"}, before);
  if (!result.ok()) return result;
  auto ids = before.split('\n');
  bool anchored = false;
  if (!pop && ids.count(stashId) == 0 && !stashId.isEmpty()) {
    QByteArray anchors, tree;
    result.error = run(workdir, {"for-each-ref", "--format=%(objectname)", "refs/git-manager/"}, anchors);
    if (!result.ok()) return result;
    anchored = anchors.split('\n').contains(stashId);
    if (anchored) {
      result.error = run(workdir, {"rev-parse", "--verify", QString::fromLatin1(stashId) + "^2^{tree}"}, tree);
      if (!result.ok()) return result;
    }
  }
  if (stashId.isEmpty() || (ids.count(stashId) != 1 && !anchored)) {
    result.error = QObject::tr("This stash no longer exists or its identity is ambiguous. Refresh the stash list."); return result;
  }
  QByteArray gitdir;
  result.error = run(workdir, {"rev-parse", "--absolute-git-dir"}, gitdir);
  if (result.ok()) result.error = pending(workdir, QString::fromUtf8(gitdir).trimmed());
  if (!result.ok()) return result;
  QByteArray out;
  result.changed = true; // A failed apply can still leave conflict entries/files.
  QStringList args{"stash", "apply"};
  if (restoreIndex) args << "--index";
  args << QString::fromLatin1(stashId);
  result.error = run(workdir, args, out);
  if (!result.ok() || !pop) return result;
  QByteArray after;
  result.error = run(workdir, {"reflog", "show", "--format=%H", "refs/stash"}, after);
  if (result.ok() && before != after)
    result.error = QObject::tr("The stash list changed during Apply. The applied stash was kept; inspect it before dropping it.");
  if (!result.ok()) return result;
  result.error = run(workdir, {"stash", "drop", QString("stash@{%1}").arg(ids.indexOf(stashId))}, out);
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
