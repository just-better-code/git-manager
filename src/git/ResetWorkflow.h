// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git2/reset.h"
#include <QByteArray>
#include <QString>

namespace git {
struct ResetSnapshot {
  QString workdir, gitdir, indexPath, branch, head, target, targetRef;
  QByteArray headBytes, indexBytes, worktreeHash;
  bool indexExists = false;
  git_reset_t mode = GIT_RESET_MIXED;
};
struct ResetResult {
  ResetSnapshot snapshot;
  QString error;
  bool attempted = false;
  bool ok() const { return error.isEmpty(); }
};
class ResetWorkflow {
public:
  static ResetResult inspect(const QString &workdir, const QString &target,
                            git_reset_t mode, const QString &targetRef = {});
  static ResetResult apply(const ResetSnapshot &snapshot);
};
}
