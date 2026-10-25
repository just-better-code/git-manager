// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiscardWorkflow.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSet>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, bool optional = false) {
  QProcess p;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  p.setProcessEnvironment(env); p.setWorkingDirectory(root); p.start("git", args);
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
  const auto current = inspect(s.root, s.selection);
  if (!current.error.isEmpty()) return current.error;
  if (current.head != s.head || current.paths != s.paths || current.index != s.index || current.working != s.working ||
      current.tracked != s.tracked || current.added != s.added)
    return QObject::tr("The selected files, staging or HEAD changed. Review Discard again; no changes were discarded.");
  QByteArray paths, out;
  for (const auto &path : s.tracked) paths += path.toUtf8() + '\0';
  if (!paths.isEmpty()) {
    const auto args = s.hasHead
        ? QStringList{"restore", "--source=HEAD", "--staged", "--worktree", "--pathspec-from-file=-", "--pathspec-file-nul"}
        : QStringList{"rm", "--cached", "-f", "--ignore-unmatch", "--pathspec-from-file=-", "--pathspec-file-nul"};
    const auto error = run(s.root, args, out, paths);
    if (!error.isEmpty()) return error + "\n\n" + QObject::tr("Discard did not finish. Review the current file state before retrying.");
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
    if (!QFile::remove(absolute)) return QObject::tr("Discard stopped while removing %1. Review the current file state; earlier files may already have been discarded.").arg(path);
  }
  return {};
}
