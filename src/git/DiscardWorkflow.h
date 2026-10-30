// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QMap>
#include <QStringList>

namespace git {
struct DiscardSnapshot {
  QString root, error;
  QStringList selection, paths, tracked, added;
  QByteArray head;
  QMap<QString, QByteArray> index, working;
  bool hasHead = false;
};
class DiscardWorkflow {
public:
  static DiscardSnapshot inspect(const QString &root, const QStringList &selection);
  // Returns an error on refusal or partial failure. Only reviewed literal paths
  // may be restored or deleted; unrelated index and working content are kept.
  // Cooperates with Git's index/HEAD/ref locks. Arbitrary editors do not obey
  // those locks: selected working bytes are rechecked before each write phase,
  // and a partial working-tree failure is reported explicitly.
  static QString apply(const DiscardSnapshot &snapshot);
};
}
