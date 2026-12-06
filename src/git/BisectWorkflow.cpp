// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "BisectWorkflow.h"
#include "ApplicationOperation.h"
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include "util/AtomicSaveFile.h"
#include <QSet>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
struct Command {
  QByteArray out, err;
  QString error;
  int code = -1;
};
Command testCommand(const QString &workdir, const QString &program, const QStringList &arguments,
                    const std::shared_ptr<std::atomic_bool> &stop, bool &stopped) {
  Command result; QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0");
  process.setProcessEnvironment(env); process.setWorkingDirectory(workdir);
#ifdef Q_OS_UNIX
  process.setChildProcessModifier([] { if (::setsid() == -1) ::_exit(127); });
#endif
  if (stop && stop->load()) { stopped = true; return result; }
  process.start(program, arguments); process.closeWriteChannel();
  if (!process.waitForStarted(10000)) { result.error = QObject::tr("The test command could not start: %1").arg(process.errorString()); return result; }
  const auto id = process.processId();
  const auto descendants = qScopeGuard([id] {
#ifdef Q_OS_UNIX
    ::kill(-pid_t(id), SIGKILL);
#endif
  });
  while (process.state() != QProcess::NotRunning) {
    process.waitForFinished(100);
    result.out += process.readAllStandardOutput(); result.err += process.readAllStandardError();
    stopped = stop && stop->load();
    if (stopped || result.out.size() + result.err.size() > 16 * 1024 * 1024) {
#ifdef Q_OS_UNIX
      ::kill(-pid_t(id), SIGKILL);
#endif
      process.kill(); process.waitForFinished();
      if (!stopped) result.error = QObject::tr("The test command exceeded its output limit. Bisect was stopped without classifying this commit.");
      return result;
    }
  }
  result.out += process.readAllStandardOutput(); result.err += process.readAllStandardError();
  if (process.exitStatus() != QProcess::NormalExit) result.error = QObject::tr("The test command crashed. This commit was not classified.");
  else result.code = process.exitCode();
  return result;
}
Command gitCommand(const QString &workdir, const QStringList &arguments) {
  Command result;
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0");
  env.insert("LC_ALL", "C"); env.insert("GIT_PAGER", "cat");
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(workdir);
#ifdef Q_OS_UNIX
  process.setChildProcessModifier([] { if (::setsid() == -1) ::_exit(127); });
#endif
  process.start("git", arguments);
  process.closeWriteChannel();
  if (!process.waitForStarted(10000)) { result.error = process.errorString(); return result; }
  const auto processId = process.processId();
  QElapsedTimer timer; timer.start();
  while (process.state() != QProcess::NotRunning) {
    process.waitForFinished(100);
    result.out += process.readAllStandardOutput(); result.err += process.readAllStandardError();
    if (timer.elapsed() > 30000 || result.out.size() + result.err.size() > 16 * 1024 * 1024) {
#ifdef Q_OS_UNIX
      ::kill(-pid_t(processId), SIGKILL);
#endif
      process.kill(); process.waitForFinished();
      result.error = QObject::tr("Git bisect timed out or exceeded its output limit. Reload the actual session state.");
      return result;
    }
  }
  result.out += process.readAllStandardOutput(); result.err += process.readAllStandardError();
  result.code = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
  if (result.code) {
    result.error = QString::fromUtf8(result.err).trimmed();
    if (result.error.isEmpty()) result.error = QString::fromUtf8(result.out).trimmed();
    if (result.error.isEmpty()) result.error = QObject::tr("Git bisect failed (exit %1).").arg(result.code);
  }
  return result;
}
QString read(const QString &path, QByteArray &bytes) {
  bytes.clear();
  if (!QFileInfo::exists(path)) return {};
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString resolve(const QString &workdir, const QString &revision, QString &oid) {
  const auto result = gitCommand(workdir, {"rev-parse", "--verify", "--end-of-options", revision + "^{commit}"});
  oid = QString::fromLatin1(result.out).trimmed();
  return result.error;
}
bool validTerm(const QString &term) {
  static const QRegularExpression syntax("^[A-Za-z][A-Za-z0-9_-]*$");
  return syntax.match(term).hasMatch() && !QStringList{"start", "reset", "skip", "run", "replay", "log", "terms", "next", "visualize", "view", "help"}.contains(term);
}
QString originalAvailable(const git::BisectSnapshot &s) {
  if (s.original.startsWith('-')) return QObject::tr("The native session has an invalid original checkout target. Inspect BISECT_START in Git.");
  if (s.originalId.isEmpty()) return QObject::tr("The original branch or commit no longer exists. Restore it before leaving bisect.");
  const auto list = gitCommand(s.workdir, {"worktree", "list", "--porcelain", "-z"});
  if (!list.error.isEmpty()) return list.error;
  const auto ref = "refs/heads/" + s.original.toUtf8();
  if (gitCommand(s.workdir, {"show-ref", "--verify", "--quiet", QString::fromUtf8(ref)}).code != 0) return {};
  QString path;
  for (const auto &field : list.out.split('\0')) {
    if (field.startsWith("worktree ")) path = QString::fromUtf8(field.mid(9));
    if (field == "branch " + ref && QFileInfo(path).canonicalFilePath() != s.workdir)
      return QObject::tr("The original branch is checked out in another worktree. Check out a different branch there before returning.");
  }
  return {};
}
QString availability(const git::BisectSnapshot &s) {
  if (git::hasPendingApplicationOperation(s.gitdir))
    return QObject::tr("Finish or abort the pending history operation before bisecting.");
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer", "gitflow/state/merge.json"})
    if (QFileInfo::exists(QDir(s.gitdir).filePath(marker)))
      return QObject::tr("Finish or abort the other pending Git operation before bisecting.");
  if (QFileInfo::exists(s.indexPath + ".lock") || QFileInfo::exists(QDir(s.gitdir).filePath("HEAD.lock")))
    return QObject::tr("HEAD or the index is locked by another Git operation.");
  const auto dirty = gitCommand(s.workdir, {"status", "--porcelain=v1", "-z", "--untracked-files=no", "--ignore-submodules=none"});
  if (!dirty.error.isEmpty()) return dirty.error;
  if (!dirty.out.isEmpty()) return QObject::tr("Tracked files or staging have changes. Commit, stash or discard them explicitly before continuing bisect. Nothing was discarded.");
  const auto flags = gitCommand(s.workdir, {"ls-files", "-v", "-z"});
  if (!flags.error.isEmpty()) return flags.error;
  for (const auto &record : flags.out.split('\0')) {
    if (!record.isEmpty() && (record[0] == 'S' || (record[0] >= 'a' && record[0] <= 'z')))
      return QObject::tr("Bisect checkout is unavailable while assume-unchanged or skip-worktree entries may hide working changes. Clear those flags first.");
  }
  return {};
}
QString checkout(const git::BisectSnapshot &s, const QString &target) {
  return gitCommand(s.workdir, {"checkout", "--no-overwrite-ignore", target, "--"}).error;
}
QString tryPath(const QString &gitdir) { return QDir(gitdir).filePath("git-manager-bisect-try"); }
QByteArray sessionId(const git::BisectSnapshot &s) {
  QByteArray instance;
#ifdef Q_OS_UNIX
  struct stat identity;
  if (::lstat(QFile::encodeName(QDir(s.gitdir).filePath("BISECT_START")).constData(), &identity) || !S_ISREG(identity.st_mode)) return {};
#ifdef Q_OS_MACOS
  const auto changed = identity.st_ctimespec;
#else
  const auto changed = identity.st_ctim;
#endif
  instance = QByteArray::number(qulonglong(identity.st_dev)) + ':' + QByteArray::number(qulonglong(identity.st_ino))
      + ':' + QByteArray::number(qlonglong(changed.tv_sec)) + ':' + QByteArray::number(qlonglong(changed.tv_nsec));
#else
  return {};
#endif
  return QCryptographicHash::hash(instance + '\n' + (s.original + '\n' + s.candidate + '\n' + s.bad + '\n' + s.good.join('\n') + '\n'
      + s.skipped.join('\n') + '\n' + s.log + (s.noCheckout ? "no-checkout" : "checkout")).toUtf8(), QCryptographicHash::Sha256).toHex();
}
QString saveTry(const git::BisectSnapshot &s, const QString &target) {
  AtomicSaveFile file(tryPath(s.gitdir)); file.setDirectWriteFallback(false);
  const auto bytes = QJsonDocument(QJsonObject{{"session", QString::fromLatin1(s.sessionIdentity)}, {"commit", target}}).toJson(QJsonDocument::Compact);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
  return {};
}
QString externalIgnoredGuard(const git::BisectSnapshot &s) {
  if (s.noCheckout) return {};
  const auto ignored = gitCommand(s.workdir, {"ls-files", "--others", "--ignored", "--exclude-standard", "-z"});
  if (!ignored.error.isEmpty()) return ignored.error;
  if (ignored.out.isEmpty()) return {};
  if (s.tryingCommit) return QObject::tr("This external checkout-mode session is testing a different commit. Move ignored files before marking it, or return to the native candidate.");
  if (s.bad.isEmpty() || s.good.isEmpty())
    return QObject::tr("This external session lacks complete bounds. With ignored files present, use safe Reset or complete its bounds in Git before continuing.");
  for (const auto &good : s.good) {
    const auto ancestor = gitCommand(s.workdir, {"merge-base", "--is-ancestor", good, s.bad});
    if (ancestor.code != 0)
      return QObject::tr("This external checkout-mode session has non-ancestor bounds and ignored files. Use safe Reset and restart here for protected checkouts.");
  }
  auto args = QStringList{"log", "--format=", "--raw", "-z", "--no-renames", s.bad, "--not"} + s.good;
  const auto changes = gitCommand(s.workdir, args);
  if (!changes.error.isEmpty()) return changes.error;
  const auto tree = gitCommand(s.workdir, {"ls-tree", "-r", "--name-only", "-z", s.bad});
  if (!tree.error.isEmpty()) return tree.error;
  QSet<QByteArray> possible;
  for (const auto &path : tree.out.split('\0')) if (!path.isEmpty()) possible.insert(path);
  const auto fields = changes.out.split('\0');
  for (int i = 0; i + 1 < fields.size(); ++i)
    if (fields[i].trimmed().startsWith(':')) possible.insert(fields[++i]);
  for (auto path : ignored.out.split('\0')) {
    if (path.isEmpty()) continue;
    if (path.endsWith('/')) path.chop(1);
    for (const auto &target : possible) {
      if (path == target || path.startsWith(target + '/') || target.startsWith(path + '/'))
        return QObject::tr("Ignored path '%1' could be overwritten by the external session's native checkout. Move it before continuing, or use safe Reset.").arg(QString::fromUtf8(path));
    }
  }
  return {};
}
git::BisectResult execute(const git::BisectSnapshot &snapshot, const QStringList &arguments,
                          bool materialize, bool reset = false, bool locked = false) {
  auto result = git::BisectWorkflow::inspect(snapshot.workdir);
  if (!result.ok()) return result;
  if (result.snapshot.fingerprint != snapshot.fingerprint) {
    result.error = QObject::tr("HEAD, index or bisect session changed. Reload before continuing."); return result;
  }
  if (!result.snapshot.blockReason.isEmpty()) { result.error = result.snapshot.blockReason; return result; }
  QLockFile lock(QDir(snapshot.gitdir).filePath("git-manager-bisect-operation.lock"));
  lock.setStaleLockTime(0);
  if (!locked && !lock.tryLock()) { result.error = QObject::tr("Another Git Manager bisect operation is running."); return result; }
  if (reset && !result.snapshot.resetReason.isEmpty()) { result.error = result.snapshot.resetReason; return result; }
  if (!snapshot.noCheckout && !reset && snapshot.active && arguments.value(0) == "bisect") {
    result.error = externalIgnoredGuard(snapshot);
    if (!result.ok()) return result;
  }
  const auto checked = git::BisectWorkflow::inspect(snapshot.workdir);
  if (!checked.ok() || checked.snapshot.fingerprint != snapshot.fingerprint || !checked.snapshot.blockReason.isEmpty()) {
    result.error = checked.ok() ? QObject::tr("Repository state changed before bisect could run. Reload and retry.") : checked.error;
    return result;
  }
  result.attempted = true;
  if (reset) {
    result.error = checkout(snapshot, snapshot.original);
    if (!result.ok()) {
      const auto current = git::BisectWorkflow::inspect(snapshot.workdir);
      result.snapshot = current.snapshot;
      return result;
    }
  }
  const auto command = gitCommand(snapshot.workdir, arguments);
  result.output = QString::fromUtf8(command.out + command.err);
  if (!command.code || command.code == 2) QFile::remove(tryPath(snapshot.gitdir));
  auto current = git::BisectWorkflow::inspect(snapshot.workdir);
  result.snapshot = current.snapshot;
  result.error = command.error;
  if (!current.ok()) {
    if (!result.error.isEmpty()) result.error += '\n';
    result.error += current.error;
    return result;
  }
  if (current.snapshot.ambiguous && command.code == 2) result.error.clear();
  if (result.ok() && materialize && current.snapshot.active && current.snapshot.checkoutNeeded) {
    result.error = checkout(current.snapshot, current.snapshot.candidate);
    current = git::BisectWorkflow::inspect(snapshot.workdir);
    result.snapshot = current.snapshot;
    if (!current.ok()) result.error += '\n' + current.error;
    if (!result.error.isEmpty())
      result.error += '\n' + (current.snapshot.checkoutNeeded
          ? QObject::tr("The native bisect session is retained. Move conflicting untracked/ignored paths or resolve the checkout error, then Retry Checkout.")
          : QObject::tr("Git reported a checkout error after changing HEAD. The actual session is displayed; verify the Working Tree before marking the candidate."));
  }
  return result;
}
}

git::BisectResult git::BisectWorkflow::inspect(const QString &workdir) {
  BisectResult result;
  auto &s = result.snapshot;
  s.workdir = QFileInfo(workdir).canonicalFilePath();
  if (s.workdir.isEmpty()) { result.error = QObject::tr("Select an existing repository working tree."); return result; }
  const auto root = gitCommand(s.workdir, {"rev-parse", "--show-toplevel"});
  if (!root.error.isEmpty() || QFileInfo(QString::fromUtf8(root.out).trimmed()).canonicalFilePath() != s.workdir) {
    result.error = QObject::tr("Bisect requires a repository working-tree root."); return result;
  }
  auto gitdir = gitCommand(s.workdir, {"rev-parse", "--absolute-git-dir"});
  if (!gitdir.error.isEmpty()) { result.error = gitdir.error; return result; }
  s.gitdir = QString::fromUtf8(gitdir.out).trimmed();
  auto index = gitCommand(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"});
  if (!index.error.isEmpty()) { result.error = index.error; return result; }
  s.indexPath = QString::fromUtf8(index.out).trimmed();
  result.error = resolve(s.workdir, "HEAD", s.head);
  if (!result.ok()) return result;
  const auto branch = gitCommand(s.workdir, {"symbolic-ref", "-q", "HEAD"});
  if (branch.code != 0 && branch.code != 1) { result.error = branch.error; return result; }
  s.branch = QString::fromUtf8(branch.out).trimmed();
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const auto &path : QStringList{QDir(s.gitdir).filePath("HEAD"), s.indexPath}) {
    QByteArray bytes; result.error = read(path, bytes);
    if (!result.ok()) return result;
    hash.addData(QByteArray::number(QFileInfo::exists(path))); hash.addData(bytes);
  }
  hash.addData(s.head.toLatin1());
  QByteArray log, start, terms;
  for (const auto marker : {"BISECT_START", "BISECT_LOG", "BISECT_TERMS", "BISECT_NAMES", "BISECT_FIRST_PARENT", "BISECT_HEAD", "BISECT_EXPECTED_REV"}) {
    QByteArray bytes;
    result.error = read(QDir(s.gitdir).filePath(marker), bytes);
    if (!result.ok()) return result;
    hash.addData(marker); hash.addData(QByteArray::number(QFileInfo::exists(QDir(s.gitdir).filePath(marker)))); hash.addData(bytes);
    if (QByteArray(marker) == "BISECT_LOG") log = bytes;
    if (QByteArray(marker) == "BISECT_START") start = bytes;
    if (QByteArray(marker) == "BISECT_TERMS") terms = bytes;
  }
  s.active = !start.trimmed().isEmpty();
  s.log = QString::fromUtf8(log);
  s.noCheckout = QFileInfo::exists(QDir(s.gitdir).filePath("BISECT_HEAD"));
  if (s.active) {
    s.original = QString::fromUtf8(start).trimmed();
    if (!resolve(s.workdir, "refs/heads/" + s.original, s.originalId).isEmpty())
      resolve(s.workdir, s.original, s.originalId);
    hash.addData(s.originalId.toLatin1());
    const auto names = terms.trimmed().split('\n');
    if (names.size() >= 2) { s.badTerm = QString::fromUtf8(names[0]); s.goodTerm = QString::fromUtf8(names[1]); }
    if (!validTerm(s.badTerm) || !validTerm(s.goodTerm)) { result.error = QObject::tr("The native bisect terms are invalid. Inspect the session in Git."); return result; }
    const auto refs = gitCommand(s.workdir, {"for-each-ref", "--format=%(refname) %(objectname)", "refs/bisect/"});
    if (!refs.error.isEmpty()) { result.error = refs.error; return result; }
    hash.addData(refs.out);
    for (const auto &line : refs.out.split('\n')) {
      const int space = line.indexOf(' '); if (space < 0) continue;
      const auto name = QString::fromLatin1(line.left(space));
      const auto id = QString::fromLatin1(line.mid(space + 1));
      if (name == "refs/bisect/" + s.badTerm) s.bad = id;
      else if (name.startsWith("refs/bisect/" + s.goodTerm + '-')) s.good << id;
      else if (name.startsWith("refs/bisect/skip-")) s.skipped << id;
    }
    for (const auto &line : s.log.split('\n')) {
      if (line.startsWith("git bisect ")) { s.found = s.ambiguous = false; s.firstBad.clear(); s.possibleBad.clear(); }
      if (line == "# only skipped commits left to test") s.ambiguous = true;
      const auto capture = [&](const QString &prefix) {
        if (!line.startsWith(prefix)) return QString();
        const int end = line.indexOf(']', prefix.size());
        return end < 0 ? QString() : line.mid(prefix.size(), end - prefix.size());
      };
      const auto found = capture("# first " + s.badTerm + " commit: [");
      if (!found.isEmpty()) { s.firstBad = found; s.found = true; }
      const auto possible = capture("# possible first " + s.badTerm + " commit: [");
      if (!possible.isEmpty()) s.possibleBad << possible;
    }
    const auto candidate = s.noCheckout ? "BISECT_HEAD" : "BISECT_EXPECTED_REV";
    if (!resolve(s.workdir, candidate, s.candidate).isEmpty()) s.candidate = s.head;
    s.testingCommit = s.candidate;
    QByteArray tried; result.error = read(tryPath(s.gitdir), tried); if (!result.ok()) return result;
    hash.addData(tried);
    const auto marker = QJsonDocument::fromJson(tried).object();
    const auto identity = sessionId(s);
    s.sessionIdentity = identity; hash.addData(identity);
    if (!identity.isEmpty() && marker.value("session").toString().toLatin1() == identity && marker.value("commit").toString() == s.head) {
      s.testingCommit = s.head; s.tryingCommit = s.testingCommit != s.candidate;
    }
    s.checkoutNeeded = s.testingCommit != s.head;
    s.resetReason = originalAvailable(s);
  }
  s.blockReason = availability(s);
  s.fingerprint = hash.result();
  return result;
}

git::BisectResult git::BisectWorkflow::start(const BisectSnapshot &snapshot,
                                            const QString &good, const QString &bad) {
  BisectResult result; result.snapshot = snapshot;
  if (snapshot.active) { result.error = QObject::tr("A native bisect session is already active. Continue or Reset it first."); return result; }
  QString goodId, badId;
  result.error = resolve(snapshot.workdir, good, goodId);
  if (result.ok()) result.error = resolve(snapshot.workdir, bad, badId);
  if (!result.ok()) return result;
  if (goodId == badId) { result.error = QObject::tr("Choose distinct Good and Bad commits."); return result; }
  return execute(snapshot, {"bisect", "start", "--no-checkout", badId, goodId, "--"}, true);
}
git::BisectResult git::BisectWorkflow::act(const BisectSnapshot &snapshot, Action action) {
  BisectResult result; result.snapshot = snapshot;
  if (!snapshot.active) { result.error = QObject::tr("There is no native bisect session to continue."); return result; }
  if (action == Reset)
    return execute(snapshot, {"bisect", "reset"}, false, true);
  if (action == RetryCheckout) {
    if (!snapshot.checkoutNeeded && !snapshot.tryingCommit) return result;
    return execute(snapshot, {"status", "--porcelain=v1", "--untracked-files=no"}, true);
  }
  if (snapshot.checkoutNeeded) { result.error = QObject::tr("Check out the native candidate with Retry Checkout before marking it."); return result; }
  if (snapshot.found || snapshot.ambiguous) { result.error = QObject::tr("The search has finished. Use Reset / Return to Original to leave bisect."); return result; }
  const auto term = action == Good ? snapshot.goodTerm : action == Bad ? snapshot.badTerm : QString("skip");
  return execute(snapshot, {"bisect", term, snapshot.testingCommit}, true);
}
git::BisectResult git::BisectWorkflow::tryCommit(const BisectSnapshot &snapshot, const QString &commit) {
  auto result = inspect(snapshot.workdir);
  if (!result.ok()) return result;
  if (!snapshot.active || result.snapshot.fingerprint != snapshot.fingerprint) {
    result.error = QObject::tr("The native bisect state changed. Reload before trying a commit."); return result;
  }
  if (!result.snapshot.blockReason.isEmpty()) { result.error = result.snapshot.blockReason; return result; }
  if (result.snapshot.sessionIdentity.isEmpty()) { result.error = QObject::tr("Try Commit requires a reliable native session file identity on this platform. Continue testing the native candidate instead."); return result; }
  QString target; result.error = resolve(snapshot.workdir, commit, target); if (!result.ok()) return result;
  QLockFile lock(QDir(snapshot.gitdir).filePath("git-manager-bisect-operation.lock")); lock.setStaleLockTime(0);
  if (!lock.tryLock()) { result.error = QObject::tr("Another Git Manager bisect operation is running."); return result; }
  const auto checked = inspect(snapshot.workdir);
  if (!checked.ok() || checked.snapshot.fingerprint != snapshot.fingerprint || !checked.snapshot.blockReason.isEmpty()) {
    result.error = checked.ok() ? QObject::tr("Repository state changed before Try Commit. Reload and retry.") : checked.error; return result;
  }
  result.attempted = true;
  result.error = checkout(snapshot, target);
  if (result.ok()) result.error = saveTry(snapshot, target);
  const auto current = inspect(snapshot.workdir); result.snapshot = current.snapshot;
  if (result.error.isEmpty()) result.error = current.error;
  if (result.ok() && current.snapshot.sessionIdentity != snapshot.sessionIdentity)
    result.error = QObject::tr("The native session changed during Try Commit. Reload and review the actual checkout before continuing.");
  return result;
}
git::BisectResult git::BisectWorkflow::run(const BisectSnapshot &snapshot, const QString &program,
                                         const QStringList &arguments, const std::shared_ptr<std::atomic_bool> &stop) {
  auto result = inspect(snapshot.workdir);
  if (!result.ok()) return result;
  if (result.snapshot.fingerprint != snapshot.fingerprint || !snapshot.active) {
    result.error = QObject::tr("The native bisect state changed. Reload before running tests."); return result;
  }
  if (program.trimmed().isEmpty() || program.contains(QChar::Null)) { result.error = QObject::tr("Choose a test executable."); return result; }
  for (const auto &argument : arguments) if (argument.contains(QChar::Null)) { result.error = QObject::tr("Command arguments cannot contain null characters."); return result; }
  QLockFile lock(QDir(snapshot.gitdir).filePath("git-manager-bisect-operation.lock")); lock.setStaleLockTime(0);
  if (!lock.tryLock()) { result.error = QObject::tr("Another Git Manager bisect operation is running."); return result; }
  auto current = result.snapshot;
  if (current.tryingCommit) { result.error = QObject::tr("Return to the native candidate before starting automated tests."); return result; }
  bool verifyFirst = true;
  auto finish = [&] {
    const auto fresh = inspect(snapshot.workdir); result.snapshot = fresh.snapshot;
    if (result.error.isEmpty()) result.error = fresh.error;
    return result;
  };
  auto test = [&](const BisectSnapshot &before) {
    result.attempted = true;
    result.output += QObject::tr("Testing %1\n").arg(before.head);
    auto command = testCommand(snapshot.workdir, program, arguments, stop, result.stopped);
    result.output += QString::fromUtf8(command.out + command.err); ++result.tests; result.lastExit = command.code;
    if (result.output.size() > 16 * 1024 * 1024) result.error = QObject::tr("Automated bisect reached its output limit. This test was not classified.");
    if (!command.error.isEmpty()) result.error = command.error;
    if (result.stopped) { result.output += QObject::tr("\nStopped. The native bisect session was retained; this test was not classified.\n"); return command; }
    const auto checked = inspect(snapshot.workdir);
    if (!checked.ok()) result.error = checked.error;
    else if (checked.snapshot.fingerprint != before.fingerprint || !checked.snapshot.blockReason.isEmpty())
      result.error = QObject::tr("The test command changed HEAD, staging, working files or the native session. No result was marked; review the current state before continuing.\n%1").arg(checked.snapshot.blockReason);
    return command;
  };
  for (;;) {
    if (stop && stop->load()) { result.stopped = true; return finish(); }
    auto checked = inspect(snapshot.workdir);
    if (!checked.ok()) { result.error = checked.error; return finish(); }
    if (checked.snapshot.fingerprint != current.fingerprint) { result.error = QObject::tr("Repository state changed between tests. Reload before continuing."); return finish(); }
    current = checked.snapshot;
    if (!current.blockReason.isEmpty()) { result.error = current.blockReason; return finish(); }
    if (!current.active || current.found || current.ambiguous) return finish();
    if (current.checkoutNeeded) { result.error = QObject::tr("Retry Checkout before starting automated tests."); return finish(); }
    const auto command = test(current);
    if (!result.ok() || result.stopped) return finish();
    if (command.code < 0 || command.code >= 128) {
      result.error = QObject::tr("The test exited with %1. Codes outside 0–127 stop bisect without classifying the commit.").arg(command.code); return finish();
    }
    if (verifyFirst && (command.code == 126 || command.code == 127)) {
      verifyFirst = false;
      if (current.good.isEmpty()) { result.error = QObject::tr("A known Good commit is required to verify exit 126/127."); return finish(); }
      result.error = checkout(current, current.good.first()); if (!result.ok()) return finish();
      auto good = inspect(snapshot.workdir); if (!good.ok()) { result.error = good.error; return finish(); }
      const auto verified = test(good.snapshot);
      if (!result.ok() || result.stopped) return finish();
      result.error = checkout(good.snapshot, current.candidate); if (!result.ok()) return finish();
      checked = inspect(snapshot.workdir); if (!checked.ok()) { result.error = checked.error; return finish(); }
      current = checked.snapshot;
      if (verified.code < 0 || verified.code >= 128 || verified.code == command.code) {
        result.error = QObject::tr("Exit %1 also failed verification on a known Good commit. Check the test executable and arguments; no commit was classified.").arg(command.code); return finish();
      }
    }
    if (stop && stop->load()) { result.stopped = true; return finish(); }
    const auto term = command.code == 125 ? QString("skip") : command.code == 0 ? current.goodTerm : current.badTerm;
    auto marked = execute(current, {"bisect", term, current.candidate}, true, false, true);
    result.output += QObject::tr("Exit %1 → %2\n").arg(command.code).arg(term) + marked.output;
    result.attempted |= marked.attempted; current = marked.snapshot;
    if (!marked.ok()) { result.error = marked.error; return finish(); }
  }
}
