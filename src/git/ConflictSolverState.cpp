// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictSolverState.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, const QString &index = {}) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto &key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  process.setProcessEnvironment(env);
  process.start("git", QStringList{"-C", root} + args);
  if (!process.waitForStarted()) return process.errorString();
  process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) { process.kill(); process.waitForFinished(); return QObject::tr("Git operation timed out."); }
  out = process.readAllStandardOutput();
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
    const auto detail = QString::fromUtf8(process.readAllStandardError());
    return detail.isEmpty() ? QObject::tr("Git operation failed.") : detail;
  }
  return {};
}
QString gitPath(const QString &root, const QString &name) {
  QByteArray out;
  if (!run(root, {"rev-parse", "--path-format=absolute", "--git-path", name}, out).isEmpty()) return {};
  return QString::fromUtf8(out.trimmed());
}
QString commitDescription(const QString &root, const QString &revision) {
  QByteArray out;
  if (!run(root, {"show", "--no-patch", "--format=%h %s", revision, "--"}, out).isEmpty()) return {};
  const auto description = QString::fromUtf8(out.trimmed());
  QByteArray refs;
  if (run(root, {"for-each-ref", "--points-at=" + revision, "--format=%(refname:short)", "refs/heads", "refs/remotes", "refs/tags"}, refs).isEmpty()) {
    const auto names = QString::fromUtf8(refs.trimmed()).split('\n', Qt::SkipEmptyParts);
    if (names.size() == 1) return names.first() + " — " + description;
  }
  return description;
}
QJsonObject ownerRecord(const git::ConflictSolverSnapshot &s, const QString &name) {
  QFile file(gitPath(s.workdir, name));
  if (QFileInfo(file.fileName()).isSymLink() || !file.open(QIODevice::ReadOnly)) return {};
  return QJsonDocument::fromJson(file.readAll()).object();
}
bool matchesStage(const git::ConflictSolverSnapshot &s, const QString &treeish, int stage) {
  QByteArray expected;
  for (const auto &record : s.records.split('\0')) {
    const auto header = record.left(record.indexOf('\t')).split(' ');
    if (header.size() == 3 && header[2].toInt() == stage) expected = header[0] + ' ' + header[1];
  }
  QByteArray tree;
  if (!run(s.workdir, {"ls-tree", "-z", treeish, "--", s.path}, tree).isEmpty()) return false;
  if (expected.isEmpty()) return tree.isEmpty();
  const auto entry = tree.left(tree.indexOf('\t')).split(' ');
  return entry.size() == 3 && entry[0] + ' ' + entry[2] == expected;
}
int replayMainline(const git::ConflictSolverSnapshot &s, const QString &source) {
  const auto owner = ownerRecord(s, "git-manager-native-replay.json");
  if (owner.value("version").toInt() != 1) return 0;
  auto branch = QString::fromUtf8(s.symbolicHead.trimmed()); if (branch == "HEAD") branch.clear();
  if (owner.value("branch").toString() != branch ||
      (owner.value("noCommit").toBool() && owner.value("head").toString() != QString::fromLatin1(s.head.trimmed()))) return 0;
  bool selected = false;
  for (const auto &id : owner.value("commits").toArray()) selected |= id.toString() == source;
  if (!selected) return 0;
  if (owner.value("segmented").toBool()) {
    bool active = false;
    for (const auto &id : owner.value("segment").toArray()) active |= id.toString() == source;
    if (!active) return 0;
    return owner.value("entryMainlines").toObject().value(source).toInt(owner.value("segmentMainline").toInt());
  }
  return owner.value("mainline").toInt();
}
void sourceLabels(git::ConflictSolverSnapshot &s) {
  const auto head = commitDescription(s.workdir, QString::fromLatin1(s.head.trimmed()));
  auto branch = QString::fromUtf8(s.symbolicHead.trimmed());
  if (branch.startsWith("refs/heads/")) branch.remove(0, 11);
  const auto current = branch.isEmpty() || branch == "HEAD" || head.startsWith(branch + " — ") ? head : branch + " — " + head;
  s.operationLabel = QObject::tr("Conflict resolution");
  s.oursLabel = QObject::tr("Current version: %1").arg(current);
  s.theirsLabel = QObject::tr("Incoming version");
  s.baseLabel = QObject::tr("Common ancestor");
  if (!s.base.exists) s.baseLabel = QObject::tr("Common ancestor: file absent");
  else {
    for (const auto &record : s.records.split('\0')) {
      const auto header = record.left(record.indexOf('\t')).split(' ');
      if (header.size() == 3 && header[2] == "1") {
        s.baseLabel += QObject::tr(" — blob %1").arg(QString::fromLatin1(header[1].left(12)));
        break;
      }
    }
  }
  const auto rebaseMerge = gitPath(s.workdir, "rebase-merge");
  const auto rebaseApply = gitPath(s.workdir, "rebase-apply");
  if ((!rebaseMerge.isEmpty() && QFileInfo(rebaseMerge).isDir()) ||
      (!rebaseApply.isEmpty() && QFileInfo(rebaseApply).isDir())) {
    s.operationLabel = QObject::tr("Rebase");
    s.oursLabel = QObject::tr("Rebase target / current result: %1").arg(current);
    s.theirsLabel = QObject::tr("Replayed commit: %1").arg(commitDescription(s.workdir, "REBASE_HEAD"));
  } else {
    bool namedOperation = false;
    for (const auto &operation : {QString("MERGE_HEAD"), QString("CHERRY_PICK_HEAD"), QString("REVERT_HEAD")}) {
      QFile file(gitPath(s.workdir, operation));
      if (!file.open(QIODevice::ReadOnly)) continue;
      namedOperation = true;
      const auto oid = QString::fromLatin1(file.readAll().trimmed()).section('\n', 0, 0);
      const auto incoming = commitDescription(s.workdir, oid);
      if (operation == "MERGE_HEAD") {
        s.operationLabel = QObject::tr("Merge");
        s.theirsLabel = QObject::tr("Incoming commit: %1").arg(incoming);
      } else if (operation == "CHERRY_PICK_HEAD") {
        s.operationLabel = QObject::tr("Cherry-pick");
        s.theirsLabel = QObject::tr("Picked commit: %1").arg(incoming);
      } else {
        s.operationLabel = QObject::tr("Revert");
        const int mainline = replayMainline(s, oid);
        QByteArray raw;
        int parentCount = 0;
        if (run(s.workdir, {"cat-file", "commit", oid}, raw).isEmpty())
          for (const auto &line : raw.left(raw.indexOf("\n\n")).split('\n')) parentCount += line.startsWith("parent ");
        const auto parent = oid + "^" + QString::number(mainline > 0 ? mainline : 1);
        s.theirsLabel = (mainline > 0 || parentCount == 1) && matchesStage(s, parent, 3) ? QObject::tr("Reverted commit's parent: %1").arg(commitDescription(s.workdir, parent))
            : QObject::tr("Revert result source (selected parent)");
        s.baseLabel = QObject::tr("Commit being reverted: %1").arg(incoming);
      }
      break;
    }
    if (!namedOperation) {
      // A native --no-commit pick can stop without CHERRY_PICK_HEAD. Attribute
      // it only when the owned replay and actual conflict version agree.
      QFile owner(gitPath(s.workdir, "git-manager-native-replay.json"));
      if (!QFileInfo(owner.fileName()).isSymLink() && owner.open(QIODevice::ReadOnly)) {
        const auto manifest = QJsonDocument::fromJson(owner.readAll()).object();
        auto symbolic = QString::fromUtf8(s.symbolicHead.trimmed()); if (symbolic == "HEAD") symbolic.clear();
        const auto commits = manifest.value("commits").toArray();
        const bool segmented = manifest.value("segmented").toBool();
        const auto active = segmented ? manifest.value("segment").toArray() : commits;
        const auto segmentHead = segmented ? manifest.value("segmentHead").toString().toLatin1() : s.head.trimmed();
        if (manifest.value("version").toInt() == 1 && manifest.value("noCommit").toBool() && !manifest.value("reverting").toBool() &&
            manifest.value("head").toString() == QString::fromLatin1(s.head.trimmed()) && manifest.value("branch").toString() == symbolic) {
          QString source;
          QFile todo(gitPath(s.workdir, "sequencer/todo")), original(gitPath(s.workdir, "sequencer/head"));
          const bool sequencer = QFileInfo(gitPath(s.workdir, "sequencer")).isDir();
          if (sequencer && original.open(QIODevice::ReadOnly) && original.readAll().trimmed() == segmentHead && todo.open(QIODevice::ReadOnly)) {
            for (const auto &line : todo.readAll().split('\n')) {
              const auto command = line.trimmed(); if (command.isEmpty() || command.startsWith('#')) continue;
              const auto words = command.split(' '); if (words.size() >= 2 && words[0] == "pick") source = QString::fromLatin1(words[1]);
              break;
            }
          } else if (!sequencer && active.size() == 1) source = active[0].toString();
          else if (!sequencer && manifest.value("noCommitConflict").toBool()) source = manifest.value("noCommitSingleSource").toString();
          if (QRegularExpression("\\A[0-9a-f]{7,64}\\z").match(source).hasMatch()) {
            QByteArray full;
            if (run(s.workdir, {"rev-parse", "--verify", "--end-of-options", source + "^{commit}"}, full).isEmpty()) {
              source = QString::fromLatin1(full.trimmed()); bool selected = false;
              for (const auto &id : commits) selected |= id.toString() == source;
              bool activeSource = false;
              for (const auto &id : active) activeSource |= id.toString() == source;
              QByteArray incoming;
              for (const auto &record : s.records.split('\0')) {
                const auto header = record.left(record.indexOf('\t')).split(' ');
                if (header.size() == 3 && header[2] == "3") incoming = header[1];
              }
              QByteArray tree;
              const bool sourceTree = !incoming.isEmpty() && run(s.workdir, {"ls-tree", "-z", source, "--", s.path}, tree).isEmpty() &&
                  tree.left(tree.indexOf('\t')).split(' ').value(2) == incoming;
              bool nativeConflict = sequencer;
              if (!sequencer) {
                QFile message(gitPath(s.workdir, "MERGE_MSG")); QByteArray originalMessage;
                const bool matchingMessage = message.open(QIODevice::ReadOnly) && run(s.workdir, {"show", "--no-patch", "--format=%B", source, "--"}, originalMessage).isEmpty() &&
                    !originalMessage.trimmed().isEmpty() && message.readAll().startsWith(originalMessage.trimmed());
                const QByteArray trailer = QByteArray(s.markerSize, '>') + ' ';
                for (const auto &line : s.working.bytes.split('\n')) if (line.startsWith(trailer)) {
                  const auto markerId = line.mid(trailer.size()).split(' ').first();
                  if (markerId.size() >= 7 && source.toLatin1().startsWith(markerId)) nativeConflict = matchingMessage;
                }
              }
              if (selected && activeSource && sourceTree && nativeConflict && (!segmented || segmentHead == s.head.trimmed())) {
                s.operationLabel = QObject::tr("Cherry-pick (no commit)");
                s.oursLabel = QObject::tr("Current Index / applied result on: %1").arg(current);
                s.theirsLabel = QObject::tr("Picked commit: %1").arg(commitDescription(s.workdir, source));
                const int mainline = replayMainline(s, source);
                const auto parent = source + "^" + QString::number(mainline > 0 ? mainline : 1);
                if (matchesStage(s, parent, 1)) s.baseLabel = QObject::tr("Selected parent: %1").arg(commitDescription(s.workdir, parent));
              }
            }
          }
        }
      }
      if (s.operationLabel == QObject::tr("Conflict resolution")) {
        const auto owner = ownerRecord(s, "git-manager-historical-changes.json");
        const auto source = owner.value("source").toString(), base = owner.value("base").toString();
        auto branch = QString::fromUtf8(s.symbolicHead.trimmed()); if (branch == "HEAD") branch.clear();
        bool selected = false;
        for (const auto &path : owner.value("paths").toArray()) selected |= path.toString() == s.path;
        const auto phase = owner.value("phase").toString();
        const QRegularExpression oid("\\A[0-9a-f]{40}([0-9a-f]{24})?\\z");
        if (owner.value("version").toInt() == 1 && selected &&
            (phase == "applied" || phase == "conflicted" || phase == "partial") &&
            owner.value("targetHead").toString() == QString::fromLatin1(s.head.trimmed()) && owner.value("targetBranch").toString() == branch &&
            oid.match(source).hasMatch() && oid.match(base).hasMatch() && matchesStage(s, source, 3) && matchesStage(s, base, 1)) {
          s.operationLabel = QObject::tr("Apply Historical Changes");
          s.oursLabel = QObject::tr("Current Index / target result on: %1").arg(current);
          s.theirsLabel = QObject::tr("Source commit: %1").arg(commitDescription(s.workdir, source));
          const int mainline = owner.value("mainline").toInt();
          auto description = commitDescription(s.workdir, base);
          if (description.isEmpty()) description = base.left(12);
          s.baseLabel = mainline > 0 ? QObject::tr("Selected parent %1: %2").arg(mainline).arg(description)
                                    : QObject::tr("Selected base: %1").arg(description);
        }
      }
    }
  }
  if (!s.ours.exists) s.oursLabel += QObject::tr(" — file absent");
  if (!s.theirs.exists) s.theirsLabel += QObject::tr(" — file absent");
}
QString working(const git::ConflictSolverSnapshot &s, git::ConflictVersion &v) {
  const auto full = QDir(s.workdir).filePath(s.path);
  const auto info = QFileInfo(full);
  if (info.isSymLink() || (info.exists() && !info.isFile())) return QObject::tr("Symbolic links, directories and submodules cannot be edited in Conflict Solver.");
  const auto root = QDir(s.workdir).canonicalPath();
  if (root.isEmpty()) return QObject::tr("The repository directory no longer exists.");
  auto parent = QDir(root);
  const auto components = s.path.split('/');
  for (int i = 0; i + 1 < components.size(); ++i) {
    const QFileInfo component(parent.filePath(components[i]));
    if (component.isSymLink() || (component.exists() && !component.isDir()))
      return QObject::tr("A parent directory is a symbolic link or is no longer a directory.");
    parent = QDir(component.absoluteFilePath());
  }
  v.exists = info.exists();
  v.mode = info.isExecutable() ? "100755" : "100644";
  if (!v.exists) return {};
  QFile file(full);
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  v.bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString check(const git::ConflictSolverSnapshot &s) {
  QByteArray out;
  auto error = run(s.workdir, {"rev-parse", "HEAD"}, out);
  if (!error.isEmpty()) return error;
  if (out != s.head) return QObject::tr("HEAD changed. Reopen Conflict Solver before saving.");
  error = run(s.workdir, {"rev-parse", "--symbolic-full-name", "HEAD"}, out);
  if (!error.isEmpty()) return error;
  if (out != s.symbolicHead) return QObject::tr("The current branch changed. Reopen Conflict Solver before saving.");
  error = run(s.workdir, {"ls-files", "--stage", "-z", "--", s.path}, out);
  if (!error.isEmpty()) return error;
  if (out != s.records) return QObject::tr("The file's index entries changed. Reopen Conflict Solver before saving.");
  git::ConflictVersion current;
  error = working(s, current);
  if (!error.isEmpty()) return error;
  if (current.exists != s.working.exists || current.bytes != s.working.bytes || (current.exists && current.mode != s.working.mode))
    return QObject::tr("The working file changed outside Conflict Solver. Your draft is retained; reopen to compare the new file.");
  return {};
}
QString writeWorking(const git::ConflictSolverSnapshot &s, const git::ConflictVersion &v, QStringList *created = nullptr) {
  const auto full = QDir(s.workdir).filePath(s.path);
  if (!v.exists) return !QFile::exists(full) || QFile::remove(full) ? QString() : QObject::tr("Unable to remove the working file.");
  auto parent = QDir(s.workdir);
  const auto components = s.path.split('/');
  for (int i = 0; i + 1 < components.size(); ++i) {
    const auto next = parent.filePath(components[i]);
    const QFileInfo info(next);
    if (info.isSymLink() || (info.exists() && !info.isDir())) return QObject::tr("A parent directory changed before saving.");
    if (!info.exists()) {
      if (!parent.mkdir(components[i])) return QObject::tr("Unable to create the result's parent directory.");
      if (created) created->append(next);
    }
    parent = QDir(next);
  }
  AtomicSaveFile save(full);
  save.setDirectWriteFallback(false);
  const auto failedSave = [&] {
    const auto error = save.errorString();
    return error.isEmpty() ? QObject::tr("Unable to save the working file. The previous version was kept.") : error;
  };
  if (!save.open(QIODevice::WriteOnly)) return failedSave();
  auto permissions = save.permissions();
  const auto exec = QFileDevice::ExeOwner | QFileDevice::ExeUser | QFileDevice::ExeGroup | QFileDevice::ExeOther;
  permissions &= ~exec;
  if (v.mode == "100755") {
    permissions |= QFileDevice::ExeOwner | QFileDevice::ExeUser;
    if (permissions & QFileDevice::ReadGroup) permissions |= QFileDevice::ExeGroup;
    if (permissions & QFileDevice::ReadOther) permissions |= QFileDevice::ExeOther;
  }
  if (!save.setPermissions(permissions)) return failedSave();
  if (save.write(v.bytes) != v.bytes.size()) return failedSave();
  return save.commit() ? QString() : failedSave();
}
}

QVector<git::ConflictBlock> git::ConflictSolverState::conflictBlocks(const QByteArray &draft, int markerSize) {
  QVector<ConflictBlock> blocks;
  // Binary drafts require the explicit whole-source choices.
  if (draft.contains('\0')) return blocks;
  enum Phase { Outside, Ours, Base, Theirs } phase = Outside;
  ConflictBlock block;
  int width = 0, sourceStart = 0, depth = 0;
  bool invalid = false;
  for (int offset = 0; offset < draft.size();) {
    const int newline = draft.indexOf('\n', offset);
    const int next = newline < 0 ? int(draft.size()) : newline + 1;
    int end = newline < 0 ? int(draft.size()) : newline;
    if (end > offset && draft[end - 1] == '\r') --end;
    const int start = offset == 0 && draft.startsWith(QByteArray::fromHex("efbbbf")) ? 3 : offset;
    const char kind = start < end ? draft[start] : '\0';
    int count = 0;
    if (kind == '<' || kind == '|' || kind == '=' || kind == '>')
      while (start + count < end && draft[start + count] == kind) ++count;
    const bool plausibleWidth = phase == Outside ? (markerSize > 0 ? count == markerSize : count >= 7) : (count == width || count >= 7);
    const bool marker = plausibleWidth && count > 0 && (start + count == end ||
                        (kind != '=' && draft[start + count] == ' '));
    if (marker) {
      if (phase == Outside) {
        if (kind == '<') {
          block = {}; block.start = start;
          width = count; sourceStart = next; phase = Ours; depth = 1; invalid = false;
        }
      } else if (kind == '<') {
        ++depth; invalid = true;
      } else if (kind == '>') {
        if (--depth == 0) {
          if (!invalid && count == width && phase == Theirs) {
            block.theirs = draft.mid(sourceStart, offset - sourceStart);
            block.length = next - block.start;
            blocks.append(block);
          }
          phase = Outside;
        }
      } else if (depth == 1) {
        if (count != width) invalid = true;
        else if (kind == '|' && phase == Ours) {
          block.ours = draft.mid(sourceStart, offset - sourceStart);
          block.hasBase = true; sourceStart = next; phase = Base;
        } else if (kind == '=' && (phase == Ours || phase == Base)) {
          (phase == Ours ? block.ours : block.base) = draft.mid(sourceStart, offset - sourceStart);
          sourceStart = next; phase = Theirs;
        } else invalid = true;
      }
    }
    offset = next;
  }
  return blocks;
}

QVector<git::ConflictBlock> git::ConflictSolverState::conflictBlocks(const QByteArray &draft, const ConflictSolverSnapshot &snapshot) {
  auto blocks = conflictBlocks(draft, snapshot.markerSize);
  if (blocks.isEmpty()) return blocks;
  auto &last = blocks.last();
  if (last.start + last.length != draft.size()) return blocks;
  // Git must insert an EOL before a marker even when the source has no final EOL.
  // Remove only an exact source suffix: manual changes and following clean text stay intact.
  const auto restoreEof = [](QByteArray &choice, const ConflictVersion &source) {
    if (!source.exists || source.bytes.endsWith('\n') || !choice.endsWith('\n')) return;
    for (const int size : {2, 1}) {
      if (size == 2 && !choice.endsWith("\r\n")) continue;
      const auto candidate = choice.left(choice.size() - size);
      if (!candidate.isEmpty() && source.bytes.endsWith(candidate)) {
        choice = candidate;
        return;
      }
    }
  };
  restoreEof(last.ours, snapshot.ours);
  restoreEof(last.theirs, snapshot.theirs);
  if (last.hasBase) restoreEof(last.base, snapshot.base);
  return blocks;
}

bool git::ConflictSolverState::hasConflictMarkers(const QByteArray &draft, int markerSize) {
  for (int offset = 0; offset < draft.size();) {
    const int newline = draft.indexOf('\n', offset);
    const int next = newline < 0 ? int(draft.size()) : newline + 1;
    int end = newline < 0 ? int(draft.size()) : newline;
    if (end > offset && draft[end - 1] == '\r') --end;
    const int start = offset == 0 && draft.startsWith(QByteArray::fromHex("efbbbf")) ? 3 : offset;
    const char kind = start < end ? draft[start] : '\0';
    if (kind == '<' || kind == '|' || kind == '>') {
      int count = 0;
      while (start + count < end && draft[start + count] == kind) ++count;
      if (count >= 7 || (markerSize > 0 && count == markerSize &&
          (start + count == end || draft[start + count] == ' '))) return true;
    }
    offset = next;
  }
  return false;
}

QString git::ConflictSolverState::load(const QString &root, const QString &path, ConflictSolverSnapshot &s) {
  s = {};
  s.workdir = QDir(root).absolutePath(); s.path = path;
  if (path.isEmpty() || QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path || path == "." || path == ".." || path.startsWith("../") || path.contains(QChar('\0')) ||
      path.compare(".git", Qt::CaseInsensitive) == 0 || path.startsWith(".git/", Qt::CaseInsensitive))
    return QObject::tr("Invalid repository-relative file path.");
  QByteArray out;
  auto error = run(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return error;
  s.indexPath = QString::fromUtf8(out.trimmed());
  error = run(root, {"rev-parse", "HEAD"}, s.head);
  if (!error.isEmpty()) return error;
  error = run(root, {"rev-parse", "--symbolic-full-name", "HEAD"}, s.symbolicHead);
  if (!error.isEmpty()) return error;
  error = run(root, {"ls-files", "--stage", "-z", "--", path}, s.records);
  if (!error.isEmpty()) return error;
  bool conflicted = false;
  for (const auto &record : s.records.split('\0')) {
    if (record.isEmpty()) continue;
    const auto header = record.left(record.indexOf('\t')).split(' ');
    if (header.size() != 3) return QObject::tr("Invalid conflict index entry.");
    const int stage = header[2].toInt();
    if (stage < 1 || stage > 3) continue;
    conflicted = true;
    auto &v = stage == 1 ? s.base : stage == 2 ? s.ours : s.theirs;
    v.exists = true; v.mode = QString::fromLatin1(header[0]);
    if (v.mode != "100644" && v.mode != "100755") return QObject::tr("This conflict involves a symbolic link or submodule. Resolve its type using Git before editing text.");
    error = run(root, {"cat-file", "--filters", "--path=" + path, QString::fromLatin1(header[1])}, v.bytes);
    if (!error.isEmpty()) return error;
  }
  if (!conflicted) return QObject::tr("This file no longer has an unresolved index conflict.");
  QByteArray attributes;
  error = run(root, {"check-attr", "-z", "conflict-marker-size", "--", path}, attributes);
  if (!error.isEmpty()) return error;
  const auto fields = attributes.split('\0');
  if (fields.size() >= 3) {
    bool valid = false;
    const int size = fields[2].toInt(&valid);
    if (valid && size > 0) s.markerSize = size;
  }
  error = working(s, s.working);
  if (!error.isEmpty()) return error;
  sourceLabels(s);
  return check(s);
}

QString git::ConflictSolverState::saveWorking(ConflictSolverSnapshot &s, const ConflictVersion &v) {
  if (v.exists && v.mode != "100644" && v.mode != "100755") return QObject::tr("Unsupported result file type.");
  // Saving progress must not resolve the conflict or rewrite any index bytes.
  // Keep Git writers out while validating the same index/HEAD/Working baseline
  // used by the explicit resolution transaction.
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return QObject::tr("The index is locked by another Git operation.");
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  const auto error = check(s);
  if (!error.isEmpty()) return error;
  QStringList created;
  const auto cleanup = qScopeGuard([&] {
    for (auto it = created.crbegin(); it != created.crend(); ++it) QDir().rmdir(*it);
  });
  const auto saved = writeWorking(s, v, &created);
  if (!saved.isEmpty()) return saved;
  s.working = v;
  if (!v.exists) s.working.mode = "100644";
  return {};
}

QString git::ConflictSolverState::resolve(const ConflictSolverSnapshot &s, const ConflictVersion &v) {
  if (v.exists && v.mode != "100644" && v.mode != "100755") return QObject::tr("Unsupported result file type.");
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return QObject::tr("The index is locked by another Git operation.");
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  auto error = check(s);
  if (!error.isEmpty()) return error;
  QTemporaryFile alternate(QFileInfo(s.indexPath).dir().filePath("git-manager-conflict-XXXXXX"));
  QFile original(s.indexPath);
  if (!alternate.open() || !original.open(QIODevice::ReadOnly)) return QObject::tr("Unable to prepare a private index.");
  const auto originalBytes = original.readAll();
  if (original.error() != QFileDevice::NoError || alternate.write(originalBytes) != originalBytes.size()) return QObject::tr("Unable to copy the index.");
  const auto temp = alternate.fileName(); alternate.close();
  QByteArray out;
  error = run(s.workdir, {"update-index", "--force-remove", "--", s.path}, out, {}, temp);
  if (!error.isEmpty()) return error;
  if (v.exists) {
    error = run(s.workdir, {"hash-object", "-w", "--path=" + s.path, "--stdin"}, out, v.bytes);
    if (!error.isEmpty()) return error;
    const auto oid = QString::fromLatin1(out.trimmed());
    error = run(s.workdir, {"update-index", "--add", "--cacheinfo", v.mode, oid, s.path}, out, {}, temp);
    if (!error.isEmpty()) return error;
  }
  QFile changed(temp);
  if (!changed.open(QIODevice::ReadOnly)) return changed.errorString();
  const auto bytes = changed.readAll();
  if (changed.error() != QFileDevice::NoError) return changed.errorString();
  AtomicSaveFile save(s.indexPath);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(bytes) != bytes.size()) return save.errorString();
  error = check(s);
  if (!error.isEmpty()) return error;
  QStringList created;
  const auto cleanup = qScopeGuard([&] {
    for (auto it = created.crbegin(); it != created.crend(); ++it) QDir().rmdir(*it);
  });
  error = writeWorking(s, v, &created);
  if (!error.isEmpty()) return error;
  if (!save.commit()) {
    const auto rollback = writeWorking(s, s.working);
    return save.errorString() + (rollback.isEmpty() ? QString() : QObject::tr(" Working file rollback failed: %1").arg(rollback));
  }
  return {};
}
