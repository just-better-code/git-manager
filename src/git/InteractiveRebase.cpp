// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "InteractiveRebase.h"
#include "SelectiveStash.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QSet>
#include <QHash>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUuid>
#include <memory>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace {
const QByteArray sequenceEditor = R"SCRIPT(#!/bin/sh
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
expected=$(cat "$dir/head")
branch=$(cat "$dir/branch")
test "$(git rev-parse --verify HEAD)" = "$expected" || exit 1
test "$(git symbolic-ref -q HEAD)" = "$branch" || exit 1
if test -f "$dir/upstream-ref"; then
  upstream=$(cat "$dir/upstream-ref")
  test "$(git rev-parse --symbolic-full-name '@{upstream}')" = "$upstream" || exit 1
  test "$(git rev-parse --verify "$upstream")" = "$(cat "$dir/onto")" || exit 1
  git config --local --null --list > "$dir/config-current"
  cmp -s "$dir/pull-config" "$dir/config-current" || exit 1
  rm "$dir/config-current"
fi
git diff --quiet --ignore-submodules=none || exit 1
git diff --cached --quiet --ignore-submodules=none || exit 1
git ls-files --others -z > "$dir/untracked-current"
cmp -s "$dir/untracked" "$dir/untracked-current" || exit 1
git ls-files -v -z > "$dir/flags-current"
cmp -s "$dir/flags" "$dir/flags-current" || exit 1
rm "$dir/untracked-current" "$dir/flags-current"
state=$(git rev-parse --git-path rebase-merge)
cat "$dir/owner" > "$state/git-manager-owner"
cat "$dir/todo" > "$1"
)SCRIPT";
const QByteArray messageEditor = R"SCRIPT(#!/bin/sh
set -eu
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if test -f "$dir/override-message"; then
  cat "$dir/override-message" > "$1"
  rm "$dir/override-message"
  exit 0
fi
state=$(git rev-parse --git-path rebase-merge/done)
last=
while read -r action id rest; do
  case "$action" in pick|reword|edit|squash|fixup|drop) last=$id;; esac
done < "$state"
case "$last" in ''|*[!0-9a-fA-F]*) exit 1;; esac
id=$(git rev-parse --verify --end-of-options "$last^{commit}")
if test -f "$dir/message-$id"; then cat "$dir/message-$id" > "$1"; fi
)SCRIPT";
// Keep accepting the original helpers when reopening an older owned session.
// New plans preserve Git's labels/resets/merge commands instead of replacing
// its topology with a linear sequence of picks.
const QByteArray topologySequenceEditor = [] {
  auto script = sequenceEditor;
  script.replace("cat \"$dir/todo\" > \"$1\"", R"TOPO(
for kind in generic-onto generic-base; do
  if test -f "$dir/$kind-ref"; then
    test "$(git rev-parse --verify --end-of-options "$(cat "$dir/$kind-ref")^{commit}")" = "$(cat "$dir/$kind")" || exit 1
  fi
done
if ! test -f "$dir/preserve-merges"; then
  cat "$dir/todo" > "$1"
  cat "$dir/owner" > "$dir/native-reviewed"
  exit 0
fi
previous=
pending_break=
flush_break() {
  if test -n "$pending_break"; then printf 'break\n' >> "$output"; pending_break=; fi
}
output="$dir/native-todo"
: > "$output"
while IFS= read -r line; do
  read -r action id rest <<EOF
$line
EOF
  case "$action" in
    pick|merge)
      source=$id
      if test "$action" = merge; then
        case "$id" in -C|-c) ;; *) exit 1;; esac
        source=${rest%% *}
      fi
      oid=$(git rev-parse --verify --end-of-options "$source^{commit}")
      planned=$(awk -v id="$oid" '$2 == id {print $1; found++} END {if (found != 1) exit 1}' "$dir/todo")
      if test "$action" = merge; then
        flush_break
        case "$planned" in
          pick) printf '%s\n' "$line" >> "$output";;
          reword) printf 'merge -c %s %s\n' "$source" "${rest#* }" >> "$output";;
          edit) printf '%s\n' "$line" >> "$output"; pending_break=1;;
          *) echo 'This merge action cannot preserve the reviewed topology.' >&2; exit 1;;
        esac
        previous=merge
      else
        case "$planned" in
          squash|fixup) test -n "$previous" || { echo 'Squash cannot cross a topology label, reset or branch boundary.' >&2; exit 1; };;
          drop) ;;
          *) flush_break; previous=commit;;
        esac
        printf '%s %s\n' "$planned" "$oid" >> "$output"
      fi;;
    label|reset) flush_break; previous=; printf '%s\n' "$line" >> "$output";;
    *) printf '%s\n' "$line" >> "$output";;
  esac
done < "$1"
flush_break
cat "$output" > "$1"
cat "$dir/owner" > "$dir/native-reviewed"
)TOPO");
  return script;
}();
const QByteArray topologyMessageEditor = [] {
  auto script = messageEditor;
  script.replace("case \"$action\" in pick|reword|edit|squash|fixup|drop) last=$id;; esac",
      "case \"$action\" in pick|reword|edit|squash|fixup|drop) last=$id;; merge) case \"$id\" in -C|-c) last=${rest%% *};; esac;; esac");
  return script;
}();
QString quote(const QString &text) { auto value = text; value.replace('\'', "'\\''"); return '\'' + value + '\''; }
QProcessEnvironment environment() {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_NO_LAZY_FETCH", "1"); env.insert("GIT_MERGE_AUTOEDIT", "no");
  return env;
}
QString run(const QString &root, const QStringList &args, QByteArray &out,
            int *code = nullptr, const QString &editorDir = {}, const QByteArray &input = {},
            const QString &alternateIndex = {}) {
  QProcess process;
  auto env = environment();
  env.insert("GIT_EDITOR", editorDir.isEmpty() ? QString("true") : quote(QDir(editorDir).filePath("message-editor")));
  if (!editorDir.isEmpty()) env.insert("GIT_SEQUENCE_EDITOR", quote(QDir(editorDir).filePath("sequence-editor")));
  if (!alternateIndex.isEmpty()) env.insert("GIT_INDEX_FILE", alternateIndex);
  process.setProcessEnvironment(env); process.setWorkingDirectory(root);
  process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
  process.setChildProcessModifier([] { if (::setsid() == -1) ::_exit(127); });
#endif
  process.start("git", QStringList{"--no-pager", "-c", "color.ui=false", "-c", "log.showSignature=false"} + args);
  if (!process.waitForStarted(10000)) return process.errorString();
  const auto processId = process.processId();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(180000)) {
#ifdef Q_OS_UNIX
    ::kill(-pid_t(processId), SIGKILL);
#endif
    process.kill(); process.waitForFinished();
    out = process.readAll(); return QObject::tr("Git timed out. Inspect the native rebase state before continuing.");
  }
  out = process.readAll();
  if (code) *code = process.exitCode();
  if (process.exitStatus() != QProcess::NormalExit || (!code && process.exitCode()))
    return out.trimmed().isEmpty() ? QObject::tr("Git exited unsuccessfully.") : QString::fromUtf8(out).trimmed();
  return {};
}
QString read(const QString &path, QByteArray &bytes) {
  if (QFileInfo(path).isSymLink()) return QObject::tr("Interactive rebase state must use regular private files.");
  QFile file(path); if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll(); return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString write(const QString &path, const QByteArray &bytes, bool executable = false) {
  AtomicSaveFile file(path); file.setDirectWriteFallback(false);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
  auto permissions = QFile::Permissions(QFile::ReadOwner | QFile::WriteOwner);
  if (executable) permissions |= QFile::ExeOwner;
  if (!QFile::setPermissions(path, permissions))
    return QObject::tr("Could not protect private rebase files.");
  return {};
}
QString location(const QString &root, QString &gitdir) {
  QByteArray out; auto error = run(root, {"rev-parse", "--absolute-git-dir"}, out);
  if (!error.isEmpty()) return error;
  gitdir = QString::fromUtf8(out).trimmed();
  error = run(root, {"rev-parse", "--is-bare-repository"}, out);
  if (error.isEmpty() && out.trimmed() != "false") error = QObject::tr("Interactive rebase requires a working tree.");
  return error;
}
QString protectFlags(const QString &root, QByteArray *inventory = nullptr) {
  QByteArray out; auto error = run(root, {"ls-files", "-v", "-z"}, out);
  if (!error.isEmpty()) return error;
  if (inventory) *inventory = out;
  for (const auto &record : out.split('\0'))
    if (!record.isEmpty() && (record[0] == 'S' || (record[0] >= 'a' && record[0] <= 'z')))
      return QObject::tr("Temporarily clear Assume Unchanged and Skip Worktree flags before rewriting history; their hidden working bytes cannot be checked safely.");
  return {};
}
QString available(const QString &root, const QString &gitdir, bool allowDirty = false) {
  for (const auto marker : {"rebase-merge", "rebase-apply", "MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "BISECT_START", "sequencer", "gitflow/state/merge.json", "git-manager-native-replay.json", "git-manager-historical-changes.json"})
    if (QFileInfo::exists(QDir(gitdir).filePath(marker))) return QObject::tr("Finish or abort the pending Git operation first.");
  QByteArray out;
  auto error = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=no", "--ignore-submodules=none"}, out);
  if (error.isEmpty() && !allowDirty && !out.isEmpty()) error = QObject::tr("Commit or stash tracked working changes and staging before rebasing.");
  if (error.isEmpty()) error = protectFlags(root);
  return error;
}
QString privateDir(const QString &gitdir) { return QDir(gitdir).filePath("git-manager/interactive-rebase"); }
QString changesPath(const QString &gitdir) { return QDir(gitdir).filePath("git-manager/reword-changes.json"); }
QString changesAnchor(const QString &root, const QJsonObject &saved, bool required) {
  const auto ref = saved.value("anchor").toString(), id = saved.value("stash").toString();
  if (!QRegularExpression("\\Arefs/git-manager/reword-stash/[0-9a-f-]{36}\\z").match(ref).hasMatch())
    return QObject::tr("The saved changes recovery anchor is invalid. Recovery files were retained.");
  QByteArray out; int code = -1;
  auto error = run(root, {"symbolic-ref", "-q", ref}, out, &code); if (!error.isEmpty()) return error;
  if (!code) return QObject::tr("The saved changes recovery anchor became symbolic. It was retained for inspection.");
  error = run(root, {"rev-parse", "--verify", "--quiet", ref}, out, &code); if (!error.isEmpty()) return error;
  if (code) return required ? QObject::tr("The saved changes recovery anchor is missing. Inspect the retained stash before restoring.") : QString();
  if (QString::fromLatin1(out).trimmed() != id) return QObject::tr("The saved changes recovery anchor changed. It and the recovery files were retained.");
  return {};
}
QString releaseChanges(const QString &root, const QString &gitdir, const QJsonObject &saved) {
  auto error = changesAnchor(root, saved, false); if (!error.isEmpty()) return error;
  const auto id = saved.value("stash").toString();
  QByteArray out;
  error = run(root, {"stash", "list", "--format=%H"}, out); if (!error.isEmpty()) return error;
  // A user may have dropped the list entry during the native rebase. Keep the
  // recovery commit reachable from Stashes before releasing its private ref.
  if (!out.split('\n').contains(id.toLatin1())) {
    error = run(root, {"stash", "store", "-m", QObject::tr("Git Manager: retained changes before editing commit message"), id}, out);
    if (!error.isEmpty()) return error;
  }
  error = run(root, {"update-ref", "--no-deref", "-d", saved.value("anchor").toString(), id}, out);
  if (!error.isEmpty()) return error;
  if (!QFile::remove(changesPath(gitdir))) return QObject::tr("The stash was retained, but its recovery marker could not be removed.");
  return {};
}
bool hexId(const QString &id) {
  static const QRegularExpression pattern("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z"); return pattern.match(id).hasMatch();
}
QString protectUntracked(const QString &root, const QStringList &trees, const QStringList &commits,
                       QByteArray *inventory = nullptr, const QSet<QByteArray> &ownedPaths = {}) {
  QByteArray ignored, out;
  auto error = run(root, {"ls-files", "--others", "-z"}, ignored);
  if (!error.isEmpty()) return error;
  if (inventory) *inventory = ignored;
  if (ignored.isEmpty()) return {};
  QSet<QByteArray> paths;
  auto collect = [&](const QByteArray &bytes) { for (const auto &path : bytes.split('\0')) if (!path.isEmpty()) paths.insert(path); };
  error = run(root, {"ls-files", "--cached", "-z"}, out); if (!error.isEmpty()) return error; collect(out);
  for (const auto &id : QSet<QString>(trees.begin(), trees.end())) {
    if (id.isEmpty()) continue;
    error = run(root, {"ls-tree", "-r", "--name-only", "-z", id}, out); if (!error.isEmpty()) return error; collect(out);
  }
  QByteArray input;
  for (const auto &id : QSet<QString>(commits.begin(), commits.end())) if (!id.isEmpty()) input += id.toLatin1() + '\n';
  if (!input.isEmpty()) {
    error = run(root, {"diff-tree", "--stdin", "--root", "-m", "--no-commit-id", "--no-renames", "--name-only", "-r", "-z"}, out, nullptr, {}, input);
    if (!error.isEmpty()) return error;
    collect(out);
  }
  QSet<QByteArray> directories;
  for (auto path : paths) while (path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); directories.insert(path); }
  for (auto path : ignored.split('\0')) {
    if (path.isEmpty()) continue;
    while (path.endsWith('/')) path.chop(1);
    const auto original = path;
    if (ownedPaths.contains(original)) continue;
    bool collision = paths.contains(path) || directories.contains(path);
    while (!collision && path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); collision = paths.contains(path); }
    if (collision) return QObject::tr("Untracked or ignored path '%1' may be overwritten by this rebase. Move or back it up outside the repository before proceeding; no Git changes were made.").arg(QString::fromUtf8(original));
  }
  return {};
}
QString validateHelpers(const QString &dir) {
  QByteArray bytes;
  auto error = read(QDir(dir).filePath("sequence-editor"), bytes);
  if (error.isEmpty() && bytes != sequenceEditor && bytes != topologySequenceEditor) error = QObject::tr("The private sequence editor changed. Use native Git to inspect or abort this rebase.");
  if (error.isEmpty()) error = read(QDir(dir).filePath("message-editor"), bytes);
  if (error.isEmpty() && bytes != messageEditor && bytes != topologyMessageEditor) error = QObject::tr("The private message editor changed. Use native Git to inspect or abort this rebase.");
  return error;
}
QJsonObject stored(const QString &path) {
  QByteArray bytes; return read(path, bytes).isEmpty() ? QJsonDocument::fromJson(bytes).object() : QJsonObject();
}
QJsonObject planned(const QString &gitdir, const QString &id) {
  for (const auto &entry : stored(QDir(privateDir(gitdir)).filePath("manifest")).value("entries").toArray())
    if (entry.toObject().value("id").toString() == id) return entry.toObject();
  return {};
}
QSet<QByteArray> splitPaths(const QJsonObject &split) {
  QSet<QByteArray> result;
  for (const auto &path : split.value("paths").toArray()) result.insert(QByteArray::fromBase64(path.toString().toLatin1()));
  return result;
}
QString treeEntries(const QString &root, const QString &tree, QHash<QByteArray, QByteArray> &entries) {
  if (tree.isEmpty()) return {};
  QByteArray out; auto error = run(root, {"ls-tree", "-r", "-z", tree}, out); if (!error.isEmpty()) return error;
  for (const auto &record : out.split('\0')) {
    const int tab = record.indexOf('\t'); if (tab < 0) continue;
    entries.insert(record.mid(tab + 1), record.left(tab));
  }
  return {};
}
QString authorError(const QJsonObject &entry) {
  const auto name = entry.value("authorName").toString(), email = entry.value("authorEmail").toString();
  static const QRegularExpression invalid("[\\x00-\\x1f\\x7f<>]");
  if (name.trimmed().isEmpty() || email.trimmed().isEmpty() || name.contains(invalid) || email.contains(invalid) || email.contains(QRegularExpression("\\s")))
    return QObject::tr("Enter an author name and email without control characters or angle brackets.");
  if (!QDateTime::fromString(entry.value("authorDate").toString(), Qt::ISODate).isValid())
    return QObject::tr("Use an ISO 8601 author date, including its time-zone offset.");
  return {};
}
QString createCommit(const QString &root, const QJsonObject &entry, const QString &message, bool amend, bool allowEmpty = false) {
  auto error = authorError(entry); if (!error.isEmpty()) return error;
  if (message.trimmed().isEmpty() || message.contains(QChar::Null)) return QObject::tr("Enter a non-empty commit message.");
  QTemporaryFile file; const auto bytes = message.toUtf8();
  if (!file.open() || file.write(bytes) != bytes.size() || !file.flush()) return QObject::tr("Could not prepare the commit message.");
  QStringList args{"commit", "--file", file.fileName(), "--author", entry.value("authorName").toString() + " <" + entry.value("authorEmail").toString() + ">",
      "--date", entry.value("authorDate").toString()};
  if (amend) args << "--amend";
  if (allowEmpty) args << "--allow-empty";
  QByteArray out; return run(root, args, out);
}
QString finishCheckpoints(const QString &root, git::InteractiveRebaseResult &result);
QString cleanupPrivate(const QString &root, const QString &gitdir, const QString &owner);
QString validateSplitAnchor(const QString &root, const QString &gitdir, const QString &owner,
                            const QJsonObject &split, QByteArray *proof = nullptr);
QString splitAction(const QString &root, const git::InteractiveRebaseState &state,
                    git::InteractiveRebase::Action action, const QString &message,
                    git::InteractiveRebaseResult &result);
QString stepTodo(const QString &root, const git::InteractiveRebaseState &state);
QString finishStep(const QString &root, const git::InteractiveRebaseState &state);
QString rememberStep(const git::InteractiveRebaseState &state);
QString prepareMergePause(const git::InteractiveRebaseState &state);
QString prepareSplitAbort(const QString &root, const QJsonObject &split);
QByteArray todoCommand(const QByteArray &line) {
  auto value = line.simplified();
  if (value.isEmpty() || value.startsWith('#')) return {};
  const auto command = value.split(' ').first();
  const QHash<QByteArray, QByteArray> aliases{{"p", "pick"}, {"r", "reword"}, {"e", "edit"},
      {"s", "squash"}, {"f", "fixup"}, {"d", "drop"}, {"b", "break"}};
  if (aliases.contains(command)) value.replace(0, command.size(), aliases.value(command));
  return value;
}
QByteArray normalizedTodo(const QByteArray &bytes) {
  QByteArray result;
  for (const auto &line : bytes.split('\n')) { const auto command = todoCommand(line); if (!command.isEmpty()) result += command + '\n'; }
  return result;
}
QString stepSession(const QDir &dir, QByteArray &session) {
  QByteArray bytes, all;
  for (const auto name : {"orig-head", "onto", "head-name"}) {
    const auto error = read(dir.filePath(name), bytes); if (!error.isEmpty()) return error;
    all += name; all += '\0'; all += bytes; all += '\0';
  }
  session = QCryptographicHash::hash(all, QCryptographicHash::Sha256).toHex(); return {};
}
int stepBreak(const QList<QByteArray> &lines, const QByteArray &tail) {
  for (int index = 0; index < lines.size(); ++index)
    if (todoCommand(lines[index]) == "break" && normalizedTodo(lines.mid(index + 1).join('\n')) == tail) return index;
  return -1;
}
QString stepJournal(const QDir &dir, const QString &source, QByteArray &bytes, QString &baseline) {
  auto error = read(dir.filePath("rewritten-list"), bytes); if (!error.isEmpty()) return error;
  for (const auto &line : bytes.split('\n')) {
    if (line.isEmpty()) continue;
    const auto words = line.split(' ');
    if (words.size() != 2 || !hexId(QString::fromLatin1(words[0])) || !hexId(QString::fromLatin1(words[1])))
      return QObject::tr("The native rewritten-commit journal has an unsupported format. Inspect it with Git before continuing this Step.");
    if (words[0] == source.toLatin1()) {
      if (!baseline.isEmpty() && baseline != QString::fromLatin1(words[1])) return QObject::tr("The Step source has conflicting rewritten targets.");
      baseline = QString::fromLatin1(words[1]);
    }
  }
  return baseline.isEmpty() ? QObject::tr("The completed Step group is missing from Git's rewritten-commit journal.") : QString();
}
QString stepState(const QDir &dir, const QJsonObject &marker, bool &paused, QString &source, QString &baseline) {
  QByteArray session, done, todo;
  auto error = stepSession(dir, session); if (!error.isEmpty()) return error;
  const auto expected = QByteArray::fromBase64(marker.value("done").toString().toLatin1());
  const auto tail = QByteArray::fromBase64(marker.value("tail").toString().toLatin1());
  source = marker.value("source").toString();
  if (marker.value("session").toString().toLatin1() != session || !hexId(source) || !expected.endsWith("break\n"))
    return QObject::tr("The saved Step checkpoint does not match this native rebase. Abort remains available.");
  error = read(dir.filePath("done"), done); if (error.isEmpty()) error = read(dir.filePath("git-rebase-todo"), todo);
  if (!error.isEmpty()) return error;
  paused = normalizedTodo(done) == expected && normalizedTodo(todo) == tail;
  if (!paused) {
    if (!expected.startsWith(normalizedTodo(done)) || stepBreak(todo.split('\n'), tail) < 0)
      return QObject::tr("The reviewed native todo changed around the Step checkpoint. Inspect it with Git or Abort.");
    return {};
  }
  QByteArray journal; error = stepJournal(dir, source, journal, baseline); if (!error.isEmpty()) return error;
  const auto saved = marker.value("baseline").toString();
  const auto replacement = marker.value("replacement").toString();
  if ((!replacement.isEmpty() && !hexId(replacement)) || (!saved.isEmpty() && saved != baseline && replacement != baseline))
    return QObject::tr("The native Step group mapping changed. Inspect Git's journal before continuing.");
  if (!saved.isEmpty()) baseline = saved;
  return {};
}
std::unique_ptr<QLockFile> lock(const QString &root, QString &error) {
  QByteArray out; error = run(root, {"rev-parse", "--git-common-dir"}, out);
  if (!error.isEmpty()) return {};
  auto result = std::make_unique<QLockFile>(QDir(QDir(root).absoluteFilePath(QString::fromUtf8(out).trimmed())).filePath("git-manager-interactive-rebase.lock"));
  if (!result->tryLock()) { error = QObject::tr("Another Git Manager operation is using interactive rebase."); return {}; }
  return result;
}
}

bool git::InteractiveRebase::isActive(const QString &workdir) {
  QString gitdir = QDir(workdir).filePath(".git");
  if (QFileInfo(gitdir).isFile()) {
    QFile file(gitdir); if (!file.open(QIODevice::ReadOnly)) return false;
    const auto line = file.readLine().trimmed(); if (!line.startsWith("gitdir: ")) return false;
    gitdir = QDir(workdir).absoluteFilePath(QString::fromUtf8(line.mid(8)));
  }
  return QFileInfo::exists(QDir(gitdir).filePath("rebase-merge/interactive"));
}

git::InteractiveRebaseResult git::InteractiveRebase::status(const QString &root) {
  InteractiveRebaseResult result; auto &state = result.state; state.workdir = root;
  result.error = location(root, state.gitdir); if (!result.ok()) return result;
  if (QFileInfo::exists(changesPath(state.gitdir))) {
    QByteArray saved; result.error = read(changesPath(state.gitdir), saved); if (!result.ok()) return result;
    state.savedChanges = QJsonDocument::fromJson(saved).object().value("stash").toString();
    if (!hexId(state.savedChanges)) state.savedChanges = "incomplete";
  }
  state.active = QFileInfo::exists(QDir(state.gitdir).filePath("rebase-merge/interactive"));
  QByteArray out;
  if (!state.active) return result;
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  QByteArray fingerprint;
  QString preparedSplit;
  for (const auto name : {"head-name", "orig-head", "onto", "git-rebase-todo", "done", "stopped-sha", "amend", "git-manager-owner", "git-manager-split", "git-manager-step", "rewritten-list"}) {
    QByteArray bytes;
    if (QFileInfo::exists(dir.filePath(name))) { result.error = read(dir.filePath(name), bytes); if (!result.ok()) return result; }
    fingerprint += name; fingerprint += '\0'; fingerprint += bytes; fingerprint += '\0';
    if (QString(name) == "head-name") state.branch = QString::fromUtf8(bytes).trimmed();
    if (QString(name) == "amend") state.editPaused = !bytes.isEmpty();
    if (QString(name) == "stopped-sha") state.sourceId = QString::fromLatin1(bytes).trimmed();
    if (QString(name) == "git-manager-split") preparedSplit = QString::fromLatin1(bytes).trimmed();
  }
  QJsonObject manifest;
  QString ownerNonce;
  if (QFileInfo::exists(dir.filePath("git-manager-owner"))) {
    QByteArray owner, bytes;
    auto error = read(dir.filePath("git-manager-owner"), owner);
    ownerNonce = QString::fromLatin1(owner).trimmed();
    state.ownerNonce = ownerNonce;
    if (error.isEmpty()) error = read(QDir(privateDir(state.gitdir)).filePath("manifest"), bytes);
    manifest = QJsonDocument::fromJson(bytes).object();
    if (!error.isEmpty() || owner.trimmed() != manifest.value("owner").toString().toLatin1())
      state.planWarning = QObject::tr("The saved plan is unavailable or belongs to another rebase. Abort remains available; inspect the private files before continuing.");
    state.owned = true; fingerprint += bytes + error.toUtf8();
    if (manifest.value("nativeReviewedRequired").toBool()) {
      QByteArray reviewed;
      if (!read(QDir(privateDir(state.gitdir)).filePath("native-reviewed"), reviewed).isEmpty() || reviewed.trimmed() != owner.trimmed())
        state.planWarning = QObject::tr("Git's native replay graph was not successfully reviewed. Abort this rebase and adjust the plan; continuing the unreviewed graph is blocked.");
      fingerprint += reviewed;
    }
  }
  if (QFileInfo::exists(dir.filePath("git-manager-step"))) {
    QString source, baseline;
    const auto error = stepState(dir, stored(dir.filePath("git-manager-step")), state.stepPaused, source, baseline);
    if (!error.isEmpty()) state.planWarning = error;
    if (state.stepPaused && error.isEmpty()) { state.sourceId = source; state.editPaused = true; }
  } else if (state.owned && state.planWarning.isEmpty()) {
    QByteArray doneBytes;
    if (QFileInfo::exists(dir.filePath("done"))) { result.error = read(dir.filePath("done"), doneBytes); if (!result.ok()) return result; }
    const auto done = normalizedTodo(doneBytes).trimmed().split('\n');
    if (done.size() >= 2 && done.last() == "break") {
      int groupStart = done.size() - 2;
      QString groupSource;
      while (groupStart >= 0) {
        const auto words = done[groupStart].split(' ');
        if (words.size() < 2 || (words[0] != "squash" && words[0] != "fixup")) break;
        if (groupSource.isEmpty()) groupSource = QString::fromLatin1(words[1]);
        --groupStart;
      }
      const auto merge = groupStart >= 0 ? done[groupStart].split(' ') : QList<QByteArray>();
      if (merge.size() >= 4 && merge[0] == "merge" && (merge[1] == "-C" || merge[1] == "-c")) {
        const auto source = QString::fromLatin1(merge[2]);
        const auto entry = planned(state.gitdir, source);
        if (entry.value("merge").toBool() && entry.value("action").toString() == "edit") {
          state.mergePaused = true; state.editPaused = true; state.sourceId = groupSource.isEmpty() ? source : groupSource;
        }
      }
    }
  }
  const auto entry = state.owned ? planned(state.gitdir, state.sourceId) : QJsonObject();
  state.pauseKind = entry.value("action").toString();
  if (state.pauseKind != "author" && state.pauseKind != "split") state.pauseKind = state.editPaused ? "edit" : QString();
  if (state.stepPaused) state.pauseKind = "step";
  QJsonObject split;
  const auto splitPath = QDir(privateDir(state.gitdir)).filePath("split");
  if (state.owned && QFileInfo::exists(splitPath)) {
    QByteArray bytes; const auto error = read(splitPath, bytes);
    split = QJsonDocument::fromJson(bytes).object(); fingerprint += bytes + error.toUtf8();
    if (!error.isEmpty() || split.value("owner").toString() != ownerNonce) {
      state.planWarning = QObject::tr("The saved Split checkpoint is invalid. Abort or inspect the private recovery files."); split = {};
    }
    if (split.value("source").toString() != state.sourceId) split = {};
  }
  QString anchorWarning;
  if (!split.isEmpty()) {
    QByteArray proof;
    anchorWarning = validateSplitAnchor(root, state.gitdir, ownerNonce, split, &proof);
    fingerprint += proof + anchorWarning.toUtf8();
    if (!anchorWarning.isEmpty()) state.planWarning = anchorWarning;
  }
  QByteArray headBytes; result.error = read(QDir(state.gitdir).filePath("HEAD"), headBytes); if (!result.ok()) return result;
  const bool unbornSplit = state.owned && !ownerNonce.isEmpty() && headBytes.trimmed() == "ref: refs/git-manager/rebase-split-" + ownerNonce.toLatin1();
  int headCode = -1;
  result.error = run(root, {"rev-parse", "--verify", "--quiet", "HEAD"}, out, &headCode); if (!result.ok()) return result;
  if (headCode && !(headCode == 1 && unbornSplit)) { result.error = QObject::tr("The paused rebase HEAD could not be read."); return result; }
  state.head = headCode ? QString() : QString::fromLatin1(out).trimmed(); fingerprint += out;
  fingerprint += headBytes;
  state.fingerprint = QCryptographicHash::hash(fingerprint, QCryptographicHash::Sha256);
  result.error = run(root, {"ls-files", "-u", "-z"}, out); if (!result.ok()) return result;
  state.conflicts = !out.isEmpty();
  int stagedCode = -1;
  QStringList diff{"diff", "--cached", "--quiet"}; if (!state.head.isEmpty()) diff << "HEAD"; diff << "--";
  result.error = run(root, diff, out, &stagedCode);
  if (!result.ok() || stagedCode > 1) { if (result.ok()) result.error = QString::fromUtf8(out); return result; }
  state.canEditMessage = !state.conflicts && !state.editPaused && stagedCode == 1;
  if (!state.head.isEmpty()) { result.error = run(root, {"show", "--no-patch", "--format=%B", "HEAD"}, out); if (!result.ok()) return result; state.message = QString::fromUtf8(out); }
  if (state.pauseKind == "author") state.message = entry.value("message").toString();
  if (!split.isEmpty()) {
    state.splitActive = true; state.editPaused = false; state.pauseKind = "split";
    state.message = split.value("message").toString();
    if (!anchorWarning.isEmpty()) {
      state.canEditMessage = false; state.splitMissing = true;
    } else {
      QHash<QByteArray, QByteArray> current, target;
      result.error = treeEntries(root, state.head, current);
      if (result.ok()) result.error = treeEntries(root, split.value("tree").toString(), target);
      if (!result.ok()) return result;
      bool complete = true; const auto paths = splitPaths(split);
      for (const auto &path : paths) if (current.value(path) != target.value(path)) complete = false;
      int pieces = 0;
      if (!state.head.isEmpty()) {
        const auto base = split.value("base").toString();
        if (!base.isEmpty()) {
          int ancestor = -1; result.error = run(root, {"merge-base", "--is-ancestor", base, state.head}, out, &ancestor);
          if (!result.ok() || ancestor) { state.planWarning = QObject::tr("Split HEAD no longer descends from its saved base. Inspect history or Abort."); }
        }
        result.error = run(root, {"rev-list", "--count", base.isEmpty() ? state.head : base + ".." + state.head}, out); if (!result.ok()) return result;
        pieces = out.trimmed().toInt();
      }
      state.canEditMessage = !state.conflicts && (stagedCode == 1 || (!pieces && paths.isEmpty()));
      state.splitMissing = !state.canEditMessage && !complete;
    }
  }
  if (unbornSplit && split.isEmpty()) {
    state.splitActive = true; state.editPaused = false; state.canEditMessage = false;
    state.planWarning = QObject::tr("The unborn Split checkpoint is unavailable. Abort after protecting any untracked draft files.");
  }
  if (preparedSplit == state.sourceId && !preparedSplit.isEmpty() && split.isEmpty()) {
    state.splitActive = true; state.editPaused = false; state.canEditMessage = false;
    state.planWarning = QObject::tr("The prepared Split checkpoint is missing. Abort after protecting untracked drafts, or restore the private recovery file.");
  }
  auto count = [&](const QString &name) {
    QByteArray bytes; if (!read(dir.filePath(name), bytes).isEmpty()) return 0;
    int count = 0; for (const auto &line : bytes.split('\n')) if (!line.trimmed().isEmpty() && !line.startsWith('#')) ++count;
    return count;
  };
  state.done = count("done"); state.total = state.done + count("git-rebase-todo");
  state.description = state.conflicts ? QObject::tr("Resolve and stage conflicts, then Continue; Skip discards the current commit.")
      : state.editPaused ? QObject::tr("Stopped for editing. Amend the current commit as needed, then Continue.")
                         : QObject::tr("Native interactive rebase is paused. Review Git output, then Continue, Skip or Abort.");
  if (state.stepPaused) state.description = QObject::tr("Step completed the next reviewed commit or Squash/Fixup group. Amend it as needed, Step to the next group, or Continue the remaining plan.");
  if (state.splitActive) state.description = state.canEditMessage
      ? QObject::tr("Split: unstage or stage the desired first/next piece, then Continue to commit that piece. This remains paused until a final Continue.")
      : state.splitMissing ? QObject::tr("Split pieces do not contain all original changes. Stage another piece, Continue Anyway after discarding drafts, or Put Changes Into Index.")
                           : QObject::tr("Split pieces cover the original changes. Continue once more to resume the native rebase.");
  else if (state.pauseKind == "author") state.description += '\n' + QObject::tr("The planned author is applied before replay continues.");
  if (!state.planWarning.isEmpty()) state.description += '\n' + state.planWarning;
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::inspect(const QString &root, const QString &oldest, bool allowDirty,
    const QString &onto, const QString &base) {
  InteractiveRebaseResult result; auto &plan = result.plan; plan.workdir = root;
  result.error = location(root, plan.gitdir); if (!result.ok()) return result;
  result.error = available(root, plan.gitdir, allowDirty); if (!result.ok()) return result;
  QByteArray out;
  result.error = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--ignore-submodules=none"}, out);
  if (!result.ok()) return result;
  plan.dirty = !out.isEmpty();
  result.error = run(root, {"symbolic-ref", "-q", "HEAD"}, out);
  if (!result.ok()) { result.error = QObject::tr("Check out a local branch before rewriting history."); return result; }
  plan.branch = QString::fromUtf8(out).trimmed();
  result.error = run(root, {"rev-parse", "--verify", "HEAD"}, out); if (!result.ok()) return result;
  plan.head = QString::fromLatin1(out).trimmed();
  if (!hexId(oldest)) { result.error = QObject::tr("Choose a full commit ID from this repository's history."); return result; }
  plan.oldest = oldest;
  int code = -1;
  result.error = run(root, {"merge-base", "--is-ancestor", oldest, plan.head}, out, &code);
  if (!result.ok() || code) { result.error = QObject::tr("The selected commit is not an ancestor of the current branch."); return result; }
  result.error = run(root, {"cat-file", "commit", oldest}, out); if (!result.ok()) return result;
  QStringList parents;
  for (const auto &line : out.left(out.indexOf("\n\n")).split('\n')) if (line.startsWith("parent ")) parents << QString::fromLatin1(line.mid(7));
  plan.root = parents.isEmpty();
  if (!plan.root) {
    plan.base = parents.first();
    result.error = run(root, {"cat-file", "-e", plan.base + "^{commit}"}, out);
    if (!result.ok()) { result.error = QObject::tr("The selected commit's parent is missing from local history. Fetch More before rewriting from this shallow boundary."); return result; }
  }
  auto resolveTarget = [&](const QString &expression, QString &id) {
    if (expression.isEmpty() || expression.contains(QChar::Null) || expression.startsWith('-'))
      return QObject::tr("Choose a branch, tag or commit as the rebase target.");
    auto error = run(root, {"rev-parse", "--verify", "--end-of-options", expression + "^{commit}"}, out);
    if (error.isEmpty()) id = QString::fromLatin1(out).trimmed();
    return error;
  };
  if (!base.isEmpty()) {
    plan.rangeBaseRef = base;
    result.error = resolveTarget(base, plan.base); if (!result.ok()) return result;
    result.error = run(root, {"merge-base", "--is-ancestor", plan.base, plan.head}, out, &code);
    if (!result.ok() || code) { result.error = QObject::tr("The exclusive replay base must be an ancestor of the current branch."); return result; }
    plan.root = false;
  }
  if (!onto.isEmpty()) {
    plan.ontoRef = onto;
    result.error = resolveTarget(onto, plan.onto); if (!result.ok()) return result;
  }
  const auto range = plan.root ? plan.head : plan.base + ".." + plan.head;
  result.error = run(root, {"rev-list", "--count", range}, out); if (!result.ok()) return result;
  if (out.trimmed().toLongLong() > 500) { result.error = QObject::tr("This range exceeds 500 commits. Select a closer starting commit; no history has been changed."); return result; }
  result.error = run(root, {"rev-list", "--merges", range}, out); if (!result.ok()) return result;
  plan.containsMerges = !out.trimmed().isEmpty();
  result.error = run(root, {"rev-list", "--reverse", "--topo-order", range}, out); if (!result.ok()) return result;
  for (const auto &id : out.trimmed().split('\n')) {
    if (id.isEmpty()) continue;
    InteractiveRebaseEntry entry; entry.id = QString::fromLatin1(id);
    QByteArray raw;
    result.error = run(root, {"cat-file", "commit", entry.id}, raw); if (!result.ok()) return result;
    for (const auto &line : raw.left(raw.indexOf("\n\n")).split('\n'))
      if (line.startsWith("parent ")) entry.parents << QString::fromLatin1(line.mid(7));
    entry.merge = entry.parents.size() > 1;
    plan.containsMerges |= entry.merge;
    for (const auto &parent : entry.parents) {
      result.error = run(root, {"cat-file", "-e", parent + "^{commit}"}, raw);
      if (!result.ok()) { result.error = QObject::tr("A replay parent is missing from local history. Fetch More before rewriting this shallow range."); return result; }
    }
    result.error = run(root, {"show", "--no-patch", "--format=%an%x00%ae%x00%aI%x00%B", "--encoding=UTF-8", entry.id}, out); if (!result.ok()) return result;
    const auto fields = out.split('\0');
    if (fields.size() != 4) { result.error = QObject::tr("Commit metadata contains unsupported null characters."); return result; }
    entry.authorName = QString::fromUtf8(fields[0]); entry.authorEmail = QString::fromUtf8(fields[1]); entry.authorDate = QString::fromUtf8(fields[2]);
    entry.message = QString::fromUtf8(fields[3]); plan.entries << entry;
    if (!plan.published) {
      result.error = run(root, {"for-each-ref", "--format=%(refname)", "--contains=" + entry.id, "refs/remotes/"}, out); if (!result.ok()) return result;
      plan.published = !out.trimmed().isEmpty();
    }
  }
  if (plan.entries.isEmpty()) result.error = QObject::tr("The selected range contains no commits to replay.");
  if (result.ok() && !allowDirty) {
    QStringList commits; for (const auto &entry : plan.entries) commits << entry.id;
    result.error = protectUntracked(root, {plan.base, plan.head, plan.onto}, commits);
  }
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::keepSavedStash(const QString &root) {
  auto result = status(root);
  if (!result.ok() || result.state.savedChanges.isEmpty()) return result;
  if (result.state.active) { result.error = QObject::tr("Finish or abort the rebase before releasing its saved changes."); return result; }
  QByteArray bytes; result.error = read(changesPath(result.state.gitdir), bytes); if (!result.ok()) return result;
  result.error = releaseChanges(root, result.state.gitdir, QJsonDocument::fromJson(bytes).object());
  if (result.ok()) result.state.savedChanges.clear();
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::restoreChanges(const QString &root) {
  auto result = status(root);
  if (!result.ok() || result.state.savedChanges.isEmpty()) return result;
  if (!hexId(result.state.savedChanges)) { result.error = QObject::tr("Saved changes recovery metadata is incomplete. Your stash is retained in Stashes; inspect it before retrying."); return result; }
  if (result.state.active) { result.error = QObject::tr("Finish or abort the rebase before restoring saved changes."); return result; }
  result.error = available(root, result.state.gitdir); if (!result.ok()) return result;
  QByteArray bytes, branch, dirty;
  result.error = read(changesPath(result.state.gitdir), bytes); if (!result.ok()) return result;
  auto saved = QJsonDocument::fromJson(bytes).object();
  result.error = changesAnchor(root, saved, true); if (!result.ok()) return result;
  if (saved.value("restoreAttempted").toBool()) {
    result.error = QObject::tr("A previous restore failed or was interrupted. The exact stash is retained in Stashes. Review the workspace and apply it manually with staging; it will not be applied twice automatically."); return result;
  }
  result.error = run(root, {"symbolic-ref", "-q", "HEAD"}, branch); if (!result.ok()) return result;
  if (QString::fromUtf8(branch).trimmed() != saved.value("branch").toString()) {
    result.error = QObject::tr("Return to the original branch before restoring saved changes. The stash is retained."); return result;
  }
  result.error = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=all"}, dirty); if (!result.ok()) return result;
  if (!dirty.isEmpty()) { result.error = QObject::tr("The workspace has changes. Resolve or save them before restoring the retained stash."); return result; }
  saved["restoreAttempted"] = true;
  result.error = write(changesPath(result.state.gitdir), QJsonDocument(saved).toJson()); if (!result.ok()) return result;
  const auto restored = SelectiveStash::apply(root, result.state.savedChanges.toLatin1());
  result.changed = restored.changed; result.error = restored.error;
  if (result.ok()) {
    result.error = releaseChanges(root, result.state.gitdir, saved);
    if (result.ok()) result.state.savedChanges.clear();
  }
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::startWithStash(const InteractiveRebasePlan &snapshot,
    const QList<InteractiveRebaseEntry> &entries, bool flatten, bool published) {
  auto result = inspect(snapshot.workdir, snapshot.oldest, true, snapshot.ontoRef, snapshot.rangeBaseRef);
  if (!result.ok()) return result;
  if (result.plan.head != snapshot.head || result.plan.branch != snapshot.branch || result.plan.base != snapshot.base || result.plan.gitdir != snapshot.gitdir ||
      result.plan.onto != (snapshot.ontoRef.isEmpty() ? QString() : snapshot.onto) || (result.plan.published && !published)) {
    result.error = QObject::tr("History changed or requires confirmation. Review the plan again before saving changes."); return result;
  }
  if (QFileInfo::exists(changesPath(snapshot.gitdir))) { result.error = QObject::tr("Restore the previous saved changes first. Their stash is retained."); return result; }
  const auto changes = SelectiveStash::inspectAll(snapshot.workdir);
  if (!changes.ok()) { result.error = changes.error; return result; }
  QJsonObject saved{{"branch", snapshot.branch}, {"head", snapshot.head},
      {"anchor", "refs/git-manager/reword-stash/" + QUuid::createUuid().toString(QUuid::WithoutBraces)}};
  QDir().mkpath(QFileInfo(changesPath(snapshot.gitdir)).absolutePath());
  result.error = write(changesPath(snapshot.gitdir), QJsonDocument(saved).toJson()); if (!result.ok()) return result;
  const auto stash = SelectiveStash::save(changes.snapshot, QObject::tr("Git Manager: changes before editing commit message"));
  if (stash.stashId.isEmpty()) {
    QFile::remove(changesPath(snapshot.gitdir)); result.error = stash.error;
    if (result.error.isEmpty()) result.error = QObject::tr("No changes were saved. Review the workspace and retry.");
    return result;
  }
  saved["stash"] = QString::fromLatin1(stash.stashId);
  result.error = write(changesPath(snapshot.gitdir), QJsonDocument(saved).toJson());
  if (result.ok()) {
    QByteArray out;
    result.error = run(snapshot.workdir, {"update-ref", "--no-deref", saved.value("anchor").toString(),
        QString::fromLatin1(stash.stashId), QString(stash.stashId.size(), QChar('0'))}, out);
  }
  if (!result.ok() || !stash.ok()) {
    result.changed = stash.changed;
    result.error += '\n' + stash.error + QObject::tr("\nSaved stash: %1. It remains available in Stashes.").arg(QString::fromLatin1(stash.stashId)); return result;
  }
  result = start(snapshot, entries, flatten, published);
  result.changed = true;
  if (!result.state.active) {
    auto restored = restoreChanges(snapshot.workdir);
    if (!restored.ok()) result.error += (result.error.isEmpty() ? QString() : QString("\n")) + restored.error;
    result.state = restored.state;
  }
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::start(const InteractiveRebasePlan &snapshot,
    const QList<InteractiveRebaseEntry> &entries, bool acceptFlatten, bool acceptPublished) {
  InteractiveRebaseResult result;
  auto operationLock = lock(snapshot.workdir, result.error); if (!result.ok()) return result;
  auto fresh = inspect(snapshot.workdir, snapshot.oldest, false, snapshot.ontoRef, snapshot.rangeBaseRef);
  if (!fresh.ok()) return fresh;
  const auto &plan = fresh.plan;
  if (plan.head != snapshot.head || plan.branch != snapshot.branch || plan.gitdir != snapshot.gitdir || plan.base != snapshot.base ||
      (!snapshot.ontoRef.isEmpty() && plan.onto != snapshot.onto)) {
    result.error = QObject::tr("HEAD or the selected range changed. Reload the plan before starting."); return result;
  }
  if (plan.published && !acceptPublished) {
    result.error = QObject::tr("Review and explicitly accept rewriting known published history before starting."); return result;
  }
  if (plan.containsMerges && !acceptFlatten) {
    if (entries.size() != plan.entries.size()) { result.error = QObject::tr("Keep every topology row in the merge-preserving plan."); return result; }
    for (int row = 0; row < entries.size(); ++row)
      if (entries[row].id != plan.entries[row].id) { result.error = QObject::tr("Merge-preserving replay keeps Git's branch order. Reordering rows requires an explicitly flattened plan."); return result; }
  }
  if (!snapshot.onto.isEmpty() && snapshot.ontoRef.isEmpty()) {
    QByteArray target;
    if (!hexId(snapshot.onto) || !snapshot.upstreamRef.startsWith("refs/remotes/")) {
      result.error = QObject::tr("The reviewed Pull target is invalid."); return result;
    }
    result.error = run(plan.workdir, {"config", "--local", "--null", "--list"}, target);
    if (!result.ok() || target != snapshot.pullConfig) {
      result.error = QObject::tr("Repository configuration changed. Fetch and review Pull again."); return result;
    }
    result.error = run(plan.workdir, {"rev-parse", "--symbolic-full-name", "@{upstream}"}, target);
    if (!result.ok() || QString::fromUtf8(target).trimmed() != snapshot.upstreamRef) {
      result.error = QObject::tr("The Pull upstream changed. Fetch and review again."); return result;
    }
    result.error = run(plan.workdir, {"rev-parse", "--verify", snapshot.upstreamRef}, target);
    if (!result.ok() || QString::fromLatin1(target).trimmed() != snapshot.onto) {
      result.error = QObject::tr("The Pull target changed. Fetch and review again."); return result;
    }
  }
  QHash<QString, QString> original;
  QHash<QString, InteractiveRebaseEntry> sourceEntries;
  for (const auto &entry : plan.entries) { original.insert(entry.id, entry.message); sourceEntries.insert(entry.id, entry); }
  QJsonArray storedEntries;
  QSet<QString> seen;
  QByteArray todo;
  QHash<QString, QByteArray> messages;
  bool previous = false;
  QList<QString> group;
  QByteArray squashMessage;
  auto finishGroup = [&] { if (!squashMessage.isEmpty()) for (const auto &id : group) messages[id] = squashMessage; group.clear(); squashMessage.clear(); };
  for (const auto &entry : entries) {
    if (!original.contains(entry.id) || seen.contains(entry.id) || !QStringList{"pick", "reword", "edit", "squash", "fixup", "drop", "author", "split"}.contains(entry.action) || entry.message.contains(QChar::Null)) {
      result.error = QObject::tr("The plan must contain each original commit exactly once and only supported actions."); return result;
    }
    seen.insert(entry.id);
    if ((entry.action == "squash" || entry.action == "fixup") && !previous) { result.error = QObject::tr("Squash and Fixup need an earlier retained commit."); return result; }
    auto action = entry.action;
    const auto source = sourceEntries.value(entry.id);
    if (source.merge) {
      if (acceptFlatten) {
        if (action != "pick" && action != "drop") { result.error = QObject::tr("A flattened plan omits merge commits. Keep this merge row unchanged or preserve merges to Modify or Reword it."); return result; }
        continue;
      }
      if (!QStringList{"pick", "reword", "edit"}.contains(action)) {
        result.error = QObject::tr("A merge supports Pick, Reword or Edit while preserving its parents. Squash an ordinary child into the merge instead; squashing a merge into its parent or splitting it would change the topology."); return result;
      }
    }
    QJsonObject storedEntry{{"id", entry.id}, {"action", action}, {"message", entry.message},
        {"merge", source.merge},
        {"authorName", entry.authorName.isEmpty() ? source.authorName : entry.authorName},
        {"authorEmail", entry.authorEmail.isEmpty() ? source.authorEmail : entry.authorEmail},
        {"authorDate", entry.authorDate.isEmpty() ? source.authorDate : entry.authorDate}};
    const bool authorChanged = storedEntry.value("authorName").toString() != source.authorName ||
        storedEntry.value("authorEmail").toString() != source.authorEmail || storedEntry.value("authorDate").toString() != source.authorDate;
    if (source.merge && authorChanged) { result.error = QObject::tr("Use Edit and amend the paused merge to change its author while retaining its parents."); return result; }
    if (authorChanged && (action == "pick" || action == "reword")) { action = "author"; storedEntry["action"] = action; }
    if (authorChanged && action != "author" && action != "split" && action != "drop") { result.error = QObject::tr("Use Author or Split to change planned authors."); return result; }
    if (action == "author" || action == "split") {
      result.error = authorError(storedEntry); if (!result.ok()) return result;
      if (entry.message.trimmed().isEmpty()) { result.error = QObject::tr("Enter a non-empty commit message."); return result; }
    }
    storedEntries << storedEntry;
    if ((action == "edit" || action == "fixup" || action == "drop") && entry.message != original.value(entry.id)) {
      result.error = QObject::tr("Use Pick, Reword or Squash to edit a planned message; Edit pauses for manual amendments."); return result;
    }
    if (action != "squash" && action != "fixup" && action != "drop") finishGroup();
    if (action == "pick" && entry.message != original.value(entry.id)) action = "reword";
    if (action == "reword" || (action == "squash" && entry.message != original.value(entry.id))) {
      if (entry.message.trimmed().isEmpty()) { result.error = QObject::tr("Commit messages must not be empty."); return result; }
      if (action == "reword") messages[entry.id] = entry.message.toUtf8(); else squashMessage = entry.message.toUtf8();
    }
    if (action == "squash" || action == "fixup") group << entry.id;
    if (action != "drop") previous = true;
    todo += (action == "author" || action == "split" ? QByteArray("edit") : action.toLatin1()) + ' ' + entry.id.toLatin1() + '\n';
  }
  finishGroup();
  if (seen.size() != original.size()) { result.error = QObject::tr("Keep every original row in the plan; use Drop to remove a commit."); return result; }
  QByteArray ignored;
  QStringList commits; for (const auto &entry : plan.entries) commits << entry.id;
  result.error = protectUntracked(plan.workdir, {plan.base, plan.head, snapshot.onto}, commits, &ignored);
  if (!result.ok()) return result;
  QByteArray flags;
  result.error = protectFlags(plan.workdir, &flags); if (!result.ok()) return result;
  const auto dir = privateDir(plan.gitdir);
  if (QFileInfo(dir).isSymLink() || QFileInfo(QFileInfo(dir).dir().path()).isSymLink()) { result.error = QObject::tr("The private rebase directory must not be a symbolic link."); return result; }
  if (QFileInfo::exists(dir)) {
    const auto previous = stored(QDir(dir).filePath("manifest"));
    if (previous.isEmpty() && !stored(QDir(dir).filePath("split")).value("anchor").toString().isEmpty()) {
      result.error = QObject::tr("The previous Split recovery manifest is damaged. Its checkpoint and anchor were retained for inspection."); return result;
    }
    if (!previous.value("splitAnchors").toArray().isEmpty()) {
      result.error = cleanupPrivate(plan.workdir, plan.gitdir, previous.value("owner").toString());
      if (!result.ok()) return result;
    } else if (!QDir(dir).removeRecursively()) { result.error = QObject::tr("Could not clear an old private rebase plan."); return result; }
  }
  if (!QDir().mkpath(dir) || !QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) { result.error = QObject::tr("Could not create the private rebase directory."); return result; }
  const auto owner = QUuid::createUuid().toString(QUuid::WithoutBraces);
  QJsonObject manifest{{"head", plan.head}, {"branch", plan.branch}, {"owner", owner}, {"entries", storedEntries}, {"nativeReviewedRequired", true}};
  QJsonObject hashes;
  auto save = [&](const QString &name, const QByteArray &bytes, bool executable = false) {
    if (!result.ok()) return;
    result.error = write(QDir(dir).filePath(name), bytes, executable);
    hashes[name] = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
  };
  save("sequence-editor", topologySequenceEditor, true); save("message-editor", topologyMessageEditor, true);
  if (plan.containsMerges && !acceptFlatten) save("preserve-merges", "1\n");
  save("todo", todo); save("head", plan.head.toLatin1() + '\n'); save("branch", plan.branch.toUtf8() + '\n');
  save("owner", owner.toLatin1() + '\n');
  if (!snapshot.onto.isEmpty() && snapshot.ontoRef.isEmpty()) {
    save("onto", snapshot.onto.toLatin1() + '\n');
    save("upstream-ref", snapshot.upstreamRef.toUtf8() + '\n');
    save("pull-config", snapshot.pullConfig);
  }
  if (!snapshot.ontoRef.isEmpty()) {
    save("generic-onto-ref", snapshot.ontoRef.toUtf8() + '\n');
    save("generic-onto", snapshot.onto.toLatin1() + '\n');
  }
  if (!snapshot.rangeBaseRef.isEmpty()) {
    save("generic-base-ref", snapshot.rangeBaseRef.toUtf8() + '\n');
    save("generic-base", snapshot.base.toLatin1() + '\n');
  }
  save("untracked", ignored); save("flags", flags);
  for (auto it = messages.begin(); it != messages.end(); ++it) save("message-" + it.key(), it.value());
  manifest["files"] = hashes;
  save("manifest", QJsonDocument(manifest).toJson(QJsonDocument::Compact));
  if (!result.ok()) return result;
  QStringList args{"-c", "rebase.updateRefs=false", "-c", "rebase.autoStash=false", "-c", "rebase.autoSquash=false",
      "rebase", "--interactive", "--no-autosquash", "--no-autostash", "--force-rebase"};
  if (plan.containsMerges && !acceptFlatten) args << "--rebase-merges" << "--reapply-cherry-picks" << "--empty=keep";
  if (!snapshot.onto.isEmpty()) args << "--onto" << snapshot.onto;
  if (plan.root) args << "--root"; else args << plan.base;
  QByteArray out; int code = -1;
  result.error = run(plan.workdir, args, out, &code, dir);
  result.output = QString::fromUtf8(out); result.changed = true;
  auto current = status(plan.workdir); result.state = current.state;
  if (result.error.isEmpty() && !current.ok()) result.error = current.error;
  if (result.error.isEmpty() && code && (!result.state.active || !result.state.planWarning.isEmpty())) result.error = result.output;
  if (result.ok()) result.error = finishCheckpoints(plan.workdir, result);
  if (!result.state.active && result.ok()) result.error = cleanupPrivate(plan.workdir, plan.gitdir, owner);
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::resume(const InteractiveRebaseState &snapshot, Action action, const QString &message) {
  InteractiveRebaseResult result;
  auto operationLock = lock(snapshot.workdir, result.error); if (!result.ok()) return result;
  auto fresh = status(snapshot.workdir); if (!fresh.ok()) return fresh;
  result.state = fresh.state;
  if (!fresh.state.active || fresh.state.fingerprint != snapshot.fingerprint || fresh.state.gitdir != snapshot.gitdir) {
    result.error = QObject::tr("The rebase state changed. Reload before continuing, skipping or aborting."); return result;
  }
  if (action < Continue || action > RestoreSplit) { result.error = QObject::tr("Choose a valid rebase action."); return result; }
  if (action != Abort && !fresh.state.planWarning.isEmpty()) { result.error = fresh.state.planWarning; return result; }
  if (action != Abort && fresh.state.mergePaused) {
    result.error = prepareMergePause(fresh.state); if (!result.ok()) return result;
    fresh = status(snapshot.workdir); if (!fresh.ok()) return fresh;
    result.state = fresh.state;
  }
  result.error = protectFlags(snapshot.workdir); if (!result.ok()) return result;
  if (action == Amend) {
    if (fresh.state.splitActive) { result.error = QObject::tr("Use Continue to create a Split piece rather than amending its base commit."); return result; }
    if (!fresh.state.editPaused || fresh.state.conflicts || message.contains(QChar::Null)) { result.error = QObject::tr("Amend is available only at a resolved Edit pause."); return result; }
    QStringList args{"commit", "--amend"};
    QTemporaryFile file;
    if (message.isEmpty()) args << "--no-edit";
    else {
      if (message.trimmed().isEmpty() || !file.open() || file.write(message.toUtf8()) != message.toUtf8().size() || !file.flush()) { result.error = QObject::tr("Could not prepare a non-empty amend message."); return result; }
      args << "--file" << file.fileName();
    }
    QByteArray out;
    result.error = run(snapshot.workdir, args, out); result.output = QString::fromUtf8(out); result.changed = true;
    auto current = status(snapshot.workdir); result.state = current.state;
    if (result.error.isEmpty()) result.error = current.error;
    return result;
  }
  QStringList trees{fresh.state.head}, commits;
  const QDir stateDir(QDir(snapshot.gitdir).filePath("rebase-merge"));
  for (const auto name : {"orig-head", "onto"}) {
    QByteArray bytes; result.error = read(stateDir.filePath(name), bytes); if (!result.ok()) return result;
    trees << QString::fromLatin1(bytes).trimmed();
  }
  if (action != Abort) {
    static const QRegularExpression idPattern("\\A[0-9a-f]{4,64}\\z");
    for (const auto name : {"done", "git-rebase-todo"}) {
      QByteArray bytes; if (!QFileInfo::exists(stateDir.filePath(name))) continue;
      result.error = read(stateDir.filePath(name), bytes); if (!result.ok()) return result;
      for (const auto &line : bytes.split('\n'))
        for (const auto &word : line.split(' ')) if (idPattern.match(QString::fromLatin1(word)).hasMatch()) commits << QString::fromLatin1(word);
    }
  }
  const auto split = stored(QDir(privateDir(snapshot.gitdir)).filePath("split"));
  const auto owned = fresh.state.splitActive ? splitPaths(split) : QSet<QByteArray>();
  result.error = protectUntracked(snapshot.workdir, trees, commits, nullptr, owned); if (!result.ok()) return result;
  const auto dir = privateDir(snapshot.gitdir);
  if (fresh.state.owned && action != Abort) {
    result.error = validateHelpers(dir); if (!result.ok()) return result;
    QByteArray bytes; result.error = read(QDir(dir).filePath("manifest"), bytes); if (!result.ok()) return result;
    const auto manifest = QJsonDocument::fromJson(bytes).object();
    const auto files = manifest.value("files").toObject();
    if (files.isEmpty()) { result.error = QObject::tr("The private rebase plan is invalid."); return result; }
    for (auto it = files.begin(); it != files.end(); ++it) {
      if (it.key().contains('/') || it.key().contains("..")) { result.error = QObject::tr("The private rebase plan is invalid."); return result; }
      result.error = read(QDir(dir).filePath(it.key()), bytes); if (!result.ok()) return result;
      if (QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) != it.value().toString()) { result.error = QObject::tr("The private rebase plan changed. Inspect it with native Git or Abort."); return result; }
    }
  }
  if (action != Abort && (fresh.state.splitActive || fresh.state.pauseKind == "split")) {
    result.error = splitAction(snapshot.workdir, fresh.state, action, message, result);
    auto current = status(snapshot.workdir); result.state = current.state;
    if (result.error.isEmpty()) result.error = current.error;
    if (result.ok()) result.error = finishCheckpoints(snapshot.workdir, result);
    if (!result.state.active && result.ok()) result.error = cleanupPrivate(snapshot.workdir, snapshot.gitdir, fresh.state.ownerNonce);
    if (!result.state.active && result.ok() && !fresh.state.savedChanges.isEmpty()) {
      const auto restored = restoreChanges(snapshot.workdir); result.error = restored.error; result.state = restored.state;
    }
    return result;
  }
  if (action == RestoreSplit || action == ContinueAnyway) { result.error = QObject::tr("No Split is active."); return result; }
  QString resolutionMessage = message;
  if (action == Continue && fresh.state.pauseKind == "author") {
    if (fresh.state.conflicts) { result.error = QObject::tr("Resolve and stage the conflicts before applying the planned author."); return result; }
    const auto entry = planned(snapshot.gitdir, fresh.state.sourceId);
    result.error = createCommit(snapshot.workdir, entry, message.isEmpty() ? entry.value("message").toString() : message,
                                fresh.state.editPaused, !fresh.state.editPaused);
    result.changed = true;
    if (!result.ok()) { result.state = status(snapshot.workdir).state; return result; }
    resolutionMessage.clear();
  }
  if (action == Step) {
    if (!fresh.state.editPaused) { result.error = QObject::tr("Step is available at an Edit pause."); return result; }
  }
  if (fresh.state.stepPaused && action != Abort) { result.error = finishStep(snapshot.workdir, fresh.state); if (!result.ok()) return result; }
  if (action == Step) { result.error = stepTodo(snapshot.workdir, fresh.state); if (!result.ok()) { result.state = status(snapshot.workdir).state; return result; } }
  if (action == Abort && fresh.state.splitActive && !owned.isEmpty()) {
    result.error = prepareSplitAbort(snapshot.workdir, split);
    result.changed = true;
    if (!result.ok()) { result.state = status(snapshot.workdir).state; return result; }
    result.output += QObject::tr("Split draft paths were prepared for Abort. If Git cannot finish aborting, review their staging and retry.\n");
  }
  QTemporaryDir temporary;
  QString editorDir = fresh.state.owned && action != Abort ? dir : QString();
  if (!resolutionMessage.isEmpty()) {
    if (action != Continue || !fresh.state.canEditMessage || resolutionMessage.trimmed().isEmpty() || resolutionMessage.contains(QChar::Null)) {
      result.error = QObject::tr("A resolution message can be changed only for a staged, resolved conflict before Continue."); return result;
    }
    if (editorDir.isEmpty()) {
      if (!temporary.isValid()) { result.error = QObject::tr("Could not prepare the resolution editor."); return result; }
      editorDir = temporary.path();
      result.error = write(QDir(editorDir).filePath("message-editor"), messageEditor, true);
    }
    if (result.ok()) result.error = write(QDir(editorDir).filePath("override-message"), resolutionMessage.toUtf8());
    if (!result.ok()) return result;
  }
  QByteArray out; int code = -1;
  result.error = run(snapshot.workdir, {"rebase", action == Continue || action == Step ? "--continue" : action == Skip ? "--skip" : "--abort"}, out, &code,
      editorDir);
  if (!editorDir.isEmpty()) QFile::remove(QDir(editorDir).filePath("override-message"));
  result.output += QString::fromUtf8(out); result.changed = true;
  auto current = status(snapshot.workdir); result.state = current.state;
  if (result.error.isEmpty() && !current.ok()) result.error = current.error;
  const bool nextConflict = result.state.active && result.state.conflicts &&
      result.state.fingerprint != fresh.state.fingerprint;
  if (result.error.isEmpty() && code && !nextConflict) result.error = result.output;
  if (result.ok() && action != Abort) result.error = finishCheckpoints(snapshot.workdir, result);
  if (!result.state.active && fresh.state.owned && result.ok()) result.error = cleanupPrivate(snapshot.workdir, snapshot.gitdir, fresh.state.ownerNonce);
  if (!result.state.active && result.ok() && !fresh.state.savedChanges.isEmpty()) {
    const auto restored = restoreChanges(snapshot.workdir); result.error = restored.error; result.state = restored.state;
  }
  return result;
}

namespace {
QString splitPath(const QString &gitdir) { return QDir(privateDir(gitdir)).filePath("split"); }
QString saveSplit(const QString &gitdir, const QJsonObject &split) {
  return write(splitPath(gitdir), QJsonDocument(split).toJson(QJsonDocument::Compact));
}
QString rootRef(const QString &owner) { return "refs/git-manager/rebase-split-" + owner; }
QString treeAnchorRef(const QString &gitdir, const QString &owner, const QString &source) {
  const auto identity = QFileInfo(gitdir).canonicalFilePath();
  const auto worktree = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex();
  return "refs/git-manager/rebase-split-trees/" + QString::fromLatin1(worktree) + '/' + owner + '/' + source;
}
bool validOwner(const QString &owner) {
  return QRegularExpression("\\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\\z").match(owner).hasMatch();
}
QString anchorRecordError(const QString &gitdir, const QString &owner, const QJsonObject &record) {
  if (!validOwner(owner) || record.value("owner").toString() != owner ||
      !hexId(record.value("source").toString()) || !hexId(record.value("tree").toString()) ||
      record.value("anchor").toString() != treeAnchorRef(gitdir, owner, record.value("source").toString()))
    return QObject::tr("The Split tree anchor does not match this worktree and session. Recovery files were retained; Abort remains available.");
  return {};
}
QString readAnchor(const QString &root, const QString &ref, QByteArray &id, bool &exists) {
  QByteArray out; int code = -1;
  auto error = run(root, {"symbolic-ref", "-q", ref}, out, &code);
  if (!error.isEmpty()) return error;
  if (!code) return QObject::tr("The private Split tree anchor became symbolic. It will not be changed.");
  if (code != 1) return QObject::tr("Could not inspect the private Split tree anchor.");
  error = run(root, {"rev-parse", "--verify", "--quiet", ref}, id, &code);
  exists = code == 0;
  return !error.isEmpty() ? error : code > 1 ? QObject::tr("Could not read the private Split tree anchor.") : QString();
}
QString validateSplitAnchor(const QString &root, const QString &gitdir, const QString &owner,
                            const QJsonObject &split, QByteArray *proof) {
  auto error = anchorRecordError(gitdir, owner, split); if (!error.isEmpty()) return error;
  const auto manifest = stored(QDir(privateDir(gitdir)).filePath("manifest"));
  if (manifest.value("owner").toString() != owner) return QObject::tr("The Split tree anchor belongs to another saved plan. Abort remains available.");
  bool registered = false;
  for (const auto &value : manifest.value("splitAnchors").toArray()) {
    const auto record = value.toObject();
    if (record.value("anchor") == split.value("anchor") && record.value("tree") == split.value("tree") &&
        record.value("source") == split.value("source") && record.value("owner").toString() == owner) registered = true;
  }
  if (!registered) return QObject::tr("The Split tree anchor is missing its session ownership record. Abort remains available.");
  QByteArray id; bool exists = false;
  error = readAnchor(root, split.value("anchor").toString(), id, exists);
  if (proof) *proof = split.value("anchor").toString().toUtf8() + '\0' + id;
  if (!error.isEmpty()) return error;
  if (!exists || id.trimmed() != split.value("tree").toString().toLatin1())
    return QObject::tr("The Split tree anchor is missing or changed. Recovery files were retained; Abort remains available.");
  QByteArray type;
  error = run(root, {"cat-file", "-t", split.value("tree").toString()}, type);
  if (!error.isEmpty() || type.trimmed() != "tree") return QObject::tr("The Split recovery tree is unavailable. Recovery files were retained; Abort remains available.");
  return {};
}
QString ensureSplitAnchor(const QString &root, const QString &gitdir, QJsonObject &split) {
  const auto owner = split.value("owner").toString();
  split["anchor"] = treeAnchorRef(gitdir, owner, split.value("source").toString());
  auto error = anchorRecordError(gitdir, owner, split); if (!error.isEmpty()) return error;
  auto manifest = stored(QDir(privateDir(gitdir)).filePath("manifest"));
  if (manifest.value("owner").toString() != owner) return QObject::tr("The Split session owner changed before anchoring its tree.");
  auto anchors = manifest.value("splitAnchors").toArray();
  const QJsonObject record{{"anchor", split.value("anchor")}, {"tree", split.value("tree")},
      {"source", split.value("source")}, {"owner", owner}};
  bool registered = false;
  for (const auto &value : anchors) {
    if (value.toObject().value("anchor") != split.value("anchor")) continue;
    if (value.toObject() != record) return QObject::tr("A different Split tree is already registered for this session and source.");
    registered = true;
  }
  if (!registered) {
    anchors.append(record); manifest["splitAnchors"] = anchors;
    error = write(QDir(privateDir(gitdir)).filePath("manifest"), QJsonDocument(manifest).toJson(QJsonDocument::Compact));
    if (!error.isEmpty()) return error;
  }
  QByteArray id; bool exists = false;
  error = readAnchor(root, split.value("anchor").toString(), id, exists); if (!error.isEmpty()) return error;
  if (!exists) {
    const auto tree = split.value("tree").toString();
    error = run(root, {"update-ref", "--no-deref", split.value("anchor").toString(), tree, QString(tree.size(), QChar('0'))}, id);
    if (!error.isEmpty()) return error;
  }
  return validateSplitAnchor(root, gitdir, owner, split);
}
QString cleanupPrivate(const QString &root, const QString &gitdir, const QString &owner) {
  const auto manifest = stored(QDir(privateDir(gitdir)).filePath("manifest"));
  if (QFileInfo::exists(QDir(privateDir(gitdir)).filePath("manifest")) && manifest.isEmpty())
    return QObject::tr("The completed rebase's recovery manifest is damaged. Its refs and recovery files were retained.");
  if (!manifest.isEmpty() && manifest.value("owner").toString() != owner)
    return QObject::tr("The completed rebase's recovery directory belongs to another session. It was retained.");
  QByteArray deletes;
  for (const auto &value : manifest.value("splitAnchors").toArray()) {
    const auto record = value.toObject();
    auto error = anchorRecordError(gitdir, owner, record); if (!error.isEmpty()) return error;
    QByteArray id; bool exists = false;
    error = readAnchor(root, record.value("anchor").toString(), id, exists); if (!error.isEmpty()) return error;
    if (!exists) continue;
    if (id.trimmed() != record.value("tree").toString().toLatin1())
      return QObject::tr("A Split tree anchor changed after this session created it. Its ref and recovery files were retained.");
    deletes += "delete " + record.value("anchor").toString().toLatin1() + ' ' + id.trimmed() + '\n';
  }
  if (QRegularExpression("\\A[0-9a-f-]{36}\\z").match(owner).hasMatch()) {
    const auto ref = rootRef(owner);
    QByteArray out; int code = -1;
    auto error = run(root, {"rev-parse", "--verify", "--quiet", ref}, out, &code); if (!error.isEmpty()) return error;
    if (!code) {
      const auto id = QString::fromLatin1(out).trimmed();
      error = run(root, {"symbolic-ref", "-q", "HEAD"}, out, &code); if (!error.isEmpty()) return error;
      if (!code && QString::fromUtf8(out).trimmed() == ref) return QObject::tr("The private Split branch is still checked out. Its recovery ref was retained.");
      error = run(root, {"update-ref", "-d", ref, id}, out); if (!error.isEmpty()) return error;
    }
  }
  if (!deletes.isEmpty()) {
    QByteArray out;
    const auto error = run(root, {"update-ref", "--no-deref", "--stdin"}, out, nullptr, {}, deletes);
    if (!error.isEmpty()) return error;
  }
  if (QFileInfo::exists(privateDir(gitdir)) && !QDir(privateDir(gitdir)).removeRecursively())
    return QObject::tr("The rebase finished, but its private recovery files could not be removed.");
  return {};
}
QString detachRoot(const QString &root, const QJsonObject &split) {
  if (!split.value("root").toBool()) return {};
  QByteArray out; int code = -1;
  auto error = run(root, {"rev-parse", "--verify", "--quiet", "HEAD"}, out, &code); if (!error.isEmpty() || code) return error;
  const auto id = QString::fromLatin1(out).trimmed(), ref = rootRef(split.value("owner").toString());
  error = run(root, {"symbolic-ref", "-q", "HEAD"}, out, &code); if (!error.isEmpty()) return error;
  if (!code && QString::fromUtf8(out).trimmed() == ref) {
    error = run(root, {"checkout", "--detach", "HEAD"}, out); if (!error.isEmpty()) return error;
    error = run(root, {"update-ref", "-d", ref, id}, out);
  }
  return error;
}
QString guardRemaining(const QString &root, const git::InteractiveRebaseState &state,
                       const QSet<QByteArray> &owned, bool abort = false) {
  QStringList trees{state.head}, commits;
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  for (const auto name : {"orig-head", "onto"}) {
    QByteArray bytes; auto error = read(dir.filePath(name), bytes); if (!error.isEmpty()) return error;
    trees << QString::fromLatin1(bytes).trimmed();
  }
  if (!abort) {
    for (const auto &entry : stored(QDir(privateDir(state.gitdir)).filePath("manifest")).value("entries").toArray()) commits << entry.toObject().value("id").toString();
  }
  return protectUntracked(root, trees, commits, nullptr, owned);
}
QString prepareSplit(const QString &root, const git::InteractiveRebaseState &state, const QJsonObject &entry) {
  const auto manifest = stored(QDir(privateDir(state.gitdir)).filePath("manifest"));
  auto split = stored(splitPath(state.gitdir));
  QByteArray out;
  if (split.value("source").toString() != state.sourceId) {
    auto error = run(root, {"cat-file", "commit", "HEAD"}, out); if (!error.isEmpty()) return error;
    QString base, tree;
    for (const auto &line : out.left(out.indexOf("\n\n")).split('\n')) {
      if (line.startsWith("tree ")) tree = QString::fromLatin1(line.mid(5));
      if (line.startsWith("parent ") && base.isEmpty()) base = QString::fromLatin1(line.mid(7));
    }
    error = run(root, {"diff-tree", "--root", "--no-commit-id", "--no-renames", "-r", "--name-only", "-z", "HEAD"}, out); if (!error.isEmpty()) return error;
    QJsonArray paths;
    for (const auto &path : out.split('\0')) {
      if (path.isEmpty()) continue;
      if (QString::fromUtf8(path).toUtf8() != path) return QObject::tr("This Split contains a filename outside UTF-8; its recovery paths cannot be represented safely.");
      paths << QString::fromLatin1(path.toBase64());
    }
    split = entry;
    split["source"] = state.sourceId; split["owner"] = manifest.value("owner");
    split["replay"] = state.head; split["tree"] = tree; split["base"] = base;
    split["root"] = base.isEmpty(); split["phase"] = "preparing"; split["paths"] = paths;
    // Register the durable ownership intent and anchor the tree before a soft
    // reset can orphan the resolved replay commit. JSON alone is not a GC root.
    error = ensureSplitAnchor(root, state.gitdir, split); if (!error.isEmpty()) return error;
    error = saveSplit(state.gitdir, split); if (!error.isEmpty()) return error;
    error = write(QDir(state.gitdir).filePath("rebase-merge/git-manager-split"), state.sourceId.toLatin1() + '\n');
    if (!error.isEmpty()) return error;
  }
  if (split.value("phase").toString() == "preparing") {
    const auto anchorError = validateSplitAnchor(root, state.gitdir, manifest.value("owner").toString(), split);
    if (!anchorError.isEmpty()) return anchorError;
    if (state.head == split.value("replay").toString()) {
      if (split.value("root").toBool()) {
        int exists = -1; const auto error = run(root, {"rev-parse", "--verify", "--quiet", rootRef(split.value("owner").toString())}, out, &exists);
        if (!error.isEmpty()) return error;
        if (!exists) return QObject::tr("The private Split ref already exists. Inspect it before preparing the root split.");
      }
      auto error = split.value("root").toBool()
          ? run(root, {"symbolic-ref", "HEAD", rootRef(split.value("owner").toString())}, out)
          : run(root, {"reset", "--soft", split.value("base").toString()}, out);
      if (!error.isEmpty()) return error;
    } else if ((!split.value("root").toBool() && state.head != split.value("base").toString()) ||
               (split.value("root").toBool() && !state.head.isEmpty())) {
      return QObject::tr("Split preparation was interrupted and HEAD changed. Inspect the checkpoint or Abort.");
    }
    split["phase"] = "ready";
    return saveSplit(state.gitdir, split);
  }
  return {};
}
QString workingDifference(const QString &root, const QString &gitdir, const QString &tree,
                          QSet<QByteArray> &dirty, QHash<QByteArray, QByteArray> &entries) {
  auto error = treeEntries(root, tree, entries); if (!error.isEmpty()) return error;
  QTemporaryFile index(QDir(gitdir).filePath("git-manager-split-read-XXXXXX"));
  if (!index.open()) return index.errorString();
  const auto path = index.fileName(); index.remove();
  const auto cleanup = qScopeGuard([&] { QFile::remove(path); QFile::remove(path + ".lock"); });
  QByteArray out;
  error = run(root, {"-c", "core.splitIndex=false", "-c", "core.fsmonitor=false", "read-tree", tree.isEmpty() ? "--empty" : tree}, out, nullptr, {}, {}, path);
  if (!error.isEmpty()) return error;
  int refresh = -1;
  error = run(root, {"-c", "core.fsmonitor=false", "update-index", "--refresh"}, out, &refresh, {}, {}, path);
  if (!error.isEmpty()) return error;
  if (refresh > 1) return QString::fromUtf8(out).trimmed().isEmpty() ? QObject::tr("Could not refresh the private Split comparison index.") : QString::fromUtf8(out).trimmed();
  error = run(root, {"-c", "core.fsmonitor=false", "diff-files", "--name-only", "--no-renames", "-z"}, out, nullptr, {}, {}, path);
  if (error.isEmpty()) for (const auto &item : out.split('\0')) if (!item.isEmpty()) dirty.insert(item);
  return error;
}
bool matchesWorking(const QString &root, const QByteArray &path, const QSet<QByteArray> &dirty,
                    const QHash<QByteArray, QByteArray> &tree) {
  if (tree.contains(path)) return !dirty.contains(path);
  const QFileInfo file(QDir(root).filePath(QString::fromUtf8(path)));
  return !file.exists() && !file.isSymLink();
}
QString restoreSplit(const QString &root, const git::InteractiveRebaseState &state, const QJsonObject &split) {
  const auto paths = splitPaths(split);
  QSet<QByteArray> headDirty, targetDirty;
  QHash<QByteArray, QByteArray> head, target;
  auto error = workingDifference(root, state.gitdir, state.head, headDirty, head); if (!error.isEmpty()) return error;
  error = workingDifference(root, state.gitdir, split.value("tree").toString(), targetDirty, target); if (!error.isEmpty()) return error;
  QByteArray out;
  QStringList args{"diff", "--cached", "--name-only", "--no-renames", "-z"}; if (!state.head.isEmpty()) args << state.head; args << "--";
  error = run(root, args, out); if (!error.isEmpty()) return error;
  for (const auto &path : out.split('\0'))
    if (paths.contains(path)) return QObject::tr("Commit or unstage the current Split staging before restoring missing parts.");
  QByteArray restore;
  for (const auto &path : paths) {
    if (!matchesWorking(root, path, targetDirty, target) && !matchesWorking(root, path, headDirty, head))
      return QObject::tr("Split path '%1' has a separate working draft. Stage or back it up before restoring original parts.").arg(QString::fromUtf8(path));
    if (head.value(path) != target.value(path)) restore += path + '\0';
  }
  if (restore.isEmpty()) return {};
  error = guardRemaining(root, state, paths); if (!error.isEmpty()) return error;
  QTemporaryFile file; if (!file.open() || file.write(restore) != restore.size() || !file.flush()) return QObject::tr("Could not prepare Split recovery paths.");
  return run(root, {"--literal-pathspecs", "restore", "--source=" + split.value("tree").toString(), "--staged", "--worktree",
      "--pathspec-from-file=" + file.fileName(), "--pathspec-file-nul"}, out);
}
QString cleanSplitDraft(const QString &root, const git::InteractiveRebaseState &state, const QJsonObject &split) {
  QSet<QByteArray> dirty; QHash<QByteArray, QByteArray> head;
  auto error = workingDifference(root, state.gitdir, state.head, dirty, head); if (!error.isEmpty()) return error;
  for (const auto &path : splitPaths(split))
    if (!matchesWorking(root, path, dirty, head)) return QObject::tr("Stage or discard remaining Split working changes before continuing; they will not be silently removed.");
  return {};
}
QString splitAction(const QString &root, const git::InteractiveRebaseState &state,
                    git::InteractiveRebase::Action action, const QString &message,
                    git::InteractiveRebaseResult &result) {
  using Workflow = git::InteractiveRebase;
  if (action == Workflow::Skip || action == Workflow::Step) return QObject::tr("Finish this Split with Continue or Continue Anyway, or Abort the rebase.");
  auto split = stored(splitPath(state.gitdir));
  const auto entry = planned(state.gitdir, state.sourceId);
  if (split.value("source").toString() == state.sourceId && split.value("phase").toString() == "preparing") {
    result.changed = true;
    return prepareSplit(root, state, entry);
  }
  if (!state.splitActive) {
    if (state.conflicts) return QObject::tr("Resolve and stage this commit's conflicts before preparing its Split.");
    if (!state.editPaused) {
      auto error = createCommit(root, entry, message.isEmpty() ? entry.value("message").toString() : message, false, true);
      result.changed = true; if (!error.isEmpty()) return error;
    }
    const auto current = Workflow::status(root); if (!current.ok()) return current.error;
    result.changed = true;
    return prepareSplit(root, current.state, entry);
  }
  auto error = detachRoot(root, split); if (!error.isEmpty()) return error;
  if (action == Workflow::RestoreSplit) { result.changed = true; return restoreSplit(root, state, split); }
  if (action == Workflow::Continue && state.canEditMessage) {
    error = createCommit(root, split, message.isEmpty() ? split.value("message").toString() : message, false, splitPaths(split).isEmpty());
    result.changed = true; if (!error.isEmpty()) return error;
    return detachRoot(root, split);
  }
  if (state.canEditMessage) return QObject::tr("Commit the staged Split piece before continuing anyway.");
  if (state.splitMissing && action != Workflow::ContinueAnyway) return {};
  error = cleanSplitDraft(root, state, split); if (!error.isEmpty()) return error;
  error = guardRemaining(root, state, {}); if (!error.isEmpty()) return error;
  QByteArray out; int code = -1;
  error = run(root, {"rebase", "--continue"}, out, &code, privateDir(state.gitdir));
  result.changed = true; result.output += QString::fromUtf8(out);
  if (!error.isEmpty()) return error;
  const auto current = Workflow::status(root);
  if (!current.ok()) return current.error;
  if (code && !current.state.conflicts) return QString::fromUtf8(out);
  return {};
}
QString prepareSplitAbort(const QString &root, const QJsonObject &split) {
  QByteArray out; auto error = run(root, {"ls-files", "--cached", "-z"}, out); if (!error.isEmpty()) return error;
  QSet<QByteArray> indexed; for (const auto &path : out.split('\0')) if (!path.isEmpty()) indexed.insert(path);
  QByteArray paths;
  for (const auto &path : splitPaths(split)) {
    const QFileInfo file(QDir(root).filePath(QString::fromUtf8(path)));
    if (indexed.contains(path) || file.exists() || file.isSymLink()) paths += path + '\0';
  }
  if (paths.isEmpty()) return {};
  QTemporaryFile file;
  if (!file.open() || file.write(paths) != paths.size() || !file.flush()) return QObject::tr("Could not prepare owned Split paths for Abort.");
  return run(root, {"--literal-pathspecs", "add", "--force", "--all", "--pathspec-from-file=" + file.fileName(), "--pathspec-file-nul"}, out);
}
QString stepTodo(const QString &root, const git::InteractiveRebaseState &state) {
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  if (QFileInfo::exists(dir.filePath("git-manager-step"))) {
    bool paused = false; QString source, baseline;
    const auto error = stepState(dir, stored(dir.filePath("git-manager-step")), paused, source, baseline);
    if (!error.isEmpty()) return error;
    if (paused) return QObject::tr("Reload the completed Step before advancing again.");
    return {}; // A refused native Continue may leave our reviewed breakpoint pending.
  }
  QByteArray bytes, done, out; auto error = read(dir.filePath("git-rebase-todo"), bytes); if (!error.isEmpty()) return error;
  const auto lines = bytes.split('\n');
  int boundary = lines.size(); QString source;
  for (int index = 0; index < lines.size(); ++index) {
    const auto words = todoCommand(lines[index]).split(' '); const auto command = words.first();
    if (command.isEmpty() || command == "drop" || command == "noop") continue;
    const bool commit = command == "pick" || command == "reword" || command == "edit";
    const bool combine = command == "squash" || command == "fixup";
    if (!source.isEmpty() && !combine) { boundary = index; break; }
    if (!commit && !combine) return QObject::tr("Step cannot advance through this native todo command. Continue preserves the reviewed native plan.");
    int idIndex = 1;
    if (combine && words.size() > 1 && (words[1] == "-C" || words[1] == "-c")) ++idIndex;
    if (words.size() <= idIndex) return QObject::tr("The next reviewed commit is missing its ID.");
    error = run(root, {"rev-parse", "--verify", "--end-of-options", QString::fromLatin1(words[idIndex]) + "^{commit}"}, out);
    if (!error.isEmpty()) return error;
    const auto id = QString::fromLatin1(out).trimmed();
    if (source.isEmpty() && command == "edit" && planned(state.gitdir, id).value("action").toString() != "author") return {};
    source = id;
  }
  if (source.isEmpty()) return {};
  error = read(dir.filePath("done"), done); if (!error.isEmpty()) return error;
  QByteArray session; error = stepSession(dir, session); if (!error.isEmpty()) return error;
  const auto tail = normalizedTodo(lines.mid(boundary).join('\n'));
  const QJsonObject marker{{"session", QString::fromLatin1(session)}, {"source", source},
      {"done", QString::fromLatin1((normalizedTodo(done) + normalizedTodo(lines.mid(0, boundary).join('\n')) + "break\n").toBase64())},
      {"tail", QString::fromLatin1(tail.toBase64())}};
  auto updated = lines; updated.insert(boundary, "break");
  // Save the checkpoint first: an interrupted todo write fails closed on reopening.
  error = write(dir.filePath("git-manager-step"), QJsonDocument(marker).toJson(QJsonDocument::Compact));
  if (error.isEmpty()) error = write(dir.filePath("git-rebase-todo"), updated.join('\n'));
  return error;
}
QString prepareMergePause(const git::InteractiveRebaseState &state) {
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  QByteArray done, tail, session, journal;
  auto error = read(dir.filePath("done"), done);
  if (error.isEmpty()) error = read(dir.filePath("git-rebase-todo"), tail);
  if (error.isEmpty()) error = stepSession(dir, session);
  QString baseline;
  if (error.isEmpty()) error = stepJournal(dir, state.sourceId, journal, baseline);
  if (!error.isEmpty()) return error;
  const QJsonObject marker{{"session", QString::fromLatin1(session)}, {"source", state.sourceId},
      {"done", QString::fromLatin1(normalizedTodo(done).toBase64())},
      {"tail", QString::fromLatin1(normalizedTodo(tail).toBase64())}, {"baseline", baseline}};
  return write(dir.filePath("git-manager-step"), QJsonDocument(marker).toJson(QJsonDocument::Compact));
}
QString rememberStep(const git::InteractiveRebaseState &state) {
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  auto marker = stored(dir.filePath("git-manager-step"));
  if (!marker.value("baseline").toString().isEmpty()) return {};
  bool paused = false; QString source, baseline;
  const auto error = stepState(dir, marker, paused, source, baseline); if (!error.isEmpty()) return error;
  if (!paused) return QObject::tr("The native Step has not reached its checkpoint.");
  marker.insert("baseline", baseline);
  return write(dir.filePath("git-manager-step"), QJsonDocument(marker).toJson(QJsonDocument::Compact));
}
QString finishStep(const QString &root, const git::InteractiveRebaseState &state) {
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  auto marker = stored(dir.filePath("git-manager-step"));
  bool paused = false; QString source, baseline;
  auto error = stepState(dir, marker, paused, source, baseline); if (!error.isEmpty()) return error;
  if (!paused) return QObject::tr("Reload the completed native Step before continuing.");
  QByteArray journal; QString checked;
  error = stepJournal(dir, source, journal, checked); if (!error.isEmpty()) return error;
  const auto replacement = marker.value("replacement").toString();
  if (!replacement.isEmpty() && replacement != state.head)
    return QObject::tr("HEAD changed during the saved Step amendment update. Inspect Git's journal or Abort before continuing.");
  if (baseline != state.head) {
    QByteArray out; int ancestor = -1;
    error = run(root, {"merge-base", "--is-ancestor", baseline, state.head}, out, &ancestor); if (!error.isEmpty()) return error;
    if (ancestor > 1) return QString::fromUtf8(out);
    if (!ancestor && !replacement.isEmpty()) return QObject::tr("The saved Step amendment is a descendant rather than a replacement. Inspect Git's journal before continuing.");
    if (ancestor == 1) {
      auto parents = [&](const QString &id, QByteArray &result) {
        QByteArray commit; auto failure = run(root, {"cat-file", "commit", id}, commit); if (!failure.isEmpty()) return failure;
        for (const auto &line : commit.split('\n')) { if (line.isEmpty()) break; if (line.startsWith("parent ")) result += line + '\n'; }
        return QString();
      };
      QByteArray before, after; error = parents(baseline, before); if (error.isEmpty()) error = parents(state.head, after);
      if (!error.isEmpty()) return error;
      if (before != after) return QObject::tr("Step HEAD is neither an amendment nor a descendant of its completed group. Inspect history or Abort before continuing.");
      // Record intent before the native journal write, so either side of that
      // atomic replacement can be recognized after an interrupted Continue.
      marker.insert("baseline", baseline); marker.insert("replacement", state.head);
      error = write(dir.filePath("git-manager-step"), QJsonDocument(marker).toJson(QJsonDocument::Compact)); if (!error.isEmpty()) return error;
      auto lines = journal.split('\n');
      for (auto &line : lines) {
        const auto words = line.split(' ');
        if (words.size() == 2 && words[1] == baseline.toLatin1()) line = words[0] + ' ' + state.head.toLatin1();
      }
      error = write(dir.filePath("rewritten-list"), lines.join('\n')); if (!error.isEmpty()) return error;
    }
  }
  if (!QFile::remove(dir.filePath("git-manager-step"))) return QObject::tr("Could not remove the completed Step checkpoint.");
  return {};
}
QString finishCheckpoints(const QString &root, git::InteractiveRebaseResult &result) {
  for (int pass = 0; pass <= 500; ++pass) {
    auto current = git::InteractiveRebase::status(root); result.state = current.state;
    if (!current.ok()) return current.error;
    if (current.state.mergePaused && current.state.planWarning.isEmpty()) {
      const auto error = prepareMergePause(current.state);
      const auto remembered = git::InteractiveRebase::status(root); result.state = remembered.state;
      return error.isEmpty() ? remembered.error : error;
    }
    if (current.state.stepPaused && current.state.planWarning.isEmpty()) {
      const auto error = rememberStep(current.state); const auto remembered = git::InteractiveRebase::status(root); result.state = remembered.state;
      return error.isEmpty() ? remembered.error : error;
    }
    if (!current.state.active || !current.state.owned || current.state.conflicts || !current.state.planWarning.isEmpty()) return {};
    const auto entry = planned(current.state.gitdir, current.state.sourceId);
    if (entry.value("action").toString() == "split") {
      const auto old = stored(splitPath(current.state.gitdir));
      if (old.value("source").toString() != current.state.sourceId || old.value("phase").toString() == "preparing") {
        if (!current.state.editPaused && old.isEmpty()) return {};
        auto error = prepareSplit(root, current.state, entry); if (!error.isEmpty()) return error;
        current = git::InteractiveRebase::status(root); result.state = current.state;
        return current.error;
      }
      return {};
    }
    if (entry.value("action").toString() != "author" || !current.state.editPaused) return {};
    auto error = createCommit(root, entry, entry.value("message").toString(), true, true);
    if (!error.isEmpty()) return error;
    current = git::InteractiveRebase::status(root); if (!current.ok()) return current.error;
    error = protectFlags(root); if (!error.isEmpty()) return error;
    error = guardRemaining(root, current.state, {}); if (!error.isEmpty()) return error;
    QByteArray out; int code = -1;
    error = run(root, {"rebase", "--continue"}, out, &code, privateDir(current.state.gitdir));
    result.output += QString::fromUtf8(out);
    if (!error.isEmpty()) return error;
    auto next = git::InteractiveRebase::status(root); result.state = next.state; if (!next.ok()) return next.error;
    if (code && !next.state.conflicts) return QString::fromUtf8(out);
  }
  return QObject::tr("Too many automatic author checkpoints. Inspect the native rebase state.");
}
}
