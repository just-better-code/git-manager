// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QString>

namespace git {
struct UndoLastCommitSnapshot {
  QString workdir, gitdir, branch, indexPath, headPath, summary, message;
  QByteArray head, parent, headBytes, indexBytes;
  bool indexExists = false;
  bool merge = false;
  bool hasStaging = false;
};
struct UndoLastCommitResult {
  UndoLastCommitSnapshot snapshot;
  QString error;
  QString recoveryPath;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};

class UndoLastCommit {
public:
  static UndoLastCommitResult inspect(const QString &workdir);
  static UndoLastCommitResult apply(const UndoLastCommitSnapshot &snapshot);
};
}
