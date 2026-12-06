// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SubtreeWorkflow.h"
#include "ApplicationOperation.h"
#include "SubtreeDiscovery.h"
#include "git2.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include "util/AtomicSaveFile.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QTemporaryDir>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace {
using Workflow = git::SubtreeWorkflow;
QString run(const QString &root, const QStringList &args, QByteArray &out,
            QString *transcript = nullptr, bool allowOne = false, int timeout = 120000,
            const QByteArray &input = {}, int *exitCode = nullptr) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_LITERAL_PATHSPECS", "1"); env.insert("GIT_MERGE_AUTOEDIT", "no");
  process.setProcessEnvironment(env); process.setWorkingDirectory(root);
#ifdef Q_OS_UNIX
  process.setChildProcessModifier([] { if (::setsid() == -1) ::_exit(127); });
#endif
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  const auto processId = process.processId();
  if (!process.waitForFinished(timeout)) {
#ifdef Q_OS_UNIX
    ::kill(-pid_t(processId), SIGKILL);
#endif
    process.kill(); process.waitForFinished();
    return QObject::tr("Git subtree timed out. Inspect repository state before retrying; no automatic reset was attempted.");
  }
  out = process.readAllStandardOutput(); const auto stderrText = process.readAllStandardError();
  if (exitCode) *exitCode = process.exitCode();
  if (transcript) *transcript += QString::fromUtf8(out + stderrText);
  if (process.exitStatus() == QProcess::NormalExit && (process.exitCode() == 0 || (allowOne && process.exitCode() == 1))) return {};
  return QString::fromUtf8(stderrText.isEmpty() ? out : stderrText).trimmed().isEmpty()
      ? QObject::tr("Git subtree failed (exit %1).").arg(process.exitCode()) : QString::fromUtf8(stderrText.isEmpty() ? out : stderrText).trimmed();
}
QString read(const QString &path, QByteArray &bytes) {
  QFile file(path); if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll(); return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString configKey(const QString &prefix) {
  return "gitmanager.subtree-" + QString::fromLatin1(QCryptographicHash::hash(prefix.toUtf8(), QCryptographicHash::Sha256).toHex());
}
QString value(const QString &root, const QString &key) {
  QByteArray bytes; run(root, {"config", "--get", key}, bytes, nullptr, true); return QString::fromUtf8(bytes).trimmed();
}
QString prefixError(const QString &root, const QString &prefix, bool add) {
  if (prefix.isEmpty() || QDir::isAbsolutePath(prefix) || QDir::cleanPath(prefix) != prefix || prefix == "." || prefix == ".." || prefix.startsWith("../") || prefix.startsWith('-') ||
      prefix.contains(QRegularExpression("[\\x00-\\x1f\\x7f]")))
    return QObject::tr("Use a relative subtree folder without '.', '..' or control characters.");
  QString current = root;
  const auto parts = prefix.split('/');
  for (int i = 0; i < parts.size(); ++i) {
    if (parts[i].compare(".git", Qt::CaseInsensitive) == 0) return QObject::tr("A subtree cannot use a .git directory.");
    current = QDir(current).filePath(parts[i]); const QFileInfo info(current);
    if (info.isSymLink() || (info.exists() && !info.isDir())) return QObject::tr("The subtree path contains a symbolic link or a file instead of a directory.");
  }
  if (add ? QFileInfo::exists(current) : !QFileInfo(current).isDir())
    return add ? QObject::tr("The new subtree folder already exists. Nothing was overwritten.") : QObject::tr("The subtree folder no longer exists.");
  return {};
}
QString checkNativePrefixLookup(const Workflow::Snapshot &s) {
  const auto &prefix = s.options.prefix;
  const auto pattern = "^git-subtree-dir: " + prefix + "/*$";
  // The native engine interpolates the directory into a basic regular
  // expression. Check its actual matcher, rather than restricting Git paths.
  QTemporaryDir directory;
  if (!directory.isValid()) return QObject::tr("Could not create a temporary directory for the native subtree matcher check.");
  QTemporaryFile probe(QDir(directory.path()).filePath("subtree-prefix-check-XXXXXX"));
  if (!probe.open()) return probe.errorString();
  const auto line = "git-subtree-dir: " + prefix.toUtf8() + '\n';
  if (probe.write(line) != line.size() || !probe.flush()) return probe.errorString();
  QByteArray out;
  auto error = run(directory.path(), {"-c", "grep.patternType=basic", "grep", "--no-index", "--text", "-e", pattern, "--", QFileInfo(probe.fileName()).fileName()}, out, nullptr, true);
  if (!error.isEmpty() || out.isEmpty())
    return QObject::tr("The installed git subtree command cannot match this folder's literal trailer safely. Choose a different folder name.");
  error = run(s.workdir, {"-c", "grep.patternType=basic", "log", "HEAD", "--no-show-signature", "--grep=" + pattern, "--format=%B%x00"}, out);
  if (!error.isEmpty()) return error;
  for (const auto &body : out.split('\0'))
    for (const auto &trailer : body.split('\n'))
      if (trailer.startsWith("git-subtree-dir: ")) {
        auto found = QString::fromUtf8(trailer.mid(17));
        while (found.endsWith('/')) found.chop(1);
        if (found != prefix)
          return QObject::tr("Native git subtree's lookup for '%1' also matches the existing subtree '%2'. This ambiguous operation was stopped before writing.").arg(prefix, found);
      }
  return {};
}
QString branchError(const QString &root, const QString &branch) {
  if (branch.isEmpty() || branch.startsWith('-') || branch == "HEAD" || branch.contains(QChar::Null)) return QObject::tr("Enter an explicit branch name.");
  QByteArray out;
  return run(root, {"check-ref-format", "refs/heads/" + branch}, out).isEmpty() ? QString() : QObject::tr("The branch name is not valid.");
}
QString state(Workflow::Snapshot &s) {
  QByteArray out;
  auto error = run(s.workdir, {"symbolic-ref", "-q", "HEAD"}, out);
  if (!error.isEmpty()) return QObject::tr("Subtree operations require a checked-out local branch.");
  s.headKey = out.trimmed();
  error = run(s.workdir, {"rev-parse", "--verify", "HEAD"}, out);
  if (!error.isEmpty()) return QObject::tr("Create a commit before adding or synchronizing a subtree.");
  s.headKey += '\0' + out.trimmed();
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-dir"}, out); if (!error.isEmpty()) return error;
  s.gitdir = QString::fromUtf8(out).trimmed();
  if (git::hasPendingApplicationOperation(s.gitdir))
    return QObject::tr("Finish or abort the pending history operation before using Subtree.");
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out); if (!error.isEmpty()) return error;
  s.commonDir = QString::fromUtf8(out).trimmed();
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out); if (!error.isEmpty()) return error;
  s.indexPath = QString::fromUtf8(out).trimmed();
  if (QFileInfo(s.indexPath).isSymLink()) return QObject::tr("Subtree operations require a regular Git index.");
  error = read(s.indexPath, s.indexBytes); if (!error.isEmpty()) return error;
  error = run(s.workdir, {"config", "--null", "--list", "--show-origin"}, s.config); if (!error.isEmpty()) return error;
  for (const auto &dir : {s.gitdir, s.commonDir})
    for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer", "BISECT_START", "index.lock", "HEAD.lock", "git-manager-subtree-pending.json", "gitflow/state/merge.json"})
      if (QFileInfo::exists(QDir(dir).filePath(marker))) return QObject::tr("Finish the pending Git operation or wait for its lock before using Subtree.");
  error = run(s.workdir, {"status", "--porcelain=v1", "-z", "--untracked-files=no"}, out); if (!error.isEmpty()) return error;
  if (!out.isEmpty()) return QObject::tr("Commit or stash all staged and working changes before using Subtree. Untracked files outside the subtree are kept.");
  error = run(s.workdir, {"ls-files", "-v", "-z"}, out); if (!error.isEmpty()) return error;
  for (const auto &record : out.split('\0'))
    if (!record.isEmpty() && (record[0] == 'S' || (record[0] >= 'a' && record[0] <= 'z')))
      return QObject::tr("Clear assume-unchanged and skip-worktree flags before using Subtree; hidden working changes cannot be checked safely.");
  return {};
}
QString writeMarker(const Workflow::Snapshot &s, const QString &kind, const QByteArray &target) {
  AtomicSaveFile file(QDir(s.gitdir).filePath("git-manager-subtree-pending.json")); file.setDirectWriteFallback(false);
  const auto bytes = QJsonDocument(QJsonObject{{"head", QString::fromLatin1(s.headKey.toBase64())},
      {"kind", kind}, {"prefix", s.options.prefix}, {"source", QString::fromLatin1(s.targetId)},
      {"mergeTarget", QString::fromLatin1(target)}}).toJson(QJsonDocument::Compact);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
  return {};
}
QString squashBase(Workflow::Snapshot &s) {
  QByteArray out;
  auto error = run(s.workdir, {"log", "HEAD", "--no-show-signature", "--format=%H%x00%B%x00"}, out); if (!error.isEmpty()) return error;
  const auto parts = out.split('\0');
  for (int i = 0; i + 1 < parts.size(); i += 2) {
    QString prefix; QByteArray split; bool mainline = false;
    for (const auto &line : parts[i + 1].split('\n')) {
      if (line.startsWith("git-subtree-dir: ")) prefix = QString::fromUtf8(line.mid(17));
      if (line.startsWith("git-subtree-split: ")) split = line.mid(19).trimmed();
      if (line.startsWith("git-subtree-mainline: ")) mainline = true;
    }
    while (prefix.endsWith('/')) prefix.chop(1);
    if (prefix != s.options.prefix || split.isEmpty()) continue;
    s.squashBaseId = parts[i].trimmed();
    if (mainline) {
      error = run(s.workdir, {"rev-parse", "--verify", QString::fromLatin1(s.squashBaseId) + "^2"}, out); if (!error.isEmpty()) return error;
      s.squashBaseId = out.trimmed();
    }
    error = run(s.workdir, {"show", "--no-patch", "--format=%B", QString::fromLatin1(s.squashBaseId)}, out); if (!error.isEmpty()) return error;
    QString verifiedPrefix;
    for (const auto &line : out.split('\n')) {
      if (line.startsWith("git-subtree-dir: ")) verifiedPrefix = QString::fromUtf8(line.mid(17));
      if (line.startsWith("git-subtree-split: ")) s.squashBaseSplit = line.mid(19).trimmed();
    }
    while (verifiedPrefix.endsWith('/')) verifiedPrefix.chop(1);
    if (verifiedPrefix != s.options.prefix || s.squashBaseSplit.isEmpty()) break;
    return {};
  }
  return QObject::tr("The native squash-import checkpoint is unavailable. No unrelated-history merge was attempted.");
}
QString persist(const Workflow::Snapshot &s, const QByteArray &split) {
  git_repository *repo = nullptr; git_config *config = nullptr; git_transaction *transaction = nullptr;
  const auto free = qScopeGuard([&] { git_transaction_free(transaction); git_config_free(config); git_repository_free(repo); });
  auto nativeError = [] { const auto e = git_error_last(); return e ? QString::fromUtf8(e->message) : QObject::tr("Could not save subtree configuration."); };
  if (git_repository_open(&repo, s.gitdir.toUtf8()) || git_repository_config(&config, repo) || git_config_lock(&transaction, config)) return nativeError();
  QByteArray current; auto error = run(s.workdir, {"config", "--null", "--list", "--show-origin"}, current);
  if (!error.isEmpty()) return error;
  if (current != s.config) return QObject::tr("Subtree completed, but configuration changed externally. Existing settings were kept; configure the subtree remote/tracking manually.");
  const auto &o = s.options; QList<QPair<QString, QString>> values;
  if (s.createRemote) values << qMakePair("remote." + o.remote + ".url", s.remoteUrl)
                            << qMakePair("remote." + o.remote + ".fetch", "+refs/heads/*:refs/remotes/" + o.remote + "/*");
  const auto key = configKey(o.prefix);
  values << qMakePair(key + ".path", o.prefix) << qMakePair(key + ".remote", o.remote)
         << qMakePair(key + ".branch", o.branch) << qMakePair(key + ".localbranch", o.localBranch)
         << qMakePair(key + ".annotate", o.annotate)
         << qMakePair(key + ".squash", o.squash ? QString("true") : QString("false"));
  if (!split.isEmpty()) values << qMakePair(key + ".split", QString::fromLatin1(split));
  if (!o.localBranch.isEmpty() && !o.remote.isEmpty())
    values << qMakePair("branch." + o.localBranch + ".remote", o.remote)
           << qMakePair("branch." + o.localBranch + ".merge", "refs/heads/" + o.branch);
  for (const auto &v : values)
    if (git_config_set_string(config, v.first.toUtf8(), v.second.toUtf8())) return nativeError();
  return git_transaction_commit(transaction) ? nativeError() : QString();
}
}

QList<git::SubtreeWorkflow::Record> git::SubtreeWorkflow::list(const QString &workdir, QString *error) {
  if (error) error->clear();
  QMap<QString, Record> records; QByteArray out;
  auto failure = run(workdir, {"config", "--get-regexp", "^gitmanager\\.subtree-.*\\.path$"}, out, nullptr, true);
  if (!failure.isEmpty()) { if (error) *error = failure; return {}; }
  for (const auto &line : out.split('\n')) {
    const int space = line.indexOf(' '); if (space < 0) continue;
    const auto prefix = QString::fromUtf8(line.mid(space + 1)); const auto key = configKey(prefix);
    Record r; r.prefix = prefix; r.remote = value(workdir, key + ".remote"); r.branch = value(workdir, key + ".branch");
    r.localBranch = value(workdir, key + ".localbranch"); r.squash = value(workdir, key + ".squash") == "true";
    r.annotate = value(workdir, key + ".annotate");
    r.splitId = value(workdir, key + ".split").toLatin1(); records.insert(prefix, r);
  }
  failure = run(workdir, {"log", "HEAD", "--no-show-signature", "--format=%B%x00"}, out);
  if (!failure.isEmpty()) { if (error) *error = failure; return records.values(); }
  for (const auto &body : out.split('\0')) {
    QString prefix; QByteArray split; bool mainline = false;
    for (const auto &line : body.split('\n')) {
      if (line.startsWith("git-subtree-dir: ")) prefix = QString::fromUtf8(line.mid(17));
      if (line.startsWith("git-subtree-split: ")) split = line.mid(19).trimmed();
      if (line.startsWith("git-subtree-mainline: ")) mainline = true;
    }
    if (prefix.isEmpty() || records.contains(prefix) || !prefixError(workdir, prefix, false).isEmpty()) continue;
    Record r; r.prefix = prefix; r.splitId = split; r.squash = !mainline; records.insert(prefix, r);
  }
  return records.values();
}

git::SubtreeWorkflow::Result git::SubtreeWorkflow::inspect(const QString &workdir, const Options &options) {
  Result result; auto &s = result.snapshot; s.options = options;
  s.workdir = QFileInfo(workdir).canonicalFilePath();
  QByteArray out;
  auto &error = result.error;
  error = run(s.workdir, {"rev-parse", "--show-toplevel"}, out); if (!error.isEmpty()) return result;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) { error = QObject::tr("Select the repository working-tree root."); return result; }
  error = state(s); if (!error.isEmpty()) return result;
  error = prefixError(s.workdir, options.prefix, options.action == Add); if (!error.isEmpty()) return result;
  const bool integration = options.action == Merge || options.action == CherryPick;
  if (!integration) { error = checkNativePrefixLookup(s); if (!error.isEmpty()) return result; }
  error = run(s.workdir, {"ls-files", "--others", "-z", "--", options.prefix}, out); if (!error.isEmpty()) return result;
  if (!out.isEmpty()) { error = QObject::tr("The subtree folder contains untracked or ignored files. Move them aside before synchronizing."); return result; }
  if (options.action != Add) {
    error = run(s.workdir, {"rev-parse", "--verify", "HEAD:" + options.prefix}, s.prefixTree);
    if (!error.isEmpty()) return result;
  }
  if (integration) {
    if (options.target.isEmpty() || options.target.contains(QChar::Null)) { error = QObject::tr("Choose an explicit subtree source commit."); return result; }
    error = run(s.workdir, {"rev-parse", "--verify", "--end-of-options", options.target + "^{commit}"}, out); if (!error.isEmpty()) return result;
    s.targetId = out.trimmed();
    const auto source = SubtreeDiscovery::source(s.workdir, QString::fromLatin1(s.targetId));
    if (!source.error.isEmpty()) { error = source.error; return result; }
    bool recognized = false;
    for (const auto &record : source.records) if (record.prefix == options.prefix) { s.options.squash = record.squash; recognized = true; break; }
    if (!recognized) { error = QObject::tr("This commit does not have a proven relationship to the selected subtree. No root-level integration was attempted."); return result; }
    error = run(s.workdir, {"rev-parse", QString::fromLatin1(s.targetId) + "^{tree}"}, out); if (!error.isEmpty()) return result; s.targetTree = out.trimmed();
    if (options.action == CherryPick) {
      error = run(s.workdir, {"cat-file", "commit", QString::fromLatin1(s.targetId)}, out); if (!error.isEmpty()) return result;
      int parents = 0; for (const auto &line : out.left(out.indexOf("\n\n")).split('\n')) if (line.startsWith("parent ")) ++parents;
      if (parents > 1) error = QObject::tr("Cherry-picking a merge commit requires an explicit mainline choice. Select a single-parent subtree commit.");
    } else if (s.options.squash) error = squashBase(s);
    return result;
  }
  if (options.annotate.contains(QChar::Null)) { error = QObject::tr("The annotation contains an invalid character."); return result; }
  if (options.action != Split) {
    error = branchError(s.workdir, options.branch); if (!error.isEmpty()) return result;
    const auto existing = value(s.workdir, "remote." + options.remote + ".url");
    if (!options.remote.isEmpty() && !existing.isEmpty()) {
      error = run(s.workdir, {"remote", "get-url", options.remote}, out); if (!error.isEmpty()) return result;
      const auto fetchUrl = QString::fromUtf8(out).trimmed(); s.remoteUrl = fetchUrl;
      if (options.action == Push) {
        error = run(s.workdir, {"remote", "get-url", "--push", options.remote}, out); if (!error.isEmpty()) return result;
        s.remoteUrl = QString::fromUtf8(out).trimmed();
      }
      if (!options.repository.isEmpty() && options.repository != existing && options.repository != fetchUrl && options.repository != s.remoteUrl) { error = QObject::tr("The configured remote URL differs. Select it again before continuing."); return result; }
    } else {
      s.remoteUrl = options.repository;
      s.createRemote = options.action == Add && !options.remote.isEmpty();
      if (s.createRemote) {
        error = run(s.workdir, {"check-ref-format", "refs/remotes/" + options.remote + "/main"}, out);
        if (!error.isEmpty() || options.remote.startsWith('-')) { error = QObject::tr("Choose a valid new remote name."); return result; }
      } else if (!options.remote.isEmpty()) { error = QObject::tr("The selected remote no longer exists."); return result; }
    }
    if (s.remoteUrl.isEmpty() || s.remoteUrl.startsWith('-') || s.remoteUrl.contains(QChar::Null)) { error = QObject::tr("Choose a configured remote or enter its repository URL/path."); return result; }
    if (QFileInfo(s.remoteUrl).isDir()) s.remoteUrl = QFileInfo(s.remoteUrl).canonicalFilePath();
  }
  if (!options.localBranch.isEmpty()) {
    error = branchError(s.workdir, options.localBranch); if (!error.isEmpty()) return result;
    error = run(s.workdir, {"symbolic-ref", "-q", "refs/heads/" + options.localBranch}, out, nullptr, true);
    if (!error.isEmpty()) return result;
    if (!out.isEmpty()) { error = QObject::tr("Select a direct local branch, not a symbolic branch alias."); return result; }
    error = run(s.workdir, {"rev-parse", "--verify", "--quiet", "refs/heads/" + options.localBranch}, s.localBranchId, nullptr, true);
    if (!error.isEmpty()) return result;
    s.localBranchId = s.localBranchId.trimmed();
    if (options.action == Add && !s.localBranchId.isEmpty()) { error = QObject::tr("The optional new subtree branch already exists."); return result; }
    error = run(s.workdir, {"worktree", "list", "--porcelain", "-z"}, out); if (!error.isEmpty()) return result;
    if (out.split('\0').contains(("branch refs/heads/" + options.localBranch).toUtf8())) { error = QObject::tr("The subtree branch is checked out in a worktree. Choose another branch."); return result; }
  } else if (options.action == Split) { error = QObject::tr("Choose the local branch to create or update with the split history."); return result; }
  error = run(s.workdir, {"--exec-path"}, out); if (!error.isEmpty()) return result;
  if (!QFileInfo(QDir(QString::fromUtf8(out).trimmed()).filePath("git-subtree")).isExecutable())
    error = QObject::tr("git subtree is not installed. Install Git's subtree command before continuing.");
  return result;
}

git::SubtreeWorkflow::Result git::SubtreeWorkflow::execute(const Snapshot &s) {
  Result result; result.snapshot = s;
  QLockFile operation(QDir(s.commonDir).filePath("git-manager-subtree.lock"));
  if (!operation.tryLock(0)) { result.error = QObject::tr("Another subtree operation is running."); return result; }
  auto current = inspect(s.workdir, s.options);
  if (!current.ok()) { result.error = current.error; return result; }
  const auto &fresh = current.snapshot;
  if (fresh.headKey != s.headKey || fresh.indexBytes != s.indexBytes || fresh.config != s.config || fresh.prefixTree != s.prefixTree || fresh.localBranchId != s.localBranchId || fresh.remoteUrl != s.remoteUrl || fresh.targetId != s.targetId || fresh.squashBaseId != s.squashBaseId) {
    result.error = QObject::tr("Repository, subtree branch or configuration changed after review. Review the operation again; nothing was written."); return result;
  }
  const auto &o = s.options; QByteArray out;
  if (o.action == Merge || o.action == CherryPick) {
    QByteArray target = s.targetId;
    if (o.action == Merge && o.squash) {
      if (s.targetId == s.squashBaseSplit) target = s.squashBaseId;
      else {
        const auto message = "Squashed '" + o.prefix.toUtf8() + "/' changes\n\ngit-subtree-dir: " + o.prefix.toUtf8() + "\ngit-subtree-split: " + s.targetId + '\n';
        result.error = run(s.workdir, {"-c", "commit.gpgsign=false", "commit-tree", QString::fromLatin1(s.targetTree), "-p", QString::fromLatin1(s.squashBaseId)}, out, &result.output, false, 120000, message);
        if (!result.ok()) return result;
        target = out.trimmed();
      }
    }
    const auto kind = o.action == CherryPick ? QString("cherry-pick") : o.squashMerge ? QString("squash") : QString("merge");
    result.error = writeMarker(s, kind, target); if (!result.ok()) return result;
    QStringList args{"-c", "commit.gpgsign=false", "-c", "merge.autoStash=false", "-c", "rerere.autoupdate=false"};
    if (o.action == CherryPick) args << "cherry-pick" << "--strategy=ort" << "-Xsubtree=" + o.prefix << QString::fromLatin1(target);
    else {
      args << "merge" << "--strategy=ort" << "-Xsubtree=" + o.prefix;
      if (o.squashMerge) args << "--squash"; else args << "--no-ff";
      if (o.noCommit || o.squashMerge) args << "--no-commit";
      args << "--no-edit" << QString::fromLatin1(target);
    }
    result.error = run(s.workdir, args, out, &result.output);
    QByteArray conflicts; run(s.workdir, {"ls-files", "--unmerged", "-z"}, conflicts); result.conflicts = !conflicts.isEmpty();
    int staged = 0; const auto statusError = run(s.workdir, {"diff", "--cached", "--quiet", "HEAD", "--"}, out, nullptr, true, 120000, {}, &staged);
    result.pending = QFileInfo::exists(QDir(s.gitdir).filePath(o.action == CherryPick ? "CHERRY_PICK_HEAD" : "MERGE_HEAD")) || (o.squashMerge && (staged == 1 || result.conflicts));
    QByteArray head; run(s.workdir, {"rev-parse", "HEAD"}, head);
    result.changed = head.trimmed() != s.headKey.mid(s.headKey.indexOf('\0') + 1) || staged == 1 || result.conflicts;
    if (result.error.isEmpty() && !statusError.isEmpty()) result.error = statusError;
    if (!result.pending) {
      const auto cleanup = clearPending(s.workdir); if (result.error.isEmpty()) result.error = cleanup;
    }
    if (!result.ok() && result.changed) result.error += QObject::tr("\nNative subtree integration state was retained. Resolve/stage and Commit, or use Abort; no automatic reset or push was performed.");
    return result;
  }
  auto command = [&](const QStringList &args) { return run(s.workdir, QStringList{"-c", "commit.gpgsign=false", "-c", "merge.autoStash=false", "-c", "grep.patternType=basic", "subtree"} + args, out, &result.output); };
  if (o.action == Add || o.action == Pull) {
    QStringList args{o.action == Add ? "add" : "pull", "--prefix=" + o.prefix};
    if (o.squash) args << "--squash";
    args << s.remoteUrl << "refs/heads/" + o.branch;
    result.error = command(args);
  }
  if (result.error.isEmpty() && (o.action == Split || o.action == Push || (o.action == Add && !o.localBranch.isEmpty()))) {
    QStringList args{"split", "--prefix=" + o.prefix}; if (!o.annotate.isEmpty()) args << "--annotate=" + o.annotate;
    result.error = command(args);
    if (result.error.isEmpty()) {
      const auto lines = out.trimmed().split('\n'); result.splitId = lines.last().trimmed();
      if (!QRegularExpression("^[0-9a-f]{40}([0-9a-f]{24})?$").match(QString::fromLatin1(result.splitId)).hasMatch())
        result.error = QObject::tr("git subtree did not return a valid split commit. Inspect the command output before retrying.");
    }
    if (result.error.isEmpty() && o.action != Push && !o.localBranch.isEmpty()) {
      if (!s.localBranchId.isEmpty()) {
        result.error = run(s.workdir, {"merge-base", "--is-ancestor", QString::fromLatin1(s.localBranchId), QString::fromLatin1(result.splitId)}, out);
        if (!result.error.isEmpty()) result.error = QObject::tr("The split would replace unrelated local branch history. The branch was kept unchanged.");
      }
      if (result.error.isEmpty() && o.action == Split && o.rejoin) {
        args << "--rejoin"; if (o.squash) args << "--squash";
        result.error = command(args);
      }
      if (result.error.isEmpty())
        result.error = run(s.workdir, {"update-ref", "-m", "subtree split", "refs/heads/" + o.localBranch, QString::fromLatin1(result.splitId),
            QString::fromLatin1(s.localBranchId.isEmpty() ? QByteArray(result.splitId.size(), '0') : s.localBranchId)}, out, &result.output);
    }
    if (result.error.isEmpty() && o.action == Push)
      result.error = run(s.workdir, {"push", "--porcelain", "--no-follow-tags", s.remoteUrl, QString::fromLatin1(result.splitId) + ":refs/heads/" + o.branch}, out, &result.output);
  }
  Snapshot after; after.workdir = s.workdir; state(after);
  result.changed = after.headKey != s.headKey || after.indexBytes != s.indexBytes || o.action == Push || (!result.splitId.isEmpty() && o.action != Push);
  QByteArray conflicts; run(s.workdir, {"ls-files", "--unmerged", "-z"}, conflicts);
  result.conflicts = !conflicts.isEmpty();
  if (result.error.isEmpty()) result.error = persist(s, result.splitId);
  if (!result.error.isEmpty() && result.changed)
    result.error += QObject::tr("\nThe operation may have changed repository state. Review Output and resolve/abort any native Git merge; no automatic reset was performed.");
  return result;
}

git::SubtreeWorkflow::Pending git::SubtreeWorkflow::pending(const QString &workdir) {
  Pending result; result.workdir = QFileInfo(workdir).canonicalFilePath();
  git_repository *repo = nullptr; git_reference *head = nullptr;
  const auto release = qScopeGuard([&] { git_reference_free(head); git_repository_free(repo); });
  if (git_repository_open_ext(&repo, result.workdir.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr)) {
    result.error = QObject::tr("The subtree repository is unavailable."); return result;
  }
  result.gitdir = QDir(QString::fromUtf8(git_repository_path(repo))).absolutePath();
  result.commonDir = QDir(QString::fromUtf8(git_repository_commondir(repo))).absolutePath();
  const auto path = QDir(result.gitdir).filePath("git-manager-subtree-pending.json");
  if (!QFileInfo::exists(path)) return result;
  if (QFileInfo(path).isSymLink()) { result.error = QObject::tr("The subtree recovery marker must be a regular file."); return result; }
  result.error = read(path, result.marker); if (!result.error.isEmpty()) return result;
  QJsonParseError parse;
  const auto document = QJsonDocument::fromJson(result.marker, &parse);
  const auto object = document.object();
  result.kind = object.value("kind").toString(); result.prefix = object.value("prefix").toString();
  result.source = object.value("source").toString(); result.mergeTarget = object.value("mergeTarget").toString();
  result.headKey = QByteArray::fromBase64(object.value("head").toString().toLatin1());
  const QRegularExpression id("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z");
  if (parse.error != QJsonParseError::NoError || !QStringList{"merge", "squash", "cherry-pick"}.contains(result.kind) ||
      !id.match(result.source).hasMatch() || !id.match(result.mergeTarget).hasMatch() ||
      !result.headKey.startsWith("refs/heads/") || result.headKey.count('\0') != 1 ||
      !id.match(QString::fromLatin1(result.headKey.mid(result.headKey.indexOf('\0') + 1))).hasMatch()) {
    result.error = QObject::tr("The subtree recovery marker is invalid. Inspect native Git state before continuing."); return result;
  }
  if (git_repository_head(&head, repo) || !git_reference_target(head)) { result.error = QObject::tr("The pending subtree HEAD could not be read."); return result; }
  char text[GIT_OID_MAX_HEXSIZE + 1]; git_oid_tostr(text, sizeof(text), git_reference_target(head));
  const auto headKey = QByteArray(git_reference_name(head)) + '\0' + QByteArray(text);
  const int nativeState = git_repository_state(repo);
  if (headKey != result.headKey) {
    if (nativeState == GIT_REPOSITORY_STATE_NONE) { result.finished = true; return result; }
    result.error = QObject::tr("HEAD changed while a native subtree operation is pending. Inspect it in Git; no reset was attempted."); return result;
  }
  if (result.kind != "squash") {
    const auto marker = QDir(result.gitdir).filePath(result.kind == "merge" ? "MERGE_HEAD" : "CHERRY_PICK_HEAD");
    if (!QFileInfo::exists(marker)) {
      if (nativeState == GIT_REPOSITORY_STATE_NONE) result.finished = true;
      else result.error = QObject::tr("The native operation no longer matches the saved subtree operation.");
      return result;
    }
    QByteArray target; result.error = read(marker, target); if (!result.error.isEmpty()) return result;
    if (target.trimmed() != result.mergeTarget.toLatin1()) { result.error = QObject::tr("The native subtree source changed. Reload and inspect Git state."); return result; }
  } else if (nativeState != GIT_REPOSITORY_STATE_NONE) {
    result.error = QObject::tr("Another native Git operation replaced the saved subtree squash."); return result;
  }
  result.active = true; return result;
}

QString git::SubtreeWorkflow::clearPending(const QString &workdir) {
  const auto current = pending(workdir);
  if (current.gitdir.isEmpty()) return current.error;
  const auto path = QDir(current.gitdir).filePath("git-manager-subtree-pending.json");
  if (QFileInfo(path).isSymLink()) return QObject::tr("The subtree marker must not be a symbolic link.");
  return !QFileInfo::exists(path) || QFile::remove(path) ? QString() : QObject::tr("Could not remove completed subtree recovery metadata.");
}

git::SubtreeWorkflow::Result git::SubtreeWorkflow::abort(const Pending &snapshot) {
  Result result; result.snapshot.workdir = snapshot.workdir;
  QLockFile lock(QDir(snapshot.commonDir).filePath("git-manager-subtree.lock"));
  if (!lock.tryLock(0)) { result.error = QObject::tr("Another subtree operation is running."); return result; }
  const auto current = pending(snapshot.workdir);
  if (!current.error.isEmpty()) { result.error = current.error; return result; }
  if (current.marker != snapshot.marker || current.headKey != snapshot.headKey) { result.error = QObject::tr("The subtree recovery state changed. Reload before aborting."); return result; }
  if (current.finished) { result.error = clearPending(snapshot.workdir); return result; }
  if (!current.active) { result.error = QObject::tr("No subtree integration is pending."); return result; }
  QByteArray out;
  result.error = run(snapshot.workdir, {"diff", "--cached", "--no-renames", "--name-only", "-z", QString::fromLatin1(current.headKey.mid(current.headKey.indexOf('\0') + 1)), "--"}, out);
  if (!result.ok()) return result;
  const auto prefix = current.prefix.toUtf8();
  for (const auto &path : out.split('\0'))
    if (!path.isEmpty() && path != prefix && !path.startsWith(prefix + '/')) {
      result.error = QObject::tr("New staging outside the subtree would be discarded by native Abort. Commit or unstage it explicitly before aborting; no staging or working bytes were discarded."); return result;
    }
  result.error = run(snapshot.workdir, {"ls-files", "-v", "-z"}, out); if (!result.ok()) return result;
  for (const auto &entry : out.split('\0'))
    if (!entry.isEmpty() && (entry[0] == 'S' || (entry[0] >= 'a' && entry[0] <= 'z'))) {
      result.error = QObject::tr("Clear Assume Unchanged and Skip Worktree flags before aborting the subtree operation; hidden working changes were kept."); return result;
    }
  QStringList args = current.kind == "merge" ? QStringList{"merge", "--abort"} : current.kind == "cherry-pick" ? QStringList{"cherry-pick", "--abort"}
      : QStringList{"reset", "--merge", QString::fromLatin1(current.headKey.mid(current.headKey.indexOf('\0') + 1))};
  result.error = run(snapshot.workdir, args, out, &result.output); result.changed = true;
  if (result.ok()) result.error = clearPending(snapshot.workdir);
  result.pending = !result.ok(); return result;
}
