// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QFile>
#include <QStringList>
#include <QList>
namespace git {
struct WorkingFileSnapshot {
  QString workdir, path, indexPath;
  QByteArray headKey, indexRecord, working, attributes;
  QFile::Permissions permissions;
  bool tracked = false, binaryAttribute = false;
};
struct WorkingFileResult {
  WorkingFileSnapshot snapshot;
  QString error;
  QStringList changedPaths;
  QString recoveryPath;
  QString failedPath;
  bool ok() const { return error.isEmpty(); }
};
class WorkingFileOperations {
public:
  enum LineEnding { LF, CRLF };
  static WorkingFileResult inspect(const QString &workdir, const QString &path);
  static WorkingFileResult move(const WorkingFileSnapshot &snapshot, const QString &target);
  static WorkingFileResult fixLineEndings(const QList<WorkingFileSnapshot> &snapshots, LineEnding ending);
  static bool convertedLineEndings(const WorkingFileSnapshot &snapshot, LineEnding ending,
                                    QByteArray &converted, QString &error);
};
}
