// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QStringList>

namespace git {
struct BisectSnapshot {
  QString workdir, gitdir, indexPath, head, branch, original, originalId, candidate;
  QString bad, firstBad, goodTerm = "good", badTerm = "bad", blockReason, resetReason;
  QStringList good, skipped, possibleBad;
  QByteArray fingerprint;
  QString log;
  bool active = false, noCheckout = false, found = false, ambiguous = false, checkoutNeeded = false;
};
struct BisectResult {
  BisectSnapshot snapshot;
  QString error, output;
  bool attempted = false;
  bool ok() const { return error.isEmpty(); }
};
class BisectWorkflow {
public:
  enum Action { Good, Bad, Skip, RetryCheckout, Reset };
  static BisectResult inspect(const QString &workdir);
  static BisectResult start(const BisectSnapshot &snapshot, const QString &good, const QString &bad);
  static BisectResult act(const BisectSnapshot &snapshot, Action action);
};
}
