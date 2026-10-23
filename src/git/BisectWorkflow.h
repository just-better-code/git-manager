// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QStringList>
#include <atomic>
#include <memory>

namespace git {
struct BisectSnapshot {
  QString workdir, gitdir, indexPath, head, branch, original, originalId, candidate, testingCommit;
  QString bad, firstBad, goodTerm = "good", badTerm = "bad", blockReason, resetReason;
  QStringList good, skipped, possibleBad;
  QByteArray fingerprint, sessionIdentity;
  QString log;
  bool active = false, noCheckout = false, found = false, ambiguous = false, checkoutNeeded = false, tryingCommit = false;
};
struct BisectResult {
  BisectSnapshot snapshot;
  QString error, output;
  bool attempted = false, stopped = false;
  int tests = 0, lastExit = -1;
  bool ok() const { return error.isEmpty(); }
};
class BisectWorkflow {
public:
  enum Action { Good, Bad, Skip, RetryCheckout, Reset };
  static BisectResult inspect(const QString &workdir);
  static BisectResult start(const BisectSnapshot &snapshot, const QString &good, const QString &bad);
  static BisectResult act(const BisectSnapshot &snapshot, Action action);
  static BisectResult tryCommit(const BisectSnapshot &snapshot, const QString &commit);
  static BisectResult run(const BisectSnapshot &snapshot, const QString &program, const QStringList &arguments,
                          const std::shared_ptr<std::atomic_bool> &stop = {});
};
}
