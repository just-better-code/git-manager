// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictSolverState.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QObject>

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
  QSaveFile save(full);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(v.bytes) != v.bytes.size()) return save.errorString();
  auto permissions = save.permissions();
  const auto exec = QFileDevice::ExeOwner | QFileDevice::ExeUser | QFileDevice::ExeGroup | QFileDevice::ExeOther;
  permissions &= ~exec;
  if (v.mode == "100755") {
    permissions |= QFileDevice::ExeOwner | QFileDevice::ExeUser;
    if (permissions & QFileDevice::ReadGroup) permissions |= QFileDevice::ExeGroup;
    if (permissions & QFileDevice::ReadOther) permissions |= QFileDevice::ExeOther;
  }
  save.setPermissions(permissions);
  return save.commit() ? QString() : save.errorString();
}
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
  error = working(s, s.working);
  return error.isEmpty() ? check(s) : error;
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
  QSaveFile save(s.indexPath);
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
