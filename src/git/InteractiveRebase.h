// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace git {
struct InteractiveRebaseEntry {
  QString id, action = "pick", message;
  QString authorName, authorEmail, authorDate;
  bool merge = false;
  QStringList parents;
};
struct InteractiveRebasePlan {
  QString workdir, gitdir, branch, head, oldest, base;
  // Optional reviewed Pull target; ordinary interactive plans leave these empty.
  QString onto, upstreamRef;
  // Generic target expressions are re-resolved before starting. Pull keeps its
  // separate upstream/config snapshot and does not use these fields.
  QString ontoRef, rangeBaseRef;
  QByteArray pullConfig;
  QList<InteractiveRebaseEntry> entries;
  bool root = false, containsMerges = false, published = false;
  bool dirty = false;
};
struct InteractiveRebaseState {
  QString workdir, gitdir, branch, head, description, message, planWarning, sourceId, pauseKind, ownerNonce;
  QString savedChanges;
  QByteArray fingerprint;
  bool active = false, owned = false, conflicts = false, editPaused = false, canEditMessage = false;
  bool splitActive = false, splitMissing = false, stepPaused = false;
  bool mergePaused = false;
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
  static InteractiveRebaseResult inspect(const QString &workdir, const QString &oldest, bool allowDirty = false,
      const QString &onto = {}, const QString &base = {});
  static InteractiveRebaseResult status(const QString &workdir);
  static InteractiveRebaseResult start(const InteractiveRebasePlan &snapshot,
      const QList<InteractiveRebaseEntry> &entries, bool acceptFlatten, bool acceptPublished);
  static InteractiveRebaseResult startWithStash(const InteractiveRebasePlan &snapshot,
      const QList<InteractiveRebaseEntry> &entries, bool acceptFlatten, bool acceptPublished);
  static InteractiveRebaseResult restoreChanges(const QString &workdir);
  static InteractiveRebaseResult keepSavedStash(const QString &workdir);
  static InteractiveRebaseResult resume(const InteractiveRebaseState &snapshot, Action action,
                                       const QString &message = {});
};
}
