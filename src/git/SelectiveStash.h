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
  bool symbolicLink = false;
  quint32 mode = 0;
  bool operator==(const StashWorkingFile &other) const {
    return path == other.path && bytes == other.bytes && permissions == other.permissions && exists == other.exists &&
           symbolicLink == other.symbolicLink && mode == other.mode;
  }
};
struct SelectiveStashSnapshot {
  QString workdir, gitdir, indexPath;
  QStringList paths;
  QByteArray headKey, indexBytes, selectedIndex;
  QList<StashWorkingFile> working;
  bool allChanges = false;
};
struct StashApplySnapshot {
  QString workdir;
  QByteArray stashId, headKey, indexEntries, status;
  QList<StashWorkingFile> working;
};
struct SelectiveStashResult {
  SelectiveStashSnapshot snapshot;
  QString error;
  QByteArray stashId;
  bool changed = false;
  StashApplySnapshot applySnapshot;
  bool retryWithoutIndex = false;
  bool ok() const { return error.isEmpty(); }
};
class SelectiveStash {
public:
  static SelectiveStashResult inspectAll(const QString &workdir);
  static SelectiveStashResult inspect(const QString &workdir, const QStringList &paths);
  static SelectiveStashResult save(const SelectiveStashSnapshot &snapshot, const QString &message);
  static SelectiveStashResult apply(const QString &workdir, const QByteArray &stashId, bool pop = false, bool restoreIndex = true);
  static SelectiveStashResult inspectApply(const QString &workdir, const QByteArray &stashId);
  static SelectiveStashResult applyReviewed(const StashApplySnapshot &snapshot, bool pop = false, bool restoreIndex = true);
  static SelectiveStashResult rename(const QString &workdir, const QByteArray &stashId, const QString &message);
};
}
