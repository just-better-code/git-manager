// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QStringList>

namespace git {
struct MissingUpstreamBranch {
  QString name, oid, upstream, upstreamOid, remote, remoteRef, remoteUrl, warning;
  QByteArray fetchMappings, rawUrls, resolvedFetchUrl;
  bool pruned = false;
  bool advertisedMissing = false;
  bool unmerged = false;
};
struct BranchCleanupResult {
  QList<MissingUpstreamBranch> branches;
  QString error;
  bool removed = false;
};
class BranchCleanup {
public:
  static BranchCleanupResult inspect(const QString &workdir, const QString &remote,
      const QStringList &advertised = {}, bool advertisementKnown = false);
  static BranchCleanupResult remove(const QString &workdir, const MissingUpstreamBranch &branch,
      bool deleteUnmerged = false);
};
}
