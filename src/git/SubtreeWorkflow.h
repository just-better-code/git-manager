// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

namespace git {
class SubtreeWorkflow {
public:
  enum Action { Add, Pull, Split, Push, Merge, CherryPick };
  struct Record {
    QString prefix, remote, branch, localBranch, annotate;
    QByteArray splitId;
    bool squash = false;
  };
  struct Options {
    Action action = Add;
    QString prefix, remote, repository, branch, localBranch, annotate;
    QString target;
    bool squash = false, rejoin = true;
    bool noCommit = false, squashMerge = false;
  };
  struct Snapshot {
    Options options;
    QString workdir, gitdir, commonDir, indexPath, remoteUrl;
    QByteArray headKey, indexBytes, config, prefixTree, localBranchId;
    QByteArray targetId, targetTree, squashBaseId, squashBaseSplit;
    bool createRemote = false;
  };
  struct Result {
    Snapshot snapshot;
    QString error, output;
    QByteArray splitId;
    bool changed = false, conflicts = false, pending = false;
    bool ok() const { return error.isEmpty(); }
  };
  static QList<Record> list(const QString &workdir, QString *error = nullptr);
  static Result inspect(const QString &workdir, const Options &options);
  static Result execute(const Snapshot &snapshot);
  struct Pending {
    QString workdir, gitdir, commonDir, kind, prefix, source, mergeTarget, error;
    QByteArray headKey, marker;
    bool active = false, finished = false;
  };
  static Pending pending(const QString &workdir);
  static QString clearPending(const QString &workdir);
  static Result abort(const Pending &snapshot);
};
}
