// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QString>
#include <QVector>
namespace git {
struct ConflictBlock {
  // Byte range includes the marker lines; source versions retain their exact bytes.
  int start = 0, length = 0;
  QByteArray ours, base, theirs;
  bool hasBase = false;
};
struct ConflictVersion {
  QByteArray bytes;
  QString mode = "100644";
  bool exists = false;
};
struct ConflictSolverSnapshot {
  QString workdir, path, indexPath;
  QByteArray head, symbolicHead, records;
  ConflictVersion base, ours, theirs, working;
  QString operationLabel, oursLabel, theirsLabel, baseLabel;
  int markerSize = 7;
};
class ConflictSolverState {
public:
  static QVector<ConflictBlock> conflictBlocks(const QByteArray &draft, int markerSize = 0);
  static QVector<ConflictBlock> conflictBlocks(const QByteArray &draft, const ConflictSolverSnapshot &snapshot);
  static bool hasConflictMarkers(const QByteArray &draft, int markerSize = 0);
  static QString load(const QString &workdir, const QString &path, ConflictSolverSnapshot &snapshot);
  static QString saveWorking(ConflictSolverSnapshot &snapshot, const ConflictVersion &result);
  static QString resolve(const ConflictSolverSnapshot &snapshot, const ConflictVersion &result);
};
}
