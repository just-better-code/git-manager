// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SubtreeWorkflow.h"
#include "git2.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QMap>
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
            QString *transcript = nullptr, bool allowOne = false, int timeout = 120000) {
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
  const auto processId = process.processId();
  if (!process.waitForFinished(timeout)) {
#ifdef Q_OS_UNIX
    ::kill(-pid_t(processId), SIGKILL);
#endif
    process.kill(); process.waitForFinished();
    return QObject::tr("Git subtree timed out. Inspect repository state before retrying; no automatic reset was attempted.");
  }
  out = process.readAllStandardOutput(); const auto stderrText = process.readAllStandardError();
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
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out); if (!error.isEmpty()) return error;
  s.commonDir = QString::fromUtf8(out).trimmed();
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out); if (!error.isEmpty()) return error;
  s.indexPath = QString::fromUtf8(out).trimmed();
  if (QFileInfo(s.indexPath).isSymLink()) return QObject::tr("Subtree operations require a regular Git index.");
  error = read(s.indexPath, s.indexBytes); if (!error.isEmpty()) return error;
  error = run(s.workdir, {"config", "--null", "--list", "--show-origin"}, s.config); if (!error.isEmpty()) return error;
  for (const auto &dir : {s.gitdir, s.commonDir})
    for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer", "BISECT_START", "index.lock", "HEAD.lock", "gitflow/state/merge.json"})
      if (QFileInfo::exists(QDir(dir).filePath(marker))) return QObject::tr("Finish the pending Git operation or wait for its lock before using Subtree.");
  error = run(s.workdir, {"status", "--porcelain=v1", "-z", "--untracked-files=no"}, out); if (!error.isEmpty()) return error;
  if (!out.isEmpty()) return QObject::tr("Commit or stash all staged and working changes before using Subtree. Untracked files outside the subtree are kept.");
  error = run(s.workdir, {"ls-files", "-v", "-z"}, out); if (!error.isEmpty()) return error;
  for (const auto &record : out.split('\0'))
    if (!record.isEmpty() && (record[0] == 'S' || (record[0] >= 'a' && record[0] <= 'z')))
      return QObject::tr("Clear assume-unchanged and skip-worktree flags before using Subtree; hidden working changes cannot be checked safely.");
  return {};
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
  error = checkNativePrefixLookup(s); if (!error.isEmpty()) return result;
  error = run(s.workdir, {"ls-files", "--others", "-z", "--", options.prefix}, out); if (!error.isEmpty()) return result;
  if (!out.isEmpty()) { error = QObject::tr("The subtree folder contains untracked or ignored files. Move them aside before synchronizing."); return result; }
  if (options.action != Add) {
    error = run(s.workdir, {"rev-parse", "--verify", "HEAD:" + options.prefix}, s.prefixTree);
    if (!error.isEmpty()) return result;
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
  if (fresh.headKey != s.headKey || fresh.indexBytes != s.indexBytes || fresh.config != s.config || fresh.prefixTree != s.prefixTree || fresh.localBranchId != s.localBranchId || fresh.remoteUrl != s.remoteUrl) {
    result.error = QObject::tr("Repository, subtree branch or configuration changed after review. Review the operation again; nothing was written."); return result;
  }
  const auto &o = s.options; QByteArray out;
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
