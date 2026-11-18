// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QStringList>

namespace git {
struct BranchDeletionSnapshot {
  QString branch, oid, error;
  QStringList worktrees;
  QByteArray topology, contents;
  bool dirty = false;
};
struct BranchDeletionResult {
  QString error;
  bool changed = false;
};
class BranchDeletion {
public:
  static BranchDeletionSnapshot inspect(const QString &directory, const QString &branch);
  static BranchDeletionResult remove(const QString &directory,
      const BranchDeletionSnapshot &reviewed, bool removeWorktree = false,
      bool discardWorktreeChanges = false);
};
}
