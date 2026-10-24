// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QFile>
#include <QStringList>
#include <QList>

namespace git {
struct StashWorkingFile {
  QString path;
  QByteArray bytes;
  QFile::Permissions permissions;
  bool exists = false;
  bool operator==(const StashWorkingFile &other) const {
    return path == other.path && bytes == other.bytes && permissions == other.permissions && exists == other.exists;
  }
};
struct SelectiveStashSnapshot {
  QString workdir, gitdir, indexPath;
  QStringList paths;
  QByteArray headKey, indexBytes, selectedIndex;
  QList<StashWorkingFile> working;
};
struct SelectiveStashResult {
  SelectiveStashSnapshot snapshot;
  QString error;
  QByteArray stashId;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};
class SelectiveStash {
public:
  static SelectiveStashResult inspect(const QString &workdir, const QStringList &paths);
  static SelectiveStashResult save(const SelectiveStashSnapshot &snapshot, const QString &message);
  static SelectiveStashResult rename(const QString &workdir, const QByteArray &stashId, const QString &message);
};
}
