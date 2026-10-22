// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "WorkingTreeFiles.h"
#include <QDir>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <QProcess>
#include <QProcessEnvironment>

namespace {
QString run(const QString &workdir, const QStringList &args, QByteArray *output,
            const QByteArray &input = {}) {
  QProcess process;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("GIT_OPTIONAL_LOCKS", "0");
  process.setProcessEnvironment(environment);
  process.setWorkingDirectory(workdir);
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill();
    process.waitForFinished();
    return QObject::tr("Git file inventory operation timed out.");
  }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
    auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return error.isEmpty() ? QObject::tr("Git file inventory operation failed.") : error;
  }
  if (output) *output = process.readAllStandardOutput();
  return {};
}
}

git::WorkingTreeInventory git::WorkingTreeFiles::scan(const QString &workdir,
                                                      bool includeIgnored) {
  WorkingTreeInventory result;
  QByteArray output;
  result.error = run(workdir, {"ls-files", "--cached", "--stage", "-v", "-z"}, &output);
  if (!result.error.isEmpty()) return result;
  QHash<QString, WorkingTreeFile> files;
  for (const auto &record : output.split('\0')) {
    if (record.isEmpty()) continue;
    const int tab = record.indexOf('\t');
    const auto header = record.left(tab).split(' ');
    if (tab < 0 || header.size() != 4 || header.first().size() != 1) {
      result.error = QObject::tr("Unexpected git ls-files output.");
      return result;
    }
    const auto path = QString::fromUtf8(record.mid(tab + 1));
    auto &file = files[path];
    file.path = path;
    file.tracked = true;
    file.stageZero |= header.last() == "0";
    const char tag = header.first().at(0);
    file.assumeUnchanged = tag >= 'a' && tag <= 'z';
    file.skipWorktree = tag == 'S' || tag == 's';
  }
  if (includeIgnored) {
    result.error = run(workdir, {"ls-files", "--others", "--ignored", "--exclude-standard", "-z"}, &output);
    if (!result.error.isEmpty()) return result;
    for (const auto &record : output.split('\0')) {
      if (record.isEmpty()) continue;
      WorkingTreeFile file;
      file.path = QString::fromUtf8(record);
      file.ignored = true;
      files.insert(file.path, file);
    }
  }
  result.files = files.values();
  std::sort(result.files.begin(), result.files.end(), [](const auto &a, const auto &b) {
    return a.path < b.path;
  });
  return result;
}

QString git::WorkingTreeFiles::setFlag(const QString &workdir, const QStringList &paths,
                                      Flag flag, bool enabled) {
  if (paths.isEmpty()) return QObject::tr("Select tracked files first.");
  const auto inventory = scan(workdir, false);
  if (!inventory.error.isEmpty()) return inventory.error;
  QSet<QString> tracked;
  for (const auto &file : inventory.files)
    if (file.stageZero) tracked.insert(file.path);
  QByteArray input;
  for (const auto &path : paths) {
    if (path.isEmpty() || path.contains(QChar::Null) || QDir::isAbsolutePath(path) ||
        QDir::cleanPath(path) != path || !tracked.contains(path))
      return QObject::tr("Index flags require tracked, non-conflicted files: %1").arg(path);
    input += path.toUtf8();
    input += '\0';
  }
  const auto option = flag == AssumeUnchanged ? "assume-unchanged" : "skip-worktree";
  return run(workdir, {"update-index", QString(enabled ? "--%1" : "--no-%1").arg(option),
                       "-z", "--stdin"}, nullptr, input);
}
