// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QStringList>

namespace git {
struct HistoricalPathState {
  QString path;
  QByteArray indexRecords, bytes;
  quint32 mode = 0;
  bool exists = false, symbolicLink = false;
  bool operator==(const HistoricalPathState &other) const {
    return path == other.path && indexRecords == other.indexRecords && bytes == other.bytes &&
        mode == other.mode && exists == other.exists && symbolicLink == other.symbolicLink;
  }
};
struct HistoricalChangesReview {
  QString workdir, gitdir, indexPath, source, base, targetBranch, targetHead, error;
  QStringList paths, parents;
  QByteArray headKey, patch;
  QList<HistoricalPathState> files;
  int mainline = 0;
  bool ok() const { return error.isEmpty(); }
};
struct HistoricalChangesPending {
  bool active = false;
  QString workdir, markerPath, session, phase, source, base, targetBranch, targetHead, error;
  QStringList paths;
  QByteArray headKey;
  QList<HistoricalPathState> original, current;
  bool hasConflicts = false;
  bool ok() const { return error.isEmpty(); }
};
struct HistoricalChangesResult {
  enum Status { Refused, NoChanges, Applied, Conflicted, Partial, Completed, Aborted };
  Status status = Refused;
  QString error;
  QStringList paths;
  bool changed = false;
  HistoricalChangesPending recovery;
  bool ok() const { return error.isEmpty(); }
};
class HistoricalChanges {
public:
  static HistoricalChangesReview inspect(const QString &workdir, const QString &source,
                                         const QStringList &paths, int mainline = 0);
  static HistoricalChangesResult apply(const HistoricalChangesReview &review);
  static HistoricalChangesPending pending(const QString &workdir);
  // Both operations require a freshly reviewed CURRENT owned state. Abort
  // restores original owned paths only; Complete retains their staged result.
  static HistoricalChangesResult abort(const HistoricalChangesPending &review);
  static HistoricalChangesResult complete(const HistoricalChangesPending &review);
};
}
