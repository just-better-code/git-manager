// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "InteractiveRebase.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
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
QString quote(const QString &text) { auto value = text; value.replace('\'', "'\\''"); return '\'' + value + '\''; }
QProcessEnvironment environment() {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_NO_LAZY_FETCH", "1"); env.insert("GIT_MERGE_AUTOEDIT", "no");
  return env;
}
QString run(const QString &root, const QStringList &args, QByteArray &out,
            int *code = nullptr, const QString &editorDir = {}, const QByteArray &input = {}) {
  QProcess process;
  auto env = environment();
  env.insert("GIT_EDITOR", editorDir.isEmpty() ? QString("true") : quote(QDir(editorDir).filePath("message-editor")));
  if (!editorDir.isEmpty()) env.insert("GIT_SEQUENCE_EDITOR", quote(QDir(editorDir).filePath("sequence-editor")));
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
  QSaveFile file(path); file.setDirectWriteFallback(false);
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
QString available(const QString &root, const QString &gitdir) {
  for (const auto marker : {"rebase-merge", "rebase-apply", "MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "BISECT_START", "sequencer", "gitflow/state/merge.json"})
    if (QFileInfo::exists(QDir(gitdir).filePath(marker))) return QObject::tr("Finish or abort the pending Git operation first.");
  QByteArray out;
  auto error = run(root, {"status", "--porcelain=v1", "-z", "--untracked-files=no", "--ignore-submodules=none"}, out);
  if (error.isEmpty() && !out.isEmpty()) error = QObject::tr("Commit or stash tracked working changes and staging before rebasing.");
  if (error.isEmpty()) error = protectFlags(root);
  return error;
}
QString privateDir(const QString &gitdir) { return QDir(gitdir).filePath("git-manager/interactive-rebase"); }
bool hexId(const QString &id) {
  static const QRegularExpression pattern("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z"); return pattern.match(id).hasMatch();
}
QString protectUntracked(const QString &root, const QStringList &trees, const QStringList &commits,
                       QByteArray *inventory = nullptr) {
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
    error = run(root, {"diff-tree", "--stdin", "--root", "--no-commit-id", "--no-renames", "--name-only", "-r", "-z"}, out, nullptr, {}, input);
    if (!error.isEmpty()) return error;
    collect(out);
  }
  QSet<QByteArray> directories;
  for (auto path : paths) while (path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); directories.insert(path); }
  for (auto path : ignored.split('\0')) {
    if (path.isEmpty()) continue;
    while (path.endsWith('/')) path.chop(1);
    const auto original = path;
    bool collision = paths.contains(path) || directories.contains(path);
    while (!collision && path.lastIndexOf('/') >= 0) { path.truncate(path.lastIndexOf('/')); collision = paths.contains(path); }
    if (collision) return QObject::tr("Untracked or ignored path '%1' may be overwritten by this rebase. Move or back it up outside the repository before proceeding; no Git changes were made.").arg(QString::fromUtf8(original));
  }
  return {};
}
QString validateHelpers(const QString &dir) {
  QByteArray bytes;
  auto error = read(QDir(dir).filePath("sequence-editor"), bytes);
  if (error.isEmpty() && bytes != sequenceEditor) error = QObject::tr("The private sequence editor changed. Use native Git to inspect or abort this rebase.");
  if (error.isEmpty()) error = read(QDir(dir).filePath("message-editor"), bytes);
  if (error.isEmpty() && bytes != messageEditor) error = QObject::tr("The private message editor changed. Use native Git to inspect or abort this rebase.");
  return error;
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
  state.active = QFileInfo::exists(QDir(state.gitdir).filePath("rebase-merge/interactive"));
  QByteArray out;
  if (!state.active) return result;
  const QDir dir(QDir(state.gitdir).filePath("rebase-merge"));
  QByteArray fingerprint;
  for (const auto name : {"head-name", "orig-head", "onto", "git-rebase-todo", "done", "stopped-sha", "amend", "git-manager-owner"}) {
    QByteArray bytes;
    if (QFileInfo::exists(dir.filePath(name))) { result.error = read(dir.filePath(name), bytes); if (!result.ok()) return result; }
    fingerprint += name; fingerprint += '\0'; fingerprint += bytes; fingerprint += '\0';
    if (QString(name) == "head-name") state.branch = QString::fromUtf8(bytes).trimmed();
    if (QString(name) == "amend") state.editPaused = !bytes.isEmpty();
  }
  result.error = run(root, {"rev-parse", "--verify", "HEAD"}, out); if (!result.ok()) return result;
  state.head = QString::fromLatin1(out).trimmed(); fingerprint += out;
  if (QFileInfo::exists(dir.filePath("git-manager-owner"))) {
    QByteArray owner, bytes;
    auto error = read(dir.filePath("git-manager-owner"), owner);
    if (error.isEmpty()) error = read(QDir(privateDir(state.gitdir)).filePath("manifest"), bytes);
    const auto manifest = QJsonDocument::fromJson(bytes).object();
    if (!error.isEmpty() || owner.trimmed() != manifest.value("owner").toString().toLatin1())
      state.planWarning = QObject::tr("The saved plan is unavailable or belongs to another rebase. Abort remains available; inspect the private files before continuing.");
    state.owned = true; fingerprint += bytes + error.toUtf8();
  }
  state.fingerprint = QCryptographicHash::hash(fingerprint, QCryptographicHash::Sha256);
  result.error = run(root, {"ls-files", "-u", "-z"}, out); if (!result.ok()) return result;
  state.conflicts = !out.isEmpty();
  int stagedCode = -1;
  result.error = run(root, {"diff", "--cached", "--quiet", "HEAD", "--"}, out, &stagedCode);
  if (!result.ok() || stagedCode > 1) { if (result.ok()) result.error = QString::fromUtf8(out); return result; }
  state.canEditMessage = !state.conflicts && !state.editPaused && stagedCode == 1;
  result.error = run(root, {"show", "--no-patch", "--format=%B", "HEAD"}, out); if (!result.ok()) return result;
  state.message = QString::fromUtf8(out);
  auto count = [&](const QString &name) {
    QByteArray bytes; if (!read(dir.filePath(name), bytes).isEmpty()) return 0;
    int count = 0; for (const auto &line : bytes.split('\n')) if (!line.trimmed().isEmpty() && !line.startsWith('#')) ++count;
    return count;
  };
  state.done = count("done"); state.total = state.done + count("git-rebase-todo");
  state.description = state.conflicts ? QObject::tr("Resolve and stage conflicts, then Continue; Skip discards the current commit.")
      : state.editPaused ? QObject::tr("Stopped for editing. Amend the current commit as needed, then Continue.")
                         : QObject::tr("Native interactive rebase is paused. Review Git output, then Continue, Skip or Abort.");
  if (!state.planWarning.isEmpty()) state.description += '\n' + state.planWarning;
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::inspect(const QString &root, const QString &oldest) {
  InteractiveRebaseResult result; auto &plan = result.plan; plan.workdir = root;
  result.error = location(root, plan.gitdir); if (!result.ok()) return result;
  result.error = available(root, plan.gitdir); if (!result.ok()) return result;
  QByteArray out;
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
  const auto range = plan.root ? plan.head : plan.base + ".." + plan.head;
  result.error = run(root, {"rev-list", "--count", range}, out); if (!result.ok()) return result;
  if (out.trimmed().toLongLong() > 500) { result.error = QObject::tr("This range exceeds 500 commits. Select a closer starting commit; no history has been changed."); return result; }
  result.error = run(root, {"rev-list", "--merges", range}, out); if (!result.ok()) return result;
  plan.containsMerges = !out.trimmed().isEmpty();
  result.error = run(root, {"rev-list", "--reverse", "--topo-order", "--no-merges", range}, out); if (!result.ok()) return result;
  for (const auto &id : out.trimmed().split('\n')) {
    if (id.isEmpty()) continue;
    InteractiveRebaseEntry entry; entry.id = QString::fromLatin1(id);
    result.error = run(root, {"show", "--no-patch", "--format=%B", "--encoding=UTF-8", entry.id}, out); if (!result.ok()) return result;
    entry.message = QString::fromUtf8(out); plan.entries << entry;
    if (!plan.published) {
      result.error = run(root, {"for-each-ref", "--format=%(refname)", "--contains=" + entry.id, "refs/remotes/"}, out); if (!result.ok()) return result;
      plan.published = !out.trimmed().isEmpty();
    }
  }
  if (plan.entries.isEmpty()) result.error = QObject::tr("The selected range contains no commits to replay.");
  if (result.ok()) {
    QStringList commits; for (const auto &entry : plan.entries) commits << entry.id;
    result.error = protectUntracked(root, {plan.base, plan.head}, commits);
  }
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::start(const InteractiveRebasePlan &snapshot,
    const QList<InteractiveRebaseEntry> &entries, bool acceptFlatten, bool acceptPublished) {
  InteractiveRebaseResult result;
  auto operationLock = lock(snapshot.workdir, result.error); if (!result.ok()) return result;
  auto fresh = inspect(snapshot.workdir, snapshot.oldest);
  if (!fresh.ok()) return fresh;
  const auto &plan = fresh.plan;
  if (plan.head != snapshot.head || plan.branch != snapshot.branch || plan.gitdir != snapshot.gitdir || plan.base != snapshot.base) {
    result.error = QObject::tr("HEAD or the selected range changed. Reload the plan before starting."); return result;
  }
  if ((plan.containsMerges && !acceptFlatten) || (plan.published && !acceptPublished)) {
    result.error = QObject::tr("Review and explicitly accept merge flattening and known published history before starting."); return result;
  }
  QHash<QString, QString> original;
  for (const auto &entry : plan.entries) original.insert(entry.id, entry.message);
  QSet<QString> seen;
  QByteArray todo;
  QHash<QString, QByteArray> messages;
  bool previous = false;
  QList<QString> group;
  QByteArray squashMessage;
  auto finishGroup = [&] { if (!squashMessage.isEmpty()) for (const auto &id : group) messages[id] = squashMessage; group.clear(); squashMessage.clear(); };
  for (const auto &entry : entries) {
    if (!original.contains(entry.id) || seen.contains(entry.id) || !QStringList{"pick", "reword", "edit", "squash", "fixup", "drop"}.contains(entry.action) || entry.message.contains(QChar::Null)) {
      result.error = QObject::tr("The plan must contain each original commit exactly once and only supported actions."); return result;
    }
    seen.insert(entry.id);
    if ((entry.action == "squash" || entry.action == "fixup") && !previous) { result.error = QObject::tr("Squash and Fixup need an earlier retained commit."); return result; }
    auto action = entry.action;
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
    todo += action.toLatin1() + ' ' + entry.id.toLatin1() + '\n';
  }
  finishGroup();
  if (seen.size() != original.size()) { result.error = QObject::tr("Keep every original row in the plan; use Drop to remove a commit."); return result; }
  QByteArray ignored;
  QStringList commits; for (const auto &entry : plan.entries) commits << entry.id;
  result.error = protectUntracked(plan.workdir, {plan.base, plan.head}, commits, &ignored);
  if (!result.ok()) return result;
  QByteArray flags;
  result.error = protectFlags(plan.workdir, &flags); if (!result.ok()) return result;
  const auto dir = privateDir(plan.gitdir);
  if (QFileInfo(dir).isSymLink() || QFileInfo(QFileInfo(dir).dir().path()).isSymLink()) { result.error = QObject::tr("The private rebase directory must not be a symbolic link."); return result; }
  if (QFileInfo::exists(dir) && !QDir(dir).removeRecursively()) { result.error = QObject::tr("Could not clear an old private rebase plan."); return result; }
  if (!QDir().mkpath(dir) || !QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) { result.error = QObject::tr("Could not create the private rebase directory."); return result; }
  const auto owner = QUuid::createUuid().toString(QUuid::WithoutBraces);
  QJsonObject manifest{{"head", plan.head}, {"branch", plan.branch}, {"owner", owner}};
  QJsonObject hashes;
  auto save = [&](const QString &name, const QByteArray &bytes, bool executable = false) {
    if (!result.ok()) return;
    result.error = write(QDir(dir).filePath(name), bytes, executable);
    hashes[name] = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
  };
  save("sequence-editor", sequenceEditor, true); save("message-editor", messageEditor, true);
  save("todo", todo); save("head", plan.head.toLatin1() + '\n'); save("branch", plan.branch.toUtf8() + '\n');
  save("owner", owner.toLatin1() + '\n');
  save("untracked", ignored); save("flags", flags);
  for (auto it = messages.begin(); it != messages.end(); ++it) save("message-" + it.key(), it.value());
  manifest["files"] = hashes;
  save("manifest", QJsonDocument(manifest).toJson(QJsonDocument::Compact));
  if (!result.ok()) return result;
  QStringList args{"-c", "rebase.updateRefs=false", "-c", "rebase.autoStash=false", "-c", "rebase.autoSquash=false",
      "rebase", "--interactive", "--no-autosquash", "--no-autostash", "--force-rebase"};
  if (plan.root) args << "--root"; else args << plan.base;
  QByteArray out; int code = -1;
  result.error = run(plan.workdir, args, out, &code, dir);
  result.output = QString::fromUtf8(out); result.changed = true;
  auto current = status(plan.workdir); result.state = current.state;
  if (result.error.isEmpty() && !current.ok()) result.error = current.error;
  if (result.error.isEmpty() && code && !result.state.active) result.error = result.output;
  if (!result.state.active && result.ok()) QDir(dir).removeRecursively();
  return result;
}

git::InteractiveRebaseResult git::InteractiveRebase::resume(const InteractiveRebaseState &snapshot, Action action, const QString &message) {
  InteractiveRebaseResult result;
  auto operationLock = lock(snapshot.workdir, result.error); if (!result.ok()) return result;
  auto fresh = status(snapshot.workdir); if (!fresh.ok()) return fresh;
  if (!fresh.state.active || fresh.state.fingerprint != snapshot.fingerprint || fresh.state.gitdir != snapshot.gitdir) {
    result.error = QObject::tr("The rebase state changed. Reload before continuing, skipping or aborting."); return result;
  }
  if (action != Continue && action != Skip && action != Abort && action != Amend) { result.error = QObject::tr("Choose a valid rebase action."); return result; }
  if (action != Abort && !fresh.state.planWarning.isEmpty()) { result.error = fresh.state.planWarning; return result; }
  result.error = protectFlags(snapshot.workdir); if (!result.ok()) return result;
  if (action == Amend) {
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
  result.error = protectUntracked(snapshot.workdir, trees, commits); if (!result.ok()) return result;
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
  QTemporaryDir temporary;
  QString editorDir = fresh.state.owned && action != Abort ? dir : QString();
  if (!message.isEmpty()) {
    if (action != Continue || !fresh.state.canEditMessage || message.trimmed().isEmpty() || message.contains(QChar::Null)) {
      result.error = QObject::tr("A resolution message can be changed only for a staged, resolved conflict before Continue."); return result;
    }
    if (editorDir.isEmpty()) {
      if (!temporary.isValid()) { result.error = QObject::tr("Could not prepare the resolution editor."); return result; }
      editorDir = temporary.path();
      result.error = write(QDir(editorDir).filePath("message-editor"), messageEditor, true);
    }
    if (result.ok()) result.error = write(QDir(editorDir).filePath("override-message"), message.toUtf8());
    if (!result.ok()) return result;
  }
  QByteArray out; int code = -1;
  result.error = run(snapshot.workdir, {"rebase", action == Continue ? "--continue" : action == Skip ? "--skip" : "--abort"}, out, &code,
      editorDir);
  if (!editorDir.isEmpty()) QFile::remove(QDir(editorDir).filePath("override-message"));
  result.output = QString::fromUtf8(out); result.changed = true;
  auto current = status(snapshot.workdir); result.state = current.state;
  if (result.error.isEmpty() && !current.ok()) result.error = current.error;
  const bool nextConflict = result.state.active && result.state.conflicts &&
      result.state.fingerprint != fresh.state.fingerprint;
  if (result.error.isEmpty() && code && !nextConflict) result.error = result.output;
  if (!result.state.active && fresh.state.owned && result.ok()) QDir(dir).removeRecursively();
  return result;
}
