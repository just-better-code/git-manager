// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "InteractiveRebase.h"
#include <QStringList>

namespace git {
struct PullRebasePlan {
  InteractiveRebasePlan rebase;
  QByteArray config;
  QString error, fallback, recoveryRef;
  QStringList equivalent, unique;
  bool diverged = false;
  bool offered() const { return error.isEmpty() && fallback.isEmpty() && !equivalent.isEmpty(); }
};
class PullRebase {
public:
  static PullRebasePlan inspect(const QString &workdir);
  static QString validate(const PullRebasePlan &snapshot);
  static InteractiveRebaseResult start(const PullRebasePlan &snapshot);
};
}
