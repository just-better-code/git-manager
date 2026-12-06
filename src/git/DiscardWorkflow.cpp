// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiscardWorkflow.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryFile>

namespace {
QProcessEnvironment environment(const QString &index = {}) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  return env;
}
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, bool optional = false, const QString &index = {}) {
  QProcess p;
  p.setProcessEnvironment(environment(index)); p.setWorkingDirectory(root); p.start("git", args);
  if (!p.waitForStarted(10000)) return p.errorString();
  p.write(input); p.closeWriteChannel();
  if (!p.waitForFinished(30000)) {
    p.kill(); p.waitForFinished(); return QObject::tr("Discard timed out. Review the current file state before retrying.");
  }
  out = p.readAllStandardOutput();
  if (p.exitStatus() == QProcess::NormalExit && (p.exitCode() == 0 || (optional && p.exitCode() == 1))) return {};
  const auto detail = QString::fromUtf8(p.readAllStandardError()).trimmed();
  return detail.isEmpty() ? QObject::tr("Git could not discard the selected changes.") : detail;
}
QString transactionCommand(QProcess &process, const QByteArray &instruction, const QByteArray &reply) {
  process.write(instruction + '\n');
  if (!process.waitForBytesWritten(10000)) return process.errorString();
  QByteArray response;
  while (!response.contains('\n')) {
    if (!process.waitForReadyRead(10000)) {
      const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
      return error.isEmpty() ? QObject::tr("Could not lock the reviewed branch and HEAD for Discard.") : error;
    }
    response += process.readAllStandardOutput();
  }
  return response.trimmed() == reply ? QString() : QObject::tr("Git did not confirm the Discard branch guard.");
}
bool validPath(const QString &path) {
  return !path.isEmpty() && !path.contains(QChar::Null) && !QDir::isAbsolutePath(path) &&
      QDir::cleanPath(path) == path && path != "." && path != ".." && !path.startsWith("../") &&
      path.compare(".git", Qt::CaseInsensitive) != 0 && !path.startsWith(".git/", Qt::CaseInsensitive);
}
QString signature(const QString &root, const QString &path, QByteArray &value) {
  QString parent = root;
  const auto parts = path.split('/');
  for (int i = 0; i + 1 < parts.size(); ++i) {
    parent = QDir(parent).filePath(parts[i]);
    if (QFileInfo(parent).isSymLink()) return QObject::tr("Cannot discard through a symbolic-link directory: %1").arg(path);
  }
  const auto absolute = QDir(root).filePath(path);
  const QFileInfo info(absolute);
  if (info.isSymLink()) value = "link:" + info.symLinkTarget().toUtf8();
  else if (!info.exists()) value = "missing";
  else if (!info.isFile()) return QObject::tr("The selected path is not a regular file: %1").arg(path);
  else {
    QFile file(absolute);
    if (!file.open(QIODevice::ReadOnly)) return file.errorString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return file.errorString();
    value = "file:" + QByteArray::number(info.permissions()) + ':' + hash.result();
  }
  return {};
}
}

git::DiscardSnapshot git::DiscardWorkflow::inspect(const QString &root, const QStringList &selection) {
  DiscardSnapshot s; s.root = QFileInfo(root).canonicalFilePath(); s.selection = selection;
  auto &error = s.error;
  if (s.root.isEmpty() || selection.isEmpty()) { error = QObject::tr("Select files to discard."); return s; }
  for (const auto &path : selection) if (!validPath(path)) {
    error = QObject::tr("Discard requires relative paths inside this repository."); return s;
  }
  QByteArray out;
  error = run(s.root, {"rev-parse", "--verify", "--quiet", "HEAD"}, out, {}, true);
  if (!error.isEmpty()) return s;
  s.hasHead = !out.trimmed().isEmpty(); s.head = out;
  error = run(s.root, {"symbolic-ref", "-q", "HEAD"}, out, {}, true);
  if (!error.isEmpty()) return s;
  s.head += '\0' + out;
  auto requested = selection;
  error = run(s.root, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--renames"}, out);
  if (!error.isEmpty()) return s;
  const auto statusEntries = out.split('\0');
  for (int i = 0; i < statusEntries.size(); ++i) {
    const auto &entry = statusEntries[i];
    if (!entry.left(2).contains('R') && !entry.left(2).contains('C')) continue;
    if (i + 1 >= statusEntries.size()) { error = QObject::tr("Incomplete rename information from Git."); return s; }
    const auto destination = QString::fromUtf8(entry.mid(3));
    const auto source = QString::fromUtf8(statusEntries[++i]);
    for (const auto &prefix : selection) {
      if (destination == prefix || destination.startsWith(prefix + '/') || source == prefix || source.startsWith(prefix + '/')) {
        requested << destination << source; break;
      }
    }
  }
  error = run(s.root, {"status", "--porcelain=v1", "-z", "--untracked-files=all", "--no-renames"}, out);
  if (!error.isEmpty()) return s;
  QSet<QString> trackedChanges;
  for (const auto &entry : out.split('\0')) {
    if (entry.isEmpty()) continue;
    const auto rawPath = entry.mid(3);
    const auto path = QString::fromUtf8(rawPath);
    bool selected = false;
    for (const auto &prefix : requested) if (path == prefix || path.startsWith(prefix + '/')) { selected = true; break; }
    if (!selected) continue;
    if (!validPath(path) || path.toUtf8() != rawPath) {
      error = QObject::tr("A selected filename cannot be represented safely."); return s;
    }
    s.paths << path;
    if (!entry.startsWith("??")) trackedChanges.insert(path);
  }
  s.paths.removeDuplicates(); s.paths.sort();
  if (s.paths.isEmpty()) { error = QObject::tr("The selected files have no changes to discard."); return s; }
  error = run(s.root, {"ls-files", "--stage", "-z"}, out);
  if (!error.isEmpty()) return s;
  for (const auto &entry : out.split('\0')) {
    const auto tab = entry.indexOf('\t');
    if (tab < 0) continue;
    const auto path = QString::fromUtf8(entry.mid(tab + 1));
    if (!s.paths.contains(path)) continue;
    if (entry.startsWith("160000 ")) {
      error = QObject::tr("Use the submodule Discard action for %1.").arg(path); return s;
    }
    s.index[path] += entry + '\0';
  }
  for (const auto &path : s.paths) {
    error = signature(s.root, path, s.working[path]);
    if (!error.isEmpty()) return s;
    if (trackedChanges.contains(path)) s.tracked << path;
    else s.added << path;
  }
  return s;
}

QString git::DiscardWorkflow::apply(const DiscardSnapshot &s) {
  if (!s.error.isEmpty()) return s.error;
  QByteArray out;
  auto error = run(s.root, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return error;
  const auto indexPath = QString::fromUtf8(out.trimmed());
  QFile lock(indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly))
    return QObject::tr("The index is locked by another Git operation. No changes were discarded.");
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });

  const auto headParts = s.head.split('\0');
  if (headParts.size() != 2) return QObject::tr("Invalid reviewed HEAD state.");
  const auto oid = headParts[0].trimmed();
  const auto branch = headParts[1].trimmed();
  if ((!s.hasHead && branch.isEmpty()) || branch.contains('\n') || branch.contains(' ') || branch.contains('\t'))
    return QObject::tr("The reviewed branch cannot be guarded safely.");
  QByteArray zero;
  if (!s.hasHead) {
    error = run(s.root, {"rev-parse", "--show-object-format"}, out);
    if (!error.isEmpty()) return error;
    zero = QByteArray(out.trimmed() == "sha256" ? 64 : 40, '0');
  }
  QProcess refs;
  refs.setProcessEnvironment(environment()); refs.setWorkingDirectory(s.root);
  refs.start("git", {"update-ref", "--no-deref", "--stdin"});
  if (!refs.waitForStarted(10000)) return refs.errorString();
  const auto releaseRefs = qScopeGuard([&] {
    if (refs.state() != QProcess::NotRunning) {
      refs.write("abort\n"); refs.closeWriteChannel();
      if (!refs.waitForFinished(1000)) { refs.kill(); refs.waitForFinished(); }
    }
  });
  error = transactionCommand(refs, "start", "start: ok");
  if (!error.isEmpty()) return error;
  const auto ref = branch.isEmpty() ? QByteArray("HEAD") : branch;
  refs.write(s.hasHead ? "update " + ref + ' ' + oid + ' ' + oid + '\n'
                      : "verify " + ref + ' ' + zero + '\n');
  error = transactionCommand(refs, "prepare", "prepare: ok");
  if (!error.isEmpty()) return error;
  // Git owns HEAD.lock as well as the current branch's lock. Re-read the
  // symbolic target after prepare to catch a switch before those locks existed.
  const auto current = inspect(s.root, s.selection);
  if (!current.error.isEmpty()) return current.error;
  if (current.head != s.head || current.paths != s.paths || current.index != s.index || current.working != s.working ||
      current.tracked != s.tracked || current.added != s.added)
    return QObject::tr("The selected files, staging or HEAD changed. Review Discard again; no changes were discarded.");
  QTemporaryFile alternate(QFileInfo(indexPath).dir().filePath("git-manager-discard-XXXXXX"));
  if (!alternate.open()) return alternate.errorString();
  const auto temporaryPath = alternate.fileName();
  const auto cleanup = qScopeGuard([&] { QFile::remove(temporaryPath + ".lock"); });
  QFile original(indexPath);
  if (original.exists()) {
    if (!original.open(QIODevice::ReadOnly)) return original.errorString();
    const auto bytes = original.readAll();
    if (original.error() != QFileDevice::NoError || alternate.write(bytes) != bytes.size())
      return QObject::tr("Unable to copy the index. No changes were discarded.");
    alternate.close();
  } else {
    alternate.close(); QFile::remove(temporaryPath);
    error = run(s.root, {"read-tree", "--empty"}, out, {}, false, temporaryPath);
    if (!error.isEmpty()) return error;
  }
  // Locks coordinate other Git processes, not arbitrary editors. Check bytes
  // immediately before the first working-tree write; later removals are checked
  // separately after native restore/filter processing.
  for (const auto &path : s.paths) {
    QByteArray value;
    error = signature(s.root, path, value);
    if (!error.isEmpty()) return error;
    if (value != s.working.value(path))
      return QObject::tr("A selected working file changed before Discard. No changes were discarded.");
  }
  QByteArray paths;
  for (const auto &path : s.tracked) paths += path.toUtf8() + '\0';
  if (!paths.isEmpty()) {
    const auto args = s.hasHead
        ? QStringList{"restore", "--source=" + QString::fromLatin1(oid), "--staged", "--worktree", "--pathspec-from-file=-", "--pathspec-file-nul"}
        : QStringList{"rm", "--cached", "-f", "--ignore-unmatch", "--pathspec-from-file=-", "--pathspec-file-nul"};
    error = run(s.root, args, out, paths, false, temporaryPath);
    if (!error.isEmpty()) return error + "\n\n" + QObject::tr("Discard did not finish. Working files may already have changed; the original index is retained. Review the current file state before retrying.");
    QFile changed(temporaryPath);
    if (!changed.open(QIODevice::ReadOnly)) return QObject::tr("Working files may have been discarded, but the private index could not be read. Original staging is retained.");
    const auto bytes = changed.readAll();
    AtomicSaveFile save(indexPath); save.setDirectWriteFallback(false);
    if (changed.error() != QFileDevice::NoError || !save.open(QIODevice::WriteOnly) || save.write(bytes) != bytes.size() || !save.commit())
      return QObject::tr("Working files may have been discarded, but the updated index could not be saved. Original staging is retained. Review the current file state before retrying.");
  }
  QStringList remove = s.added;
  if (!s.hasHead) remove += s.tracked;
  for (const auto &path : remove) {
    const auto absolute = QDir(s.root).filePath(path);
    const QFileInfo info(absolute);
    if (!info.exists() && !info.isSymLink()) continue;
    if (info.isDir()) {
      bool restoredDirectory = false;
      for (const auto &tracked : s.tracked)
        if (tracked.startsWith(path + '/')) { restoredDirectory = true; break; }
      if (restoredDirectory) continue;
    }
    QByteArray value;
    error = signature(s.root, path, value);
    if (!error.isEmpty()) return error + '\n' + QObject::tr("Discard stopped; earlier files may already have been discarded.");
    if (value != s.working.value(path))
      return QObject::tr("Discard stopped because %1 changed while other files were being restored. This file was kept; earlier files may already have been discarded.").arg(path);
    if (!QFile::remove(absolute)) return QObject::tr("Discard stopped while removing %1. Review the current file state; earlier files may already have been discarded.").arg(path);
  }
  error = transactionCommand(refs, "abort", "abort: ok");
  if (!error.isEmpty()) return error + '\n' + QObject::tr("Discard finished writing files. Review the current state before retrying.");
  refs.closeWriteChannel(); refs.waitForFinished(1000);
  return {};
}
