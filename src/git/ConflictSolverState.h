// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QString>
namespace git {
struct ConflictVersion {
  QByteArray bytes;
  QString mode = "100644";
  bool exists = false;
};
struct ConflictSolverSnapshot {
  QString workdir, path, indexPath;
  QByteArray head, symbolicHead, records;
  ConflictVersion base, ours, theirs, working;
};
class ConflictSolverState {
public:
  static QString load(const QString &workdir, const QString &path, ConflictSolverSnapshot &snapshot);
  static QString resolve(const ConflictSolverSnapshot &snapshot, const ConflictVersion &result);
};
}
