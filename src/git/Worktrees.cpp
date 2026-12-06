// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Worktrees.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out, bool captureMessages = false,
            const QByteArray &input = {}) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("LC_ALL", "C"); env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_NO_LAZY_FETCH", "1");
  process.setProcessEnvironment(env); process.setWorkingDirectory(root);
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished(); return QObject::tr("The worktree operation timed out. Refresh Worktrees to inspect its result.");
  }
  out = process.readAllStandardOutput();
  const auto diagnostics = process.readAllStandardError();
  if (captureMessages) out += diagnostics;
  if (process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return {};
  auto error = QString::fromUtf8(diagnostics).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not complete the worktree operation.") : error;
}
QString normalized(const QString &path) {
  const QFileInfo info(path);
  const auto canonical = info.canonicalFilePath();
  return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}
QString pending(const QString &gitdir) {
  for (const auto marker : {"HEAD.lock", "index.lock", "MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD",
                           "BISECT_START", "rebase-merge", "rebase-apply", "sequencer", "gitflow/state/merge.json"})
    if (QFileInfo::exists(QDir(gitdir).filePath(marker)))
      return QObject::tr("A locked or pending Git operation protects this worktree. Finish or abort that operation first: %1").arg(gitdir);
  const QDir dir(gitdir);
  const auto backups = dir.entryInfoList({"undo-index-backup-*", "git-manager-*"}, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
  QString retained;
  if (!backups.isEmpty()) retained = backups.first().absoluteFilePath();
  if (QFileInfo(dir.filePath("git-manager")).isSymLink()) retained = dir.filePath("git-manager");
  QDirIterator recovery(dir.filePath("git-manager"), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
  if (recovery.hasNext()) retained = recovery.next();
  if (!retained.isEmpty())
    return QObject::tr("Saved staging or Git Manager recovery data must be kept: %1. Recover Saved Staging or finish the recovery operation; otherwise export and review these files before removing their metadata.").arg(retained);
  return {};
}
QString historyProtection(const QString &directory, const QString &gitdir, const QString &head) {
  QSet<QByteArray> commits;
  static const QRegularExpression oid("\\A[0-9a-f]{40}(?:[0-9a-f]{24})?\\z");
  const auto add = [&](const QByteArray &value) {
    if (value.isEmpty() || value == QByteArray(value.size(), '0')) return true;
    if (!oid.match(QString::fromLatin1(value)).hasMatch()) return false;
    commits.insert(value); return true;
  };
  if (!add(head.toLatin1())) return QObject::tr("Cannot safely review the worktree HEAD.");
  QFile log(QDir(gitdir).filePath("logs/HEAD"));
  if (log.exists()) {
    if (!log.open(QIODevice::ReadOnly)) return log.errorString();
    while (!log.atEnd()) {
      const auto fields = log.readLine().split(' ');
      if (fields.size() < 2 || !add(fields[0]) || !add(fields[1]))
        return QObject::tr("Cannot safely review the worktree HEAD reflog: %1").arg(log.fileName());
    }
  }
  if (commits.isEmpty()) return {};
  QByteArray input;
  for (const auto &commit : commits) input += commit + '\n';
  QByteArray out;
  auto error = run(directory, {"rev-list", "--max-count=1", "--not", "--branches", "--tags", "--stdin"}, out, false, input);
  if (!error.isEmpty()) return error;
  if (!out.trimmed().isEmpty()) return QObject::tr("Worktree history contains a commit with no local branch or tag: %1. Use Keep Commit as Branch before removing or pruning this worktree; then review again.").arg(QString::fromLatin1(out).trimmed());
  return {};
}
}

git::WorktreeList git::Worktrees::list(const QString &directory) {
  WorktreeList result;
  result.error = run(directory, {"worktree", "list", "--porcelain", "-z"}, result.topology);
  if (!result.error.isEmpty()) return result;
  WorktreeInfo entry;
  const auto finish = [&] {
    if (entry.path.isEmpty()) return;
    entry.main = result.entries.isEmpty();
    entry.current = normalized(entry.path) == normalized(directory);
    result.entries << entry; entry = {};
  };
  for (const auto &field : result.topology.split('\0')) {
    if (field.startsWith("worktree ")) { finish(); entry.path = QString::fromUtf8(field.mid(9)); }
    else if (field.startsWith("HEAD ")) entry.oid = QString::fromLatin1(field.mid(5));
    else if (field.startsWith("branch ")) entry.branch = QString::fromUtf8(field.mid(7));
    else if (field == "bare") entry.bare = true;
    else if (field == "locked" || field.startsWith("locked ")) entry.locked = field.size() > 7 ? QString::fromUtf8(field.mid(7)) : QObject::tr("Locked");
    else if (field == "prunable" || field.startsWith("prunable ")) entry.prunable = field.size() > 9 ? QString::fromUtf8(field.mid(9)) : QObject::tr("Obsolete");
    else if (field.isEmpty()) finish();
  }
  finish();
  QByteArray refs;
  result.error = run(directory, {"for-each-ref", "--format=%(refname)%00%(objectname)", "refs/heads/"}, refs);
  if (!result.error.isEmpty()) return result;
  for (const auto &line : refs.split('\n')) {
    const auto fields = line.split('\0');
    if (fields.size() == 2) result.branches.insert(QString::fromUtf8(fields[0].mid(11)), QString::fromLatin1(fields[1]));
  }
  return result;
}

git::WorktreeResult git::Worktrees::create(const QString &directory, const QString &path,
    CreateMode mode, const QString &branch, const QString &start) {
  WorktreeResult result; result.path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
  if (mode != ExistingBranch && mode != NewBranch && mode != Detached) { result.error = QObject::tr("Choose a supported worktree creation mode."); return result; }
  if (path.trimmed().isEmpty() || !QDir::isAbsolutePath(path)) { result.error = QObject::tr("Choose an absolute path for the new worktree."); return result; }
  if (QFileInfo::exists(result.path) || QFileInfo(result.path).isSymLink()) { result.error = QObject::tr("The destination already exists. Choose a new directory; existing files will not be reused."); return result; }
  const auto listing = list(directory);
  if (!listing.error.isEmpty()) { result.error = listing.error; return result; }
  QByteArray out;
  result.error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!result.error.isEmpty()) return result;
  const auto common = normalized(QString::fromUtf8(out).trimmed());
  const auto parent = QFileInfo(result.path).dir().canonicalPath();
  if (parent.isEmpty()) { result.error = QObject::tr("The parent directory must already exist. Choose an existing parent directory."); return result; }
  result.path = QDir(parent).filePath(QFileInfo(result.path).fileName());
  if (result.path == common || result.path.startsWith(common + '/')) { result.error = QObject::tr("A worktree cannot be created inside Git's metadata directory."); return result; }
  QStringList args{"worktree", "add"};
  QString target;
  if (mode == ExistingBranch) {
    if (!listing.branches.contains(branch)) { result.error = QObject::tr("Choose an existing local branch."); return result; }
    for (const auto &entry : listing.entries) if (entry.branch == "refs/heads/" + branch) {
      result.error = QObject::tr("This branch is already checked out in %1. Open that worktree or choose another branch.").arg(entry.path); return result;
    }
    target = branch;
  } else {
    result.error = run(directory, {"rev-parse", "--verify", "--end-of-options", start + "^{commit}"}, out);
    if (!result.error.isEmpty()) return result;
    target = QString::fromLatin1(out).trimmed();
    if (mode == NewBranch) {
      result.error = run(directory, {"check-ref-format", "--branch", branch}, out);
      if (!result.error.isEmpty()) return result;
      if (listing.branches.contains(branch)) { result.error = QObject::tr("The new branch already exists. Use Existing Branch or choose another name."); return result; }
      args << "-b" << branch;
    } else args << "--detach";
  }
  args << "--" << result.path << target;
  result.error = run(directory, args, out);
  result.changed = result.error.isEmpty();
  if (!result.error.isEmpty()) result.error += '\n' + QObject::tr("Refresh Worktrees and branches before retrying; Git may have created part of the requested worktree.");
  return result;
}

git::WorktreeReview git::Worktrees::inspectRemoval(const QString &directory, const QString &path) {
  WorktreeReview result;
  const auto listing = list(directory); result.topology = listing.topology; result.error = listing.error;
  if (!result.error.isEmpty()) return result;
  bool found = false;
  for (const auto &entry : listing.entries) if (normalized(entry.path) == normalized(path)) { result.entry = entry; found = true; break; }
  if (!found) result.error = QObject::tr("The worktree is no longer registered. Refresh the list.");
  else if (result.entry.main || result.entry.current) result.error = QObject::tr("The main or current worktree cannot be removed here. Open another worktree first.");
  else if (!result.entry.locked.isEmpty()) result.error = QObject::tr("The worktree is locked: %1. Unlock it explicitly with Git before removal.").arg(result.entry.locked);
  else if (!result.entry.prunable.isEmpty() || !QFileInfo(result.entry.path).isDir()) result.error = QObject::tr("This worktree is unavailable. Use Prune Obsolete to review its stale metadata.");
  if (!result.error.isEmpty()) return result;
  QByteArray out;
  result.error = run(result.entry.path, {"rev-parse", "--path-format=absolute", "--git-dir"}, out);
  if (!result.error.isEmpty()) return result;
  const auto gitdir = QString::fromUtf8(out).trimmed();
  result.error = pending(gitdir);
  if (!result.error.isEmpty()) return result;
  result.error = historyProtection(directory, gitdir, result.entry.oid);
  if (!result.error.isEmpty()) return result;
  result.error = run(result.entry.path, {"ls-files", "-v", "-z"}, out);
  if (!result.error.isEmpty()) return result;
  for (const auto &entry : out.split('\0')) {
    if (entry.isEmpty()) continue;
    const char flag = entry.at(0);
    if (flag == 'S' || (flag >= 'a' && flag <= 'z')) {
      result.error = QObject::tr("An index entry uses assume-unchanged or skip-worktree: %1. Clear these flags in Local → Index Flags and review the working files before removal.").arg(QString::fromUtf8(entry.mid(2))); return result;
    }
  }
  if (!result.error.isEmpty()) return result;
  result.error = run(result.entry.path, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignored=matching"}, result.status);
  if (result.error.isEmpty() && !result.status.isEmpty()) result.error = QObject::tr("The worktree has modified, untracked or ignored files. Commit, stash or move those files before removal. Nothing was removed.");
  return result;
}

git::WorktreeResult git::Worktrees::remove(const QString &directory, const WorktreeReview &reviewed) {
  WorktreeResult result; result.path = reviewed.entry.path;
  if (!reviewed.error.isEmpty()) { result.error = reviewed.error; return result; }
  const auto fresh = inspectRemoval(directory, reviewed.entry.path);
  result.error = fresh.error;
  if (!result.error.isEmpty()) return result;
  if (fresh.topology != reviewed.topology || fresh.status != reviewed.status) { result.error = QObject::tr("Worktrees changed after review. Review removal again."); return result; }
  QByteArray out;
  // No --force: Git rechecks tracked/untracked changes and worktree locks.
  result.error = run(directory, {"worktree", "remove", "--", fresh.entry.path}, out);
  result.changed = result.error.isEmpty(); return result;
}

git::WorktreePruneReview git::Worktrees::inspectPrune(const QString &directory) {
  WorktreePruneReview result;
  const auto listing = list(directory); result.topology = listing.topology; result.error = listing.error;
  if (!result.error.isEmpty()) return result;
  QByteArray out;
  result.error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!result.error.isEmpty()) return result;
  const QDir metadata(QDir(QString::fromUtf8(out).trimmed()).filePath("worktrees"));
  for (const auto &dir : metadata.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (dir.isSymLink()) { result.error = QObject::tr("Cannot safely review symbolic worktree metadata: %1").arg(dir.absoluteFilePath()); return result; }
    QFile file(QDir(dir.absoluteFilePath()).filePath("gitdir"));
    if (!file.open(QIODevice::ReadOnly)) { result.error = file.errorString(); return result; }
    const auto gitfile = QString::fromUtf8(file.readAll()).trimmed();
    if (!QFileInfo::exists(gitfile) && !QFileInfo::exists(QDir(dir.absoluteFilePath()).filePath("locked"))) {
      result.error = pending(dir.absoluteFilePath());
      if (!result.error.isEmpty()) return result;
      QFile head(QDir(dir.absoluteFilePath()).filePath("HEAD"));
      if (!head.open(QIODevice::ReadOnly)) { result.error = head.errorString(); return result; }
      const auto rawHead = head.readAll().trimmed();
      QString oid;
      if (rawHead.startsWith("ref: ")) {
        result.error = run(directory, {"rev-parse", "--verify", "--end-of-options", QString::fromUtf8(rawHead.mid(5)) + "^{commit}"}, out);
        if (!result.error.isEmpty()) return result;
        oid = QString::fromLatin1(out).trimmed();
      } else oid = QString::fromLatin1(rawHead);
      result.error = historyProtection(directory, dir.absoluteFilePath(), oid);
      if (!result.error.isEmpty()) return result;
      const auto indexCheck = run(directory, {"--git-dir=" + dir.absoluteFilePath(), "diff", "--cached", "--quiet", oid, "--"}, out);
      if (!indexCheck.isEmpty()) { result.error = QObject::tr("Obsolete worktree metadata contains staging that cannot safely be discarded: %1. Restore or export its index before pruning.").arg(dir.absoluteFilePath()); return result; }
    }
  }
  result.error = run(directory, {"worktree", "prune", "--dry-run", "--verbose", "--expire", "now"}, result.preview, true);
  return result;
}

git::WorktreeResult git::Worktrees::prune(const QString &directory, const WorktreePruneReview &reviewed) {
  WorktreeResult result;
  if (!reviewed.error.isEmpty()) { result.error = reviewed.error; return result; }
  const auto fresh = inspectPrune(directory); result.error = fresh.error;
  if (!result.error.isEmpty()) return result;
  if (fresh.topology != reviewed.topology || fresh.preview != reviewed.preview) { result.error = QObject::tr("Obsolete worktrees changed after review. Review pruning again."); return result; }
  if (fresh.preview.isEmpty()) return result;
  QByteArray out;
  result.error = run(directory, {"worktree", "prune", "--verbose", "--expire", "now"}, out);
  result.changed = result.error.isEmpty(); return result;
}

git::WorktreeResult git::Worktrees::keepCommit(const QString &directory, const QString &commit, const QString &branch) {
  WorktreeResult result; QByteArray out;
  result.error = run(directory, {"check-ref-format", "--branch", branch}, out);
  if (!result.error.isEmpty()) return result;
  result.error = run(directory, {"rev-parse", "--verify", "--end-of-options", commit + "^{commit}"}, out);
  if (!result.error.isEmpty()) return result;
  const auto oid = QString::fromLatin1(out).trimmed();
  result.error = run(directory, {"branch", "--", branch, oid}, out);
  result.changed = result.error.isEmpty(); return result;
}
