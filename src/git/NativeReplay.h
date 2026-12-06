// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QStringList>
namespace git {
struct NativeReplayEntry { QString id, subject; QStringList parents; int mainline = 0; };
struct NativeReplayState {
  QString workdir, gitdir, head, branch, originalHead, error;
  QList<NativeReplayEntry> entries;
  QByteArray fingerprint;
  bool active = false, reverting = false, noCommit = false, conflicts = false, sequencer = false;
  bool canKeepCurrent = false;
  bool segmented = false;
  QString segmentPhase, segmentHead;
  QStringList segment, remaining;
  int segmentMainline = 0;
  int mainline = 0;
};
struct NativeReplayResult {
  NativeReplayState state;
  QString error, output;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};
class NativeReplay {
public:
  enum Action { Continue, Abort, Skip, KeepCurrent };
  static bool isActive(const QString &workdir);
  static NativeReplayState inspect(const QString &workdir, bool reverting = false, const QStringList &ids = {});
  static NativeReplayResult start(const NativeReplayState &review, const QStringList &orderedIds, int mainline, bool noCommit);
  static NativeReplayResult resume(const NativeReplayState &review, Action action);
};
}
