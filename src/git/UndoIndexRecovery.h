// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QStringList>

namespace git {
struct UndoIndexBackup {
  QString path;
  QDateTime modified;
  qint64 size = 0;
};
struct UndoIndexRecoveryEntry {
  QString path, currentId, savedId;
  quint32 currentMode = 0, savedMode = 0;
  quint16 currentFlags = 0, savedFlags = 0, currentExtended = 0, savedExtended = 0;
  bool currentExists = false, savedExists = false;
};
struct UndoIndexRecoverySnapshot {
  QString workdir, gitdir, indexPath, backupPath;
  QByteArray headKey, backupHash;
  QList<UndoIndexRecoveryEntry> entries;
};
struct UndoIndexRecoveryResult {
  QList<UndoIndexBackup> backups;
  UndoIndexRecoverySnapshot snapshot;
  QString preview, error;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};

class UndoIndexRecovery {
public:
  static UndoIndexRecoveryResult list(const QString &workdir);
  static UndoIndexRecoveryResult inspect(const QString &workdir, const QString &backupPath);
  static UndoIndexRecoveryResult preview(const UndoIndexRecoverySnapshot &snapshot, const QString &path);
  static UndoIndexRecoveryResult restore(const UndoIndexRecoverySnapshot &snapshot, const QStringList &paths);
};
}
