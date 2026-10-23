// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

namespace git {
class SubtreeWorkflow {
public:
  enum Action { Add, Pull, Split, Push };
  struct Record {
    QString prefix, remote, branch, localBranch, annotate;
    QByteArray splitId;
    bool squash = false;
  };
  struct Options {
    Action action = Add;
    QString prefix, remote, repository, branch, localBranch, annotate;
    bool squash = false, rejoin = true;
  };
  struct Snapshot {
    Options options;
    QString workdir, gitdir, commonDir, indexPath, remoteUrl;
    QByteArray headKey, indexBytes, config, prefixTree, localBranchId;
    bool createRemote = false;
  };
  struct Result {
    Snapshot snapshot;
    QString error, output;
    QByteArray splitId;
    bool changed = false, conflicts = false;
    bool ok() const { return error.isEmpty(); }
  };
  static QList<Record> list(const QString &workdir, QString *error = nullptr);
  static Result inspect(const QString &workdir, const Options &options);
  static Result execute(const Snapshot &snapshot);
};
}
