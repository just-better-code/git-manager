// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "BranchCleanup.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QRegularExpression>
#include <memory>
#include <vector>

namespace {
QProcessEnvironment environment() {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0");
  env.insert("GIT_NO_LAZY_FETCH", "1"); env.insert("LC_ALL", "C"); return env;
}
QString run(const QString &directory, const QStringList &args, QByteArray &out, int *exitCode = nullptr) {
  QProcess p; p.setProcessEnvironment(environment()); p.setWorkingDirectory(directory);
  p.start("git", args); p.closeWriteChannel();
  if (!p.waitForStarted(10000)) return p.errorString();
  if (!p.waitForFinished(30000)) { p.kill(); p.waitForFinished(); return QObject::tr("Branch cleanup timed out."); }
  out = p.readAllStandardOutput();
  if (exitCode) *exitCode = p.exitCode();
  if (p.exitStatus() == QProcess::NormalExit && (p.exitCode() == 0 || (exitCode && p.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not inspect or delete this branch.") : error;
}
QString worktreeGitdirs(const QString &directory, QStringList &gitdirs, const QString &branch, QString &warning) {
  QByteArray out;
  auto error = run(directory, {"worktree", "list", "--porcelain", "-z"}, out);
  if (!error.isEmpty()) return error;
  QString path;
  for (const auto &field : out.split('\0')) {
    if (field.startsWith("worktree ")) path = QString::fromUtf8(field.mid(9));
    else if (field == "branch " + branch.toUtf8()) warning = QObject::tr("Checked out in %1. Switch that worktree to another branch first.").arg(path);
  }
  // A prunable worktree may have no working directory, while its HEAD and
  // pending-operation ownership still exist in the common Git directory.
  error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!error.isEmpty()) return error;
  const QDir common(QString::fromUtf8(out).trimmed());
  gitdirs << common.absolutePath();
  const QDir linked(common.filePath("worktrees"));
  for (const auto &entry : linked.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
    if (!entry.isSymLink()) gitdirs << entry.absoluteFilePath();
  for (const auto &gitdir : gitdirs) {
    QFile head(QDir(gitdir).filePath("HEAD"));
    if (!head.exists()) continue;
    if (!head.open(QIODevice::ReadOnly)) return head.errorString();
    const auto value = QString::fromUtf8(head.readAll()).trimmed();
    if (value == "ref: " + branch)
      warning = QObject::tr("A worktree HEAD owns this branch (%1), including retained metadata for prunable worktrees. Switch it or prune that worktree first.").arg(gitdir);
    for (const auto marker : {"rebase-merge/head-name", "rebase-apply/head-name", "BISECT_START"}) {
      QFile file(QDir(gitdir).filePath(marker));
      if (!file.exists()) continue;
      if (!file.open(QIODevice::ReadOnly)) return file.errorString();
      const auto owner = QString::fromUtf8(file.readAll()).trimmed();
      if (owner == branch || owner == branch.mid(11)) warning = QObject::tr("A pending operation in %1 owns this branch.").arg(gitdir);
    }
  }
  gitdirs.removeDuplicates(); gitdirs.sort(); return {};
}
QString safety(const QString &directory, const git::MissingUpstreamBranch &branch, bool *unmerged = nullptr,
               QStringList *directories = nullptr) {
  QStringList gitdirs; QString warning;
  auto error = worktreeGitdirs(directory, gitdirs, branch.name, warning);
  if (!error.isEmpty()) return error;
  if (directories) *directories = gitdirs;
  if (!warning.isEmpty()) return warning;
  QByteArray out;
  int status = 0;
  error = run(directory, {"merge-base", "--is-ancestor", branch.oid, "HEAD"}, out, &status);
  if (!error.isEmpty()) return error;
  if (unmerged) *unmerged = status == 1;
  return status == 0 || status == 1 ? QString() : QObject::tr("Could not check whether this branch is merged.");
}
QString command(QProcess &p, const QByteArray &instruction, const QByteArray &expected) {
  p.write(instruction + '\n');
  if (!p.waitForBytesWritten(10000)) return p.errorString();
  QByteArray response;
  while (!response.contains('\n')) {
    if (!p.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Git did not lock the branch for cleanup.") : error;
    }
    response += p.readAllStandardOutput();
  }
  return response.trimmed() == expected ? QString() : QObject::tr("Git did not confirm branch cleanup.");
}
}

git::BranchCleanupResult git::BranchCleanup::inspect(const QString &directory, const QString &remote,
    const QStringList &advertised, bool advertisementKnown) {
  BranchCleanupResult result;
  QByteArray out;
  result.error = run(directory, {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(upstream)%00%(upstream:remotename)%00%(upstream:remoteref)%00%(upstream:track)%00%(symref)", "refs/heads/"}, out);
  if (!result.error.isEmpty()) return result;
  QByteArray url, mappings, resolvedUrl;
  result.error = run(directory, {"config", "--null", "--get-all", "remote." + remote + ".url"}, url);
  if (result.error.isEmpty()) result.error = run(directory, {"config", "--null", "--get-all", "remote." + remote + ".fetch"}, mappings);
  if (result.error.isEmpty()) result.error = run(directory, {"remote", "get-url", remote}, resolvedUrl);
  if (!result.error.isEmpty()) return result;
  for (const auto &line : out.split('\n')) {
    if (line.isEmpty()) continue;
    const auto fields = line.split('\0');
    if (fields.size() != 7) { result.error = QObject::tr("Unexpected upstream information from Git."); return result; }
    if (QString::fromUtf8(fields[3]) != remote || fields[4].isEmpty()) continue;
    const bool pruned = fields[5] == "[gone]";
    const auto remoteRef = QString::fromUtf8(fields[4]);
    if (!pruned && !(advertisementKnown && !advertised.contains(remoteRef))) continue;
    MissingUpstreamBranch branch;
    branch.name = QString::fromUtf8(fields[0]); branch.oid = QString::fromLatin1(fields[1]);
    branch.upstream = QString::fromUtf8(fields[2]); branch.remote = remote; branch.remoteRef = remoteRef; branch.pruned = pruned;
    branch.remoteUrl = QString::fromUtf8(url.split('\0').value(0)); branch.fetchMappings = mappings;
    branch.rawUrls = url; branch.resolvedFetchUrl = resolvedUrl;
    branch.advertisedMissing = advertisementKnown && !advertised.contains(remoteRef);
    QByteArray cached;
    result.error = run(directory, {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(symref)", branch.upstream}, cached);
    if (!result.error.isEmpty()) return result;
    QByteArray cachedSymbolic;
    for (const auto &line : cached.split('\n')) {
      const auto values = line.split('\0');
      if (QString::fromUtf8(values.value(0)) != branch.upstream) continue;
      branch.upstreamOid = QString::fromLatin1(values.value(1)); cachedSymbolic = values.value(2);
    }
    branch.warning = fields[6].isEmpty() ? safety(directory, branch, &branch.unmerged) : QObject::tr("Symbolic branches are not deleted by cleanup.");
    if (!cachedSymbolic.isEmpty()) branch.warning = QObject::tr("The remote-tracking branch is symbolic. Keep the local branch.");
    for (const auto &mapping : mappings.split('\0')) {
      if (mapping.isEmpty() || mapping.startsWith('^')) continue;
      if (!mapping.split(':').value(1).startsWith("refs/remotes/origin/"))
        branch.warning = QObject::tr("Remote fetch mappings need review before this branch can be deleted.");
    }
    if (!branch.upstream.startsWith("refs/remotes/origin/"))
      branch.warning = QObject::tr("Cleanup requires an upstream in origin's remote-tracking namespace.");
    result.branches << branch;
  }
  return result;
}

git::BranchCleanupResult git::BranchCleanup::remove(const QString &directory, const MissingUpstreamBranch &expected,
    bool deleteUnmerged) {
  BranchCleanupResult result;
  auto &error = result.error;
  if (!expected.name.startsWith("refs/heads/") || !expected.upstream.startsWith("refs/remotes/origin/") ||
      expected.remote != "origin" || (!expected.pruned && !expected.advertisedMissing)) {
    error = QObject::tr("Review a local branch whose remote branch was deleted first."); return result;
  }
  if (expected.unmerged && !deleteUnmerged) {
    error = QObject::tr("Explicit confirmation is required to delete an unmerged local branch."); return result;
  }
  QByteArray out;
  error = run(directory, {"check-ref-format", expected.name}, out);
  if (error.isEmpty()) error = run(directory, {"check-ref-format", expected.upstream}, out);
  if (!error.isEmpty()) return result;
  const QRegularExpression oidPattern("^[0-9a-fA-F]{40}([0-9a-fA-F]{24})?$");
  if (!oidPattern.match(expected.oid).hasMatch() ||
      (!expected.upstreamOid.isEmpty() && !oidPattern.match(expected.upstreamOid).hasMatch())) {
    error = QObject::tr("The reviewed branch object ID is invalid."); return result;
  }
  error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!error.isEmpty()) return result;
  const auto configPath = QDir(QString::fromUtf8(out).trimmed()).filePath("config");
  QFile configLock(configPath + ".lock");
  if (!configLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { error = QObject::tr("Repository configuration is locked by another operation."); return result; }
  auto unlockConfig = qScopeGuard([&] { configLock.close(); configLock.remove(); });
  QStringList gitdirs;
  bool unmerged = false;
  error = safety(directory, expected, &unmerged, &gitdirs);
  if (!error.isEmpty()) return result;
  if (unmerged && !deleteUnmerged) {
    error = QObject::tr("The branch is not merged. Review and confirm its deletion again."); return result;
  }
  std::vector<std::unique_ptr<QFile>> headLocks;
  auto unlockHeads = qScopeGuard([&] { for (const auto &lock : headLocks) { lock->close(); lock->remove(); } });
  for (const auto &gitdir : gitdirs) {
    auto lock = std::make_unique<QFile>(QDir(gitdir).filePath("HEAD.lock"));
    if (!lock->open(QIODevice::WriteOnly | QIODevice::NewOnly)) { error = QObject::tr("A worktree HEAD is locked by another operation."); return result; }
    headLocks.emplace_back(std::move(lock));
  }
  const auto validate = [&]() -> QString {
    const auto now = inspect(directory, expected.remote, {}, expected.advertisedMissing);
    if (!now.error.isEmpty()) return now.error;
    for (const auto &branch : now.branches)
      if (branch.name == expected.name && branch.oid == expected.oid && branch.remoteRef == expected.remoteRef && branch.upstream == expected.upstream &&
          branch.rawUrls == expected.rawUrls && branch.resolvedFetchUrl == expected.resolvedFetchUrl &&
          branch.fetchMappings == expected.fetchMappings && branch.pruned == expected.pruned && branch.upstreamOid == expected.upstreamOid &&
          branch.unmerged == expected.unmerged)
        return branch.warning;
    return QObject::tr("The branch or its upstream changed. Review cleanup again.");
  };
  error = validate();
  if (!error.isEmpty()) return result;
  // Prepare config cleanup from the latest bytes under the config lock. Other
  // branch settings are preserved, including changes since the dialog opened.
  QFile config(configPath);
  if (!config.open(QIODevice::ReadOnly)) { error = config.errorString(); return result; }
  const auto configBytes = config.readAll(); config.close();
  QTemporaryFile temporary(QFileInfo(configPath).dir().filePath("branch-cleanup-config-XXXXXX"));
  if (!temporary.open() || temporary.write(configBytes) != configBytes.size() || !temporary.flush()) { error = QObject::tr("Could not prepare branch configuration cleanup."); return result; }
  temporary.close();
  error = run(directory, {"config", "--file", temporary.fileName(), "--remove-section", "branch." + expected.name.mid(11)}, out);
  if (!error.isEmpty()) return result;
  QFile replacement(temporary.fileName());
  if (!replacement.open(QIODevice::ReadOnly)) { error = replacement.errorString(); return result; }
  const auto updatedConfig = replacement.readAll();
  QProcess refs; refs.setProcessEnvironment(environment()); refs.setWorkingDirectory(directory);
  refs.start("git", {"update-ref", "--no-deref", "-m", "remove reviewed branch with deleted upstream", "--stdin"});
  if (!refs.waitForStarted(10000)) { error = refs.errorString(); return result; }
  auto stop = qScopeGuard([&] { if (refs.state() != QProcess::NotRunning) { refs.kill(); refs.waitForFinished(); } });
  error = command(refs, "start", "start: ok");
  if (!error.isEmpty()) return result;
  refs.write("delete " + expected.name.toUtf8() + ' ' + expected.oid.toLatin1() + '\n');
  // Delete only the reviewed stale cached upstream, or lock its absence.
  // A concurrent Fetch cannot recreate or move it during local deletion.
  if (expected.upstreamOid.isEmpty())
    refs.write("verify " + expected.upstream.toUtf8() + ' ' + QByteArray(expected.oid.size(), '0') + '\n');
  else
    refs.write("delete " + expected.upstream.toUtf8() + ' ' + expected.upstreamOid.toLatin1() + '\n');
  error = command(refs, "prepare", "prepare: ok");
  if (!error.isEmpty()) return result;
  error = validate();
  if (!error.isEmpty()) return result;
  error = command(refs, "commit", "commit: ok");
  if (!error.isEmpty()) return result;
  result.removed = true;
  AtomicSaveFile save(configPath);
  if (!save.open(QIODevice::WriteOnly) || save.write(updatedConfig) != updatedConfig.size() || !save.commit())
    error = QObject::tr("The branch was deleted, but its configuration could not be cleaned up: %1").arg(save.errorString());
  return result;
}
