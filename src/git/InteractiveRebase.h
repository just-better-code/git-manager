// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

namespace git {
struct InteractiveRebaseEntry {
  QString id, action = "pick", message;
  QString authorName, authorEmail, authorDate;
};
struct InteractiveRebasePlan {
  QString workdir, gitdir, branch, head, oldest, base;
  // Optional reviewed Pull target; ordinary interactive plans leave these empty.
  QString onto, upstreamRef;
  QByteArray pullConfig;
  QList<InteractiveRebaseEntry> entries;
  bool root = false, containsMerges = false, published = false;
};
struct InteractiveRebaseState {
  QString workdir, gitdir, branch, head, description, message, planWarning, sourceId, pauseKind, ownerNonce;
  QByteArray fingerprint;
  bool active = false, owned = false, conflicts = false, editPaused = false, canEditMessage = false;
  bool splitActive = false, splitMissing = false, stepPaused = false;
  int done = 0, total = 0;
};
struct InteractiveRebaseResult {
  InteractiveRebasePlan plan;
  InteractiveRebaseState state;
  QString output, error;
  bool changed = false;
  bool ok() const { return error.isEmpty(); }
};
class InteractiveRebase {
public:
  enum Action { Continue, Skip, Abort, Amend, Step, ContinueAnyway, RestoreSplit };
  static bool isActive(const QString &workdir);
  static InteractiveRebaseResult inspect(const QString &workdir, const QString &oldest);
  static InteractiveRebaseResult status(const QString &workdir);
  static InteractiveRebaseResult start(const InteractiveRebasePlan &snapshot,
      const QList<InteractiveRebaseEntry> &entries, bool acceptFlatten, bool acceptPublished);
  static InteractiveRebaseResult resume(const InteractiveRebaseState &snapshot, Action action,
                                       const QString &message = {});
};
}
