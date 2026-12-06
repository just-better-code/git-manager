// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "NativeReplay.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QProcessEnvironment>
#include "util/AtomicSaveFile.h"
#include <QSet>
#include <algorithm>

namespace {
struct Command { QByteArray out; QString error; QByteArray diagnostics; bool nativeCommand = false; int exitCode = -1; };
Command run(const QString &root, const QStringList &args) {
  QProcess p;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_EDITOR", "true"); env.insert("GIT_SEQUENCE_EDITOR", "true");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_NO_LAZY_FETCH", "1"); env.insert("GIT_MERGE_AUTOEDIT", "no");
  p.setProcessEnvironment(env); p.start("git", QStringList{"--no-pager", "-C", root, "-c", "color.ui=false", "-c", "log.showSignature=false", "-c", "diff.autoRefreshIndex=false"} + args);
  if (!p.waitForStarted(10000)) return {{}, QObject::tr("Cannot start Git."), {}};
  p.closeWriteChannel();
  if (!p.waitForFinished(120000)) { p.kill(); p.waitForFinished(); return {p.readAllStandardOutput(), QObject::tr("Git replay timed out. Inspect its native state before retrying."), p.readAllStandardError()}; }
  const auto out = p.readAllStandardOutput(), errors = p.readAllStandardError();
  const bool success = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
  return {out, success ? QString() : (errors.isEmpty() && out.isEmpty() ? QObject::tr("Git exited with status %1.").arg(p.exitCode()) : QString::fromUtf8(errors.isEmpty() ? out : errors)), errors, true, p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1};
}
QString value(const QString &root, const QStringList &args) { const auto r = run(root, args); return r.error.isEmpty() ? QString::fromUtf8(r.out.trimmed()) : QString(); }
QByteArray read(const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
QString manifest(const git::NativeReplayState &s) { return QDir(s.gitdir).filePath("git-manager-native-replay.json"); }
QString nativePath(const QString &root, const QString &name) { return value(root, {"rev-parse", "--path-format=absolute", "--git-path", name}); }
bool nativeActive(const git::NativeReplayState &s) {
  return QFileInfo::exists(QDir(s.gitdir).filePath("sequencer")) || QFileInfo::exists(QDir(s.gitdir).filePath("CHERRY_PICK_HEAD")) || QFileInfo::exists(QDir(s.gitdir).filePath("REVERT_HEAD"));
}
QByteArray fingerprint(const git::NativeReplayState &s) {
  QByteArray data = s.head.toUtf8() + '\0' + s.branch.toUtf8() + '\0' + read(manifest(s));
  for (const auto &name : {"CHERRY_PICK_HEAD", "REVERT_HEAD", "sequencer/head", "sequencer/todo", "sequencer/opts", "index"}) data += '\0' + read(QDir(s.gitdir).filePath(name));
  return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}
bool saveManifest(const git::NativeReplayState &s, const QStringList &ids, int mainline, bool noCommit) {
  QJsonObject j{{"version", 1}, {"head", s.head}, {"branch", s.branch}, {"reverting", s.reverting}, {"noCommit", noCommit}, {"mainline", mainline}, {"commits", QJsonArray::fromStringList(ids)}};
  AtomicSaveFile file(manifest(s)); return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(j).toJson(QJsonDocument::Compact)) > 0 && file.commit();
}
bool updateManifest(const git::NativeReplayState &s, const QJsonObject &object) {
  AtomicSaveFile file(manifest(s)); const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
QByteArray indexHash(const git::NativeReplayState &s) {
  return QCryptographicHash::hash(read(QDir(s.gitdir).filePath("index")), QCryptographicHash::Sha256).toHex();
}
QString cleanError(const QString &root) {
  const auto status = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=no", "--ignore-submodules=none"});
  if (!status.error.isEmpty()) return status.error;
  return status.out.isEmpty() ? QString() : QObject::tr("Commit or stash tracked Working Tree and Index changes before starting this operation.");
}
QString workingChanges(const QString &root, QSet<QByteArray> &paths) {
  // --name-only can report zero-stat entries as dirty without comparing their
  // contents when autoRefreshIndex is disabled. Numstat forces the comparison
  // while keeping the real Index untouched and bypassing external renderers.
  const auto diff = run(root, {"diff", "--numstat", "-z", "--no-renames", "--no-ext-diff", "--no-textconv", "--ignore-submodules=none", "--"});
  if (!diff.error.isEmpty()) return diff.error;
  for (const auto &record : diff.out.split('\0')) {
    if (record.isEmpty()) continue;
    const int first = record.indexOf('\t'), second = record.indexOf('\t', first + 1);
    if (first < 0 || second < 0) return QObject::tr("Git returned an invalid Working comparison. No replay changes were discarded.");
    paths.insert(record.mid(second + 1));
  }
  return {};
}
QString replayPaths(const git::NativeReplayState &s, int mainline, QSet<QByteArray> &paths) {
  for (const auto &entry : s.entries) {
    QStringList args{"diff-tree", "--no-commit-id", "--no-renames", "--name-only", "-r", "-z"};
    if (entry.parents.isEmpty()) args << "--root" << entry.id;
    else args << entry.parents.value(entry.parents.size() > 1 ? mainline - 1 : 0) << entry.id;
    args << "--";
    const auto changed = run(s.workdir, args);
    if (!changed.error.isEmpty()) return changed.error;
    for (const auto &path : changed.out.split('\0')) if (!path.isEmpty()) paths.insert(path);
  }
  return {};
}
QString currentReplayPaths(const git::NativeReplayState &s, QSet<QByteArray> &paths) {
  const auto marker = read(QDir(s.gitdir).filePath(s.reverting ? "REVERT_HEAD" : "CHERRY_PICK_HEAD")).trimmed();
  QString source;
  if (!marker.isEmpty()) source = value(s.workdir, {"rev-parse", "--verify", "--end-of-options", QString::fromLatin1(marker) + "^{commit}"});
  if (!marker.isEmpty() && source.isEmpty()) return QObject::tr("The current replay source cannot be verified. No staged changes were discarded.");
  const auto todo = read(QDir(s.gitdir).filePath("sequencer/todo"));
  for (const auto &line : todo.split('\n')) {
    const auto command = line.trimmed(); if (command.isEmpty() || command.startsWith('#')) continue;
    const auto words = command.split(' ');
    if (words.size() < 2 || words[0] != (s.reverting ? "revert" : "pick")) return QObject::tr("The native current replay command no longer matches its owner.");
    const auto queued = value(s.workdir, {"rev-parse", "--verify", "--end-of-options", QString::fromLatin1(words[1]) + "^{commit}"});
    if (queued.isEmpty() || (!source.isEmpty() && source != queued)) return QObject::tr("The native replay source and current queue disagree. No staged changes were discarded.");
    source = queued; break;
  }
  if (source.isEmpty()) return QObject::tr("The current failed replay step is unavailable. Inspect the native operation before recovery.");
  auto step = s; step.entries.clear();
  for (const auto &entry : s.entries) if (entry.id == source) step.entries << entry;
  if (step.entries.size() != 1) return QObject::tr("The current replay source is outside the reviewed batch. No staged changes were discarded.");
  return replayPaths(step, s.mainline, paths);
}
QString protectWorking(const git::NativeReplayState &s, int mainline, bool abort = false) {
  const auto flags = run(s.workdir, {"ls-files", "-v", "-z"});
  if (!flags.error.isEmpty()) return flags.error;
  for (const auto &record : flags.out.split('\0'))
    if (!record.isEmpty() && (record[0] == 'S' || (record[0] >= 'a' && record[0] <= 'z')))
      return QObject::tr("Temporarily clear Assume Unchanged and Skip Worktree flags before replay; their hidden Working bytes cannot be checked safely.");
  const auto others = run(s.workdir, {"ls-files", "--others", "-z"});
  if (!others.error.isEmpty()) return others.error;
  if (others.out.isEmpty()) return {};
  QSet<QByteArray> paths, directories;
  auto collect = [&](const QByteArray &bytes) { for (const auto &path : bytes.split('\0')) if (!path.isEmpty()) paths.insert(path); };
  if (abort) {
    const auto tree = run(s.workdir, {"ls-tree", "-r", "--name-only", "-z", s.originalHead});
    if (!tree.error.isEmpty()) return tree.error;
    collect(tree.out);
    if (s.segmented && s.segmentHead != s.originalHead) {
      const auto intermediate = run(s.workdir, {"ls-tree", "-r", "--name-only", "-z", s.segmentHead});
      if (!intermediate.error.isEmpty()) return intermediate.error;
      collect(intermediate.out);
    }
  } else {
    const auto error = replayPaths(s, mainline, paths);
    if (!error.isEmpty()) return error;
  }
  for (auto path : paths) while (path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); directories.insert(path); }
  for (auto path : others.out.split('\0')) {
    if (path.isEmpty()) continue;
    while (path.endsWith('/')) path.chop(1);
    const auto original = path; bool collision = paths.contains(path) || directories.contains(path);
    while (!collision && path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); collision = paths.contains(path); }
    if (collision) return QObject::tr("Untracked or ignored path '%1' could be overwritten by replay. Move or back it up outside the repository first.").arg(QString::fromUtf8(original));
  }
  return {};
}
git::NativeReplayResult finish(const git::NativeReplayState &before, const Command &command, bool allowConflict = true) {
  git::NativeReplayResult r; r.output = QString::fromUtf8(command.out + command.diagnostics); r.error = command.error;
  r.state = git::NativeReplay::inspect(before.workdir); r.changed = true;
  if (!r.state.error.isEmpty()) { r.error = r.state.error; return r; }
  if (r.state.active && r.state.noCommit && r.state.conflicts) {
    auto owner = QJsonDocument::fromJson(read(manifest(r.state))).object(); owner["noCommitConflict"] = true;
    if (!updateManifest(r.state, owner)) { r.error = QObject::tr("The native conflict was retained, but its no-commit recovery checkpoint could not be recorded. Abort remains available."); return r; }
    r.state = git::NativeReplay::inspect(before.workdir);
  }
  // A conflict is a retained native checkpoint, not an unhandled failure.
  if (allowConflict && command.nativeCommand && r.state.active && r.state.conflicts) r.error.clear();
  if (r.error.isEmpty() && !r.state.conflicts && !nativeActive(r.state)) {
    if (!QFile::remove(manifest(r.state)) && QFileInfo::exists(manifest(r.state))) r.error = QObject::tr("Replay finished, but its recovery record could not be removed.");
    r.state = git::NativeReplay::inspect(before.workdir);
  }
  return r;
}
Command continueNoCommit(const git::NativeReplayState &s) {
  QSet<QByteArray> unstaged;
  const auto comparisonError = workingChanges(s.workdir, unstaged);
  if (!comparisonError.isEmpty()) return {{}, comparisonError, {}};
  if (!unstaged.isEmpty()) return {{}, QObject::tr("Stage the complete conflict resolution before continuing no-commit replay."), {}};
  auto owner = QJsonDocument::fromJson(read(manifest(s))).object();
  const auto queueScope = s.segmented ? owner.value("segment").toArray() : owner.value("commits").toArray();
  QStringList remaining;
  const bool prepared = owner.value("noCommitPrepared").toBool();
  const auto todo = read(QDir(s.gitdir).filePath("sequencer/todo"));
  const auto todoHash = QCryptographicHash::hash(todo, QCryptographicHash::Sha256).toHex();
  if (prepared) {
    if (indexHash(s) != owner.value("noCommitIndex").toString().toLatin1())
      return {{}, QObject::tr("The no-commit Index changed after preparing continuation. Some remaining changes may already be applied. Inspect the staged result; replay was not repeated. Abort remains available."), {}};
    if (nativeActive(s) && todoHash != owner.value("noCommitTodo").toString().toLatin1())
      return {{}, QObject::tr("The native no-commit queue changed after preparing continuation. No replay was repeated. Abort remains available."), {}};
    for (const auto &id : owner.value("noCommitRemaining").toArray()) remaining << id.toString();
    QStringList reviewed;
    for (const auto &id : queueScope) reviewed << id.toString();
    if (remaining.size() > reviewed.size() || remaining != reviewed.mid(reviewed.size() - remaining.size()))
      return {{}, QObject::tr("The prepared no-commit queue is not the reviewed remaining suffix. No replay was repeated."), {}};
  } else {
    if (!owner.value("noCommitConflict").toBool())
      return {{}, QObject::tr("The native no-commit operation did not stop at a recorded conflict. Inspect its output before retrying; Abort remains available."), {}};
    if (s.sequencer) {
      QStringList queue;
      for (const auto &line : todo.split('\n')) {
        const auto command = line.trimmed(); if (command.isEmpty() || command.startsWith('#')) continue;
        const auto words = command.split(' ');
        if (words.size() < 2 || words[0] != "pick") return {{}, QObject::tr("The native no-commit queue cannot be verified."), {}};
        const auto id = value(s.workdir, {"rev-parse", "--verify", "--end-of-options", QString::fromLatin1(words[1]) + "^{commit}"});
        bool selected = false; for (const auto &entry : s.entries) selected |= entry.id == id;
        if (!selected) return {{}, QObject::tr("The native no-commit queue no longer matches the reviewed selection."), {}};
        queue << id;
      }
      if (queue.isEmpty()) return {{}, QObject::tr("The current no-commit source is missing from the native queue."), {}};
      QStringList reviewed; for (const auto &id : queueScope) reviewed << id.toString();
      if (queue.size() > reviewed.size() || queue != reviewed.mid(reviewed.size() - queue.size()))
        return {{}, QObject::tr("The native no-commit queue differs from the reviewed execution order. No commands were repeated."), {}};
      // The first command is the conflict the user has just resolved/staged.
      // Persist its exact remaining queue before removing native metadata.
      remaining = queue.mid(1);
    } else if (queueScope.size() != 1 && (queueScope.isEmpty() || owner.value("noCommitSingleSource").toString() != queueScope.last().toString()))
      return {{}, QObject::tr("The remaining no-commit queue is missing. No commits were replayed again; Abort remains available."), {}};
    owner["noCommitPrepared"] = true;
    owner["noCommitIndex"] = QString::fromLatin1(indexHash(s));
    owner["noCommitTodo"] = QString::fromLatin1(todoHash);
    owner["noCommitRemaining"] = QJsonArray::fromStringList(remaining);
    if (!updateManifest(s, owner)) return {{}, QObject::tr("Cannot record no-commit continuation. The native checkpoint was retained."), {}};
  }
  Command quit;
  if (nativeActive(s)) {
    quit = run(s.workdir, {"cherry-pick", "--quit"});
    if (!quit.error.isEmpty()) return quit;
    if (indexHash(s) != owner.value("noCommitIndex").toString().toLatin1()) return {{}, QObject::tr("The Index changed while releasing the native checkpoint. Replay was not repeated; Abort remains available."), quit.out + quit.diagnostics};
  }
  if (remaining.isEmpty()) return quit;
  QStringList args{"cherry-pick", "--no-edit", "--no-commit"};
  const int mainline = s.segmented ? s.segmentMainline : s.mainline;
  if (mainline > 0) args << "--mainline" << QString::number(mainline);
  args << remaining;
  auto result = run(s.workdir, args); result.diagnostics = quit.out + quit.diagnostics + result.diagnostics;
  const auto fresh = git::NativeReplay::inspect(s.workdir);
  if (nativeActive(fresh) || (remaining.size() == 1 && fresh.conflicts)) {
    // Git now owns the next native checkpoint. Its todo, not the previous
    // consumed conflict, becomes the source of truth on the next Continue.
    owner.remove("noCommitPrepared"); owner.remove("noCommitIndex"); owner.remove("noCommitTodo"); owner.remove("noCommitRemaining");
    if (!nativeActive(fresh)) owner["noCommitSingleSource"] = remaining.first();
    else owner.remove("noCommitSingleSource");
    owner["noCommitConflict"] = fresh.conflicts;
    if (!updateManifest(s, owner)) { result.error = QObject::tr("The next native checkpoint was retained, but updating no-commit recovery failed. Inspect it before retrying."); result.nativeCommand = false; }
  }
  // With no native checkpoint, keep the prepared Index hash on failure. A
  // retry can run pending commands only if none of them changed that Index.
  return result;
}
QStringList jsonIds(const QJsonValue &value) {
  QStringList ids; for (const auto &id : value.toArray()) ids << id.toString(); return ids;
}
void clearNoCommitCheckpoint(QJsonObject &owner) {
  for (const auto &key : {"noCommitPrepared", "noCommitIndex", "noCommitTodo", "noCommitRemaining", "noCommitSingleSource", "noCommitConflict"}) owner.remove(key);
}
git::NativeReplayResult segmentResult(const git::NativeReplayState &s, const QString &error, const QString &output) {
  git::NativeReplayResult result; result.state = git::NativeReplay::inspect(s.workdir); result.error = error; result.output = output; result.changed = true;
  if (!result.state.error.isEmpty()) result.error = result.state.error;
  return result;
}
bool verifiedEmptyRevert(const git::NativeReplayState &s, const Command &command, const QJsonObject &owner) {
  if (!s.reverting || !command.nativeCommand || command.exitCode != 1 || s.segment.size() != 1 || s.conflicts || nativeActive(s) ||
      s.head != owner.value("segmentHead").toString() || indexHash(s) != owner.value("segmentIndex").toString().toLatin1()) return false;
  QSet<QByteArray> dirty;
  if (!workingChanges(s.workdir, dirty).isEmpty() || !dirty.isEmpty()) return false;
  auto step = s; step.entries.clear();
  for (const auto &entry : s.entries) if (entry.id == s.segment.first()) step.entries << entry;
  if (step.entries.size() != 1) return false;
  QSet<QByteArray> touched;
  if (!replayPaths(step, s.segmentMainline, touched).isEmpty()) return false;
  const auto &entry = step.entries.first();
  Command difference;
  if (entry.parents.isEmpty()) difference = run(s.workdir, {"ls-tree", "-r", "--name-only", "-z", s.head});
  else {
    const auto parent = entry.parents.value(entry.parents.size() > 1 ? s.segmentMainline - 1 : 0);
    if (parent.isEmpty()) return false;
    difference = run(s.workdir, {"diff-tree", "--no-commit-id", "--no-renames", "--no-ext-diff", "--no-textconv", "--name-only", "-r", "-z", parent, s.head, "--"});
  }
  if (!difference.error.isEmpty()) return false;
  for (const auto &path : difference.out.split('\0')) if (!path.isEmpty() && touched.contains(path)) return false;
  return true;
}
git::NativeReplayResult runSegments(const git::NativeReplayState &snapshot, bool starting, git::NativeReplay::Action action = git::NativeReplay::Continue) {
  const auto root = snapshot.workdir;
  QString output;
  auto owner = QJsonDocument::fromJson(read(manifest(snapshot))).object();
  auto fail = [&](const QString &error) { return segmentResult(snapshot, error, output); };
  auto persist = [&] { return updateManifest(snapshot, owner); };
  auto actualHead = [&] { return value(root, {"rev-parse", "--verify", "HEAD"}); };
  auto actualBranch = [&] { return value(root, {"symbolic-ref", "--quiet", "HEAD"}); };
  auto exact = [&](const QString &headKey, const QString &indexKey) {
    return actualBranch() == snapshot.branch && actualHead() == owner.value(headKey).toString() && indexHash(snapshot) == owner.value(indexKey).toString().toLatin1();
  };
  if (action == git::NativeReplay::Abort) {
    if (actualBranch() != snapshot.branch) return fail(QObject::tr("The current branch changed before Abort. No reset was run."));
    if (nativeActive(snapshot)) {
      const auto command = run(root, {snapshot.reverting ? "revert" : "cherry-pick", "--abort"}); output += QString::fromUtf8(command.out + command.diagnostics);
      if (!command.error.isEmpty()) return fail(command.error);
      if (actualHead() != snapshot.segmentHead || nativeActive(snapshot)) return fail(QObject::tr("Native Abort did not restore the active segment's original HEAD. The complete batch recovery was retained."));
      owner["segmentPhase"] = "abortReset"; owner["segmentResultHead"] = actualHead(); owner["segmentResultIndex"] = QString::fromLatin1(indexHash(snapshot));
      if (!persist()) return fail(QObject::tr("The native segment was aborted, but recording the remaining whole-batch Abort failed. Recovery was retained."));
    } else if (!snapshot.noCommit) {
      const auto phase = owner.value("segmentPhase").toString();
      const bool known = (phase == "ready" || phase == "running" || phase == "empty") ? exact("segmentHead", "segmentIndex") :
          (phase == "completed" || phase == "abortReset") ? exact("segmentResultHead", "segmentResultIndex") :
          phase == "paused" && actualHead() == snapshot.segmentHead && cleanError(root).isEmpty();
      if (!known) return fail(QObject::tr("The native segment ended outside this recovery window. Its current HEAD cannot be proven safe to reset. Use Keep Current State after reviewing it."));
    }
    if (actualBranch() != snapshot.branch) return fail(QObject::tr("The current branch changed before restoring the whole-batch HEAD. Recovery was retained."));
    const auto reset = run(root, {"reset", "--merge", snapshot.originalHead}); output += QString::fromUtf8(reset.out + reset.diagnostics);
    if (!reset.error.isEmpty()) return fail(reset.error);
    if (actualHead() != snapshot.originalHead || nativeActive(snapshot)) return fail(QObject::tr("The original whole-batch HEAD could not be verified after Abort. Recovery was retained."));
    if (!QFile::remove(manifest(snapshot))) return fail(QObject::tr("The batch was aborted, but its application recovery record could not be removed."));
    return segmentResult(snapshot, {}, output);
  }
  bool resume = !starting;
  for (int iteration = 0; iteration <= snapshot.entries.size() + 1; ++iteration) {
    auto state = git::NativeReplay::inspect(root);
    if (!state.error.isEmpty()) return fail(state.error);
    owner = QJsonDocument::fromJson(read(manifest(state))).object();
    auto phase = owner.value("segmentPhase").toString();
    if (phase == "empty") {
      if (nativeActive(state) || state.conflicts || !exact("segmentHead", "segmentIndex")) return fail(QObject::tr("The verified empty step's HEAD or Index changed. Its Skip checkpoint was retained."));
      if (action != git::NativeReplay::Skip) return fail(QObject::tr("The current revert step is already empty. Use Skip Current Commit to consume only that step and continue the remaining batch."));
      owner["segmentPhase"] = "completed"; owner["segmentResultHead"] = actualHead(); owner["segmentResultIndex"] = QString::fromLatin1(indexHash(state));
      if (!persist()) return fail(QObject::tr("Cannot record Skip of the verified empty step. Remaining commands were not launched."));
      resume = false; action = git::NativeReplay::Continue; continue;
    }
    if (phase == "running" && !nativeActive(state) && !state.conflicts && !owner.value("noCommitPrepared").toBool() && exact("segmentHead", "segmentIndex")) {
      owner["segmentPhase"] = "ready";
      if (!persist()) return fail(QObject::tr("Cannot record the unchanged segment retry checkpoint."));
      phase = "ready";
    }
    if (phase == "completed") {
      if (nativeActive(state) || !exact("segmentResultHead", "segmentResultIndex")) return fail(QObject::tr("HEAD or Index changed after completing a segment. No remaining commands were repeated."));
      const auto remaining = jsonIds(owner.value("remaining"));
      if (remaining.isEmpty()) {
        if (!QFile::remove(manifest(state))) return fail(QObject::tr("The complete batch finished, but its recovery record could not be removed."));
        return segmentResult(state, {}, output);
      }
      const auto choices = owner.value("entryMainlines").toObject();
      const int mainline = choices.value(remaining.first()).toInt(-1);
      QStringList segment; for (const auto &id : remaining) { if (choices.value(id).toInt(-1) != mainline) break; segment << id; }
      if (mainline < 0 || segment.isEmpty()) return fail(QObject::tr("The next reviewed replay segment is invalid."));
      owner["segment"] = QJsonArray::fromStringList(segment); owner["remaining"] = QJsonArray::fromStringList(remaining.mid(segment.size()));
      owner["segmentMainline"] = mainline; owner["segmentHead"] = actualHead(); owner["segmentIndex"] = QString::fromLatin1(indexHash(state)); owner["segmentPhase"] = "ready";
      clearNoCommitCheckpoint(owner);
      if (!persist()) return fail(QObject::tr("Cannot record the next reviewed segment. Remaining commands were not launched."));
      phase = "ready"; resume = false; state = git::NativeReplay::inspect(root);
    }
    Command command;
    if (phase == "ready") {
      if (nativeActive(state) || state.conflicts || !exact("segmentHead", "segmentIndex")) return fail(QObject::tr("The prepared segment's HEAD or Index changed. No commands were repeated."));
      const auto protection = protectWorking(state, state.mainline);
      if (!protection.isEmpty()) return fail(protection);
      QSet<QByteArray> dirty; const auto compare = workingChanges(root, dirty);
      if (!compare.isEmpty()) return fail(compare);
      if (!dirty.isEmpty()) return fail(QObject::tr("Working changes appeared before the next segment. Preserve them before continuing."));
      if (action == git::NativeReplay::Skip) return fail(QObject::tr("No failed native step exists to skip. Continue starts the prepared segment."));
      owner["segmentPhase"] = "running";
      if (!persist()) return fail(QObject::tr("Cannot record segment launch. No commands were run."));
      QStringList args{state.reverting ? "revert" : "cherry-pick", "--no-edit"};
      if (state.segmentMainline > 0) args << "--mainline" << QString::number(state.segmentMainline);
      if (state.noCommit) args << "--no-commit";
      args << state.segment; command = run(root, args);
    } else if (resume && (phase == "paused" || phase == "running")) {
      if (state.noCommit && action == git::NativeReplay::Continue) command = continueNoCommit(state);
      else if (nativeActive(state)) command = run(root, {state.reverting ? "revert" : "cherry-pick", action == git::NativeReplay::Skip ? "--skip" : "--continue"});
      else return fail(QObject::tr("The running segment has no native checkpoint. It may already be applied. No commands were repeated; review Keep Current State or Abort."));
    } else return fail(QObject::tr("The segment checkpoint cannot be continued in its current phase."));
    output += QString::fromUtf8(command.out + command.diagnostics);
    const auto fresh = git::NativeReplay::inspect(root);
    if (!fresh.error.isEmpty()) return fail(fresh.error);
    owner = QJsonDocument::fromJson(read(manifest(fresh))).object();
    if (nativeActive(fresh) || fresh.conflicts) {
      owner["segmentPhase"] = "paused";
      if (fresh.noCommit) {
        owner["noCommitConflict"] = fresh.conflicts;
        if (!nativeActive(fresh) && fresh.segment.size() == 1) owner["noCommitSingleSource"] = fresh.segment.first();
      }
      if (!persist()) return fail(QObject::tr("The native checkpoint was retained, but recording the segment pause failed."));
      return segmentResult(fresh, command.nativeCommand && fresh.conflicts ? QString() : command.error, output);
    }
    if (!command.error.isEmpty()) {
      if (verifiedEmptyRevert(fresh, command, owner)) owner["segmentPhase"] = "empty";
      else if (owner.value("noCommitPrepared").toBool()) owner["segmentPhase"] = "paused";
      else if (exact("segmentHead", "segmentIndex")) owner["segmentPhase"] = "ready";
      if (!persist()) return fail(QObject::tr("The segment failed and updating its retry checkpoint also failed. Recovery was retained."));
      return fail(command.error);
    }
    owner["segmentPhase"] = "completed"; owner["segmentResultHead"] = actualHead(); owner["segmentResultIndex"] = QString::fromLatin1(indexHash(fresh));
    clearNoCommitCheckpoint(owner);
    if (!persist()) return fail(QObject::tr("The segment finished, but recording its completion failed. It will not be repeated automatically."));
    resume = false; action = git::NativeReplay::Continue;
  }
  return fail(QObject::tr("Replay segment progress did not converge. Recovery was retained."));
}
}

bool git::NativeReplay::isActive(const QString &root) {
  const auto path = nativePath(root, "git-manager-native-replay.json");
  return !path.isEmpty() && QFileInfo::exists(path);
}
git::NativeReplayState git::NativeReplay::inspect(const QString &root, bool reverting, const QStringList &ids) {
  NativeReplayState s; s.workdir = root; s.reverting = reverting;
  s.gitdir = nativePath(root, "."); s.head = value(root, {"rev-parse", "--verify", "HEAD"}); s.branch = value(root, {"symbolic-ref", "--quiet", "HEAD"});
  if (s.gitdir.isEmpty() || s.head.isEmpty()) { s.error = QObject::tr("Replay requires an existing commit in a working repository."); return s; }
  if (QFileInfo(manifest(s)).isSymLink()) { s.error = QObject::tr("The replay recovery record must not be a symbolic link."); return s; }
  auto selected = ids;
  if (QFileInfo::exists(manifest(s))) {
    QJsonParseError error; const auto doc = QJsonDocument::fromJson(read(manifest(s)), &error); const auto j = doc.object();
    if (error.error != QJsonParseError::NoError || j.value("version").toInt() != 1 || j.value("head").toString().isEmpty()) { s.error = QObject::tr("The replay recovery record is invalid. Inspect the native Git operation before changing it."); return s; }
    s.active = true; s.reverting = j.value("reverting").toBool(); s.noCommit = j.value("noCommit").toBool(); s.mainline = j.value("mainline").toInt(); s.originalHead = j.value("head").toString();
    s.segmented = j.value("segmented").toBool(); s.segmentHead = j.value("segmentHead").toString(); s.segmentPhase = j.value("segmentPhase").toString(); s.segmentMainline = j.value("segmentMainline").toInt();
    for (const auto &id : j.value("segment").toArray()) s.segment << id.toString();
    for (const auto &id : j.value("remaining").toArray()) s.remaining << id.toString();
    if (s.branch != j.value("branch").toString()) { s.error = QObject::tr("The current branch differs from the replay owner. Return to its original branch before continuing."); return s; }
    selected.clear(); for (const auto &id : j.value("commits").toArray()) selected << id.toString();
  }
  s.sequencer = QFileInfo::exists(QDir(s.gitdir).filePath("sequencer"));
  if (s.active && s.sequencer && QString::fromLatin1(read(QDir(s.gitdir).filePath("sequencer/head")).trimmed()) != (s.segmented ? s.segmentHead : s.originalHead)) {
    s.error = QObject::tr("The native sequencer belongs to a different original HEAD. No replay command was run."); return s;
  }
  const auto unmerged = run(root, {"ls-files", "--unmerged", "-z"}); if (!unmerged.error.isEmpty()) { s.error = unmerged.error; return s; } s.conflicts = !unmerged.out.isEmpty();
  if (!s.active && !selected.isEmpty()) {
    if (selected.size() > 500) { s.error = QObject::tr("Select at most 500 commits per batch."); return s; }
    const QSet<QString> requested(selected.begin(), selected.end());
    const auto graph = run(root, QStringList{"rev-list", "--topo-order"} + selected + QStringList{"--"});
    if (!graph.error.isEmpty()) { s.error = graph.error; return s; }
    selected.clear(); for (const auto &line : graph.out.split('\n')) { const auto id = QString::fromLatin1(line); if (requested.contains(id)) selected << id; }
    if (selected.size() != requested.size()) { s.error = QObject::tr("A selected commit is no longer available. Refresh history and select it again."); return s; }
    if (!reverting) std::reverse(selected.begin(), selected.end());
  }
  for (const auto &id : selected) {
    const auto raw = run(root, {"cat-file", "commit", id});
    if (!raw.error.isEmpty()) { s.error = raw.error; return s; }
    NativeReplayEntry entry; entry.id = id; entry.subject = value(root, {"show", "-s", "--format=%s", id, "--"});
    for (const auto &line : raw.out.left(raw.out.indexOf("\n\n")).split('\n')) if (line.startsWith("parent ")) entry.parents << QString::fromLatin1(line.mid(7));
    entry.mainline = entry.parents.size() > 1 ? s.mainline : 0;
    s.entries << entry;
  }
  const auto owner = QJsonDocument::fromJson(read(manifest(s))).object();
  if (s.segmented) {
    QStringList reviewed; for (const auto &id : owner.value("commits").toArray()) reviewed << id.toString();
    const auto suffix = s.segment + s.remaining;
    const auto choices = owner.value("entryMainlines").toObject();
    bool valid = !s.segment.isEmpty() && suffix.size() <= reviewed.size() && suffix == reviewed.mid(reviewed.size() - suffix.size()) && !s.segmentHead.isEmpty();
    for (const auto &entry : s.entries) valid &= choices.value(entry.id).toInt(-1) == entry.mainline;
    for (const auto &id : s.segment) valid &= choices.value(id).toInt(-1) == s.segmentMainline;
    if (!valid || !QStringList{"ready", "running", "paused", "completed", "abortReset", "empty"}.contains(s.segmentPhase)) { s.error = QObject::tr("The reviewed segment and remaining replay suffix cannot be verified. Recovery was retained."); return s; }
  }
  s.canKeepCurrent = s.active && !s.conflicts && !nativeActive(s) && !owner.value("noCommitPrepared").toBool() &&
      !(s.segmented && QStringList{"ready", "completed", "abortReset", "empty"}.contains(s.segmentPhase));
  s.fingerprint = fingerprint(s); return s;
}
git::NativeReplayResult git::NativeReplay::start(const NativeReplayState &review, const QStringList &ids, int mainline, bool noCommit) {
  NativeReplayResult r; r.state = review;
  if (!review.error.isEmpty()) { r.error = review.error; return r; }
  auto current = inspect(review.workdir, review.reverting, ids);
  if (!current.error.isEmpty()) { r.error = current.error; return r; }
  if (current.active || nativeActive(current) || current.fingerprint != review.fingerprint) { r.error = QObject::tr("Repository state changed. Reload the replay review before starting."); return r; }
  if (ids.isEmpty() || current.entries.size() != ids.size()) { r.error = QObject::tr("Select commits to replay."); return r; }
  QSet<QString> expected, actual; for (const auto &entry : review.entries) expected.insert(entry.id); for (const auto &id : ids) actual.insert(id);
  if (expected != actual || actual.size() != ids.size()) { r.error = QObject::tr("The replay selection changed. Reopen the review."); return r; }
  for (const auto &entry : current.entries) if (entry.parents.size() > 1 && (mainline < 1 || mainline > entry.parents.size())) { r.error = QObject::tr("Choose a valid mainline parent for every selected merge commit."); return r; }
  bool ordinary = false, merges = false;
  for (const auto &entry : current.entries) { ordinary |= entry.parents.size() <= 1; merges |= entry.parents.size() > 1; }
  const bool segmented = mainline > 1 && ordinary && merges;
  if (mainline > 1 && !merges) { r.error = QObject::tr("Ordinary commits do not have a selectable mainline parent."); return r; }
  const auto dirty = cleanError(review.workdir); if (!dirty.isEmpty()) { r.error = dirty; return r; }
  const auto protection = protectWorking(current, mainline); if (!protection.isEmpty()) { r.error = protection; return r; }
  for (const auto &name : {"rebase-merge", "rebase-apply", "MERGE_HEAD", "BISECT_START", "git-manager-subtree-pending.json", "gitflow/state/merge.json", "git-manager-historical-changes.json"}) if (QFileInfo::exists(QDir(current.gitdir).filePath(name))) { r.error = QObject::tr("Finish or abort the current Git operation before starting replay."); return r; }
  QLockFile lock(manifest(current) + ".lock"); lock.setStaleLockTime(0); if (!lock.tryLock(0)) { r.error = QObject::tr("Another replay command is running."); return r; }
  if (fingerprint(current) != review.fingerprint || !saveManifest(current, ids, mainline, noCommit && !current.reverting)) { r.error = QObject::tr("Cannot record the reviewed replay state. No replay was started."); return r; }
  if (segmented) {
    auto owner = QJsonDocument::fromJson(read(manifest(current))).object(); QJsonObject choices;
    for (const auto &entry : current.entries) choices[entry.id] = entry.parents.size() > 1 ? mainline : 0;
    const int firstMainline = choices.value(ids.first()).toInt(); QStringList segment;
    for (const auto &id : ids) { if (choices.value(id).toInt() != firstMainline) break; segment << id; }
    owner["segmented"] = true; owner["entryMainlines"] = choices; owner["segment"] = QJsonArray::fromStringList(segment); owner["remaining"] = QJsonArray::fromStringList(ids.mid(segment.size()));
    owner["segmentMainline"] = firstMainline; owner["segmentHead"] = current.head; owner["segmentIndex"] = QString::fromLatin1(indexHash(current)); owner["segmentPhase"] = "ready";
    if (!updateManifest(current, owner)) { r.state = inspect(current.workdir); r.error = QObject::tr("Cannot record the reviewed segment plan. No replay was started."); return r; }
    return runSegments(inspect(current.workdir), true);
  }
  QStringList args{current.reverting ? "revert" : "cherry-pick", "--no-edit"};
  if (mainline > 0) args << "--mainline" << QString::number(mainline);
  if (noCommit && !current.reverting) args << "--no-commit";
  args << ids;
  const auto command = run(current.workdir, args);
  r = finish(current, command);
  if (!command.error.isEmpty() && !nativeActive(r.state) && !r.state.conflicts && r.state.head == current.head && cleanError(current.workdir).isEmpty()) { QFile::remove(manifest(current)); r.state = inspect(current.workdir); }
  return r;
}
git::NativeReplayResult git::NativeReplay::resume(const NativeReplayState &review, Action action) {
  NativeReplayResult r; r.state = review;
  const auto current = inspect(review.workdir);
  if (!current.error.isEmpty()) { r.error = current.error; return r; }
  if (!current.active || current.fingerprint != review.fingerprint) { r.error = QObject::tr("Replay state changed. Reload before continuing or aborting."); return r; }
  const auto owner = QJsonDocument::fromJson(read(manifest(current))).object();
  const bool noNativeState = !nativeActive(current) && !current.conflicts;
  const bool alreadyAborted = action == Abort && noNativeState && current.head == current.originalHead && cleanError(current.workdir).isEmpty();
  if (action == KeepCurrent || alreadyAborted) {
    if (!noNativeState || (action == KeepCurrent && (owner.value("noCommitPrepared").toBool() ||
        (current.segmented && QStringList{"ready", "completed", "abortReset", "empty"}.contains(current.segmentPhase))))) {
      r.error = QObject::tr("Native replay or a prepared no-commit checkpoint is still pending. Continue or Abort it before closing recovery."); return r;
    }
    QLockFile lock(manifest(current) + ".lock"); lock.setStaleLockTime(0);
    if (!lock.tryLock(0) || fingerprint(current) != review.fingerprint || nativeActive(current)) { r.error = QObject::tr("Replay state changed while closing recovery. Reload and review it again."); return r; }
    if (!QFile::remove(manifest(current))) { r.error = QObject::tr("Cannot remove the application replay record. Git contents were left unchanged."); return r; }
    r.state = inspect(current.workdir); r.changed = true;
    r.output = QObject::tr("Closed the application recovery record. HEAD, Index, Working Tree and refs were left unchanged."); return r;
  }
  if (current.noCommit && current.head != current.originalHead) { r.error = QObject::tr("HEAD changed outside this no-commit replay. Inspect the repository before recovery."); return r; }
  if (current.noCommit && action == Skip) { r.error = QObject::tr("No-commit replay keeps staged choices. Resolve and stage the chosen result, then Continue; Abort cancels the entire batch."); return r; }
  if (action == Continue && current.conflicts) { r.error = QObject::tr("Resolve and stage every conflict before continuing."); return r; }
  const auto protection = protectWorking(current, current.mainline, action == Abort); if (!protection.isEmpty()) { r.error = protection; return r; }
  QLockFile lock(manifest(current) + ".lock"); lock.setStaleLockTime(0); if (!lock.tryLock(0)) { r.error = QObject::tr("Another replay command is running."); return r; }
  if (action != Continue) {
    // Never discard new edits to already resolved or unrelated files.
    QSet<QByteArray> dirty;
    const auto comparisonError = workingChanges(current.workdir, dirty);
    const auto unmerged = run(current.workdir, {"ls-files", "--unmerged", "-z"});
    if (!comparisonError.isEmpty() || !unmerged.error.isEmpty()) { r.error = comparisonError.isEmpty() ? unmerged.error : comparisonError; return r; }
    QSet<QByteArray> unresolved;
    for (const auto &record : unmerged.out.split('\0')) { const int tab = record.indexOf('\t'); if (tab >= 0) unresolved.insert(record.mid(tab + 1)); }
    for (const auto &path : dirty) if (!path.isEmpty() && !unresolved.contains(path)) { r.error = QObject::tr("Unstaged edits remain outside unresolved conflicts. Save, stage or stash them before discarding the current replay step."); return r; }
  }
  QSet<QByteArray> owned;
  const auto pathsError = current.noCommit ? replayPaths(current, current.mainline, owned) :
      current.segmented && !nativeActive(current) && !current.conflicts ? QString() : currentReplayPaths(current, owned);
  if (!pathsError.isEmpty()) { r.error = pathsError; return r; }
  const auto staged = run(current.workdir, {"diff", "--cached", "--name-only", "--no-renames", "-z", current.noCommit ? current.originalHead : current.head, "--"});
  if (!staged.error.isEmpty()) { r.error = staged.error; return r; }
  for (const auto &path : staged.out.split('\0')) if (!path.isEmpty() && !owned.contains(path)) {
    r.error = QObject::tr("Staged file '%1' is outside %2. Save its staged contents through Index Editor before unstaging it, then retry recovery. Working may contain different contents.")
        .arg(QString::fromUtf8(path), current.noCommit ? QObject::tr("this no-commit batch") : QObject::tr("the current replay step")); return r;
  }
  if (fingerprint(current) != review.fingerprint) { r.error = QObject::tr("Replay state changed while checking recovery. Reload and review it again."); return r; }
  if (current.segmented) return runSegments(current, false, action);
  Command command;
  if (current.noCommit && action == Continue) command = continueNoCommit(current);
  else if (nativeActive(current)) command = run(current.workdir, {current.reverting ? "revert" : "cherry-pick", action == Abort ? "--abort" : action == Skip ? "--skip" : "--continue"});
  else if (action == Abort && current.noCommit) command = run(current.workdir, {"reset", "--merge", current.originalHead});
  else { r.error = QObject::tr("Native replay state is missing. Reload and review the current HEAD, then use Keep Current State to close only the application recovery record."); return r; }
  if (action == Abort && command.error.isEmpty() && value(current.workdir, {"rev-parse", "HEAD"}) != current.originalHead)
    command.error = QObject::tr("Git returned from Abort without restoring the original batch HEAD. The recovery record was retained.");
  r = finish(current, command, action != Abort);
  return r;
}
