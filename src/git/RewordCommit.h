// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

namespace git {
struct RewordCommitSnapshot {
  QString workdir, gitdir, branch, selected, head, indexPath, message;
  QByteArray headBytes, indexBytes, working, refs, config, shallow;
  QList<QByteArray> commits;
  bool indexExists = false, published = false, signatures = false;
};
struct RewordCommitResult {
  RewordCommitSnapshot snapshot;
  QString error, output, message, backupRef;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};
class RewordCommit {
public:
  static RewordCommitResult inspect(const QString &workdir, const QString &selected);
  static RewordCommitResult apply(const RewordCommitSnapshot &snapshot, const QString &message,
                                 bool acceptPublished = false, bool acceptSignatures = false);
};
}
