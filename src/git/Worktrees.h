// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QStringList>

namespace git {
struct WorktreeInfo {
  QString path, branch, oid, locked, prunable;
  bool main = false, current = false, bare = false;
};
struct WorktreeList {
  QList<WorktreeInfo> entries;
  QMap<QString, QString> branches;
  QByteArray topology;
  QString error;
};
struct WorktreeReview {
  WorktreeInfo entry;
  QByteArray topology, status;
  QString error;
};
struct WorktreePruneReview {
  QByteArray topology, preview;
  QString error;
};
struct WorktreeResult {
  QString error, path;
  bool changed = false;
};
class Worktrees {
public:
  enum CreateMode { ExistingBranch, NewBranch, Detached };
  static WorktreeList list(const QString &directory);
  static WorktreeResult create(const QString &directory, const QString &path,
      CreateMode mode, const QString &branch, const QString &start);
  static WorktreeResult keepCommit(const QString &directory, const QString &commit, const QString &branch);
  static WorktreeReview inspectRemoval(const QString &directory, const QString &path);
  static WorktreeResult remove(const QString &directory, const WorktreeReview &reviewed);
  static WorktreePruneReview inspectPrune(const QString &directory);
  static WorktreeResult prune(const QString &directory, const WorktreePruneReview &reviewed);
};
}
