// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QList>
#include <QStringList>

namespace git {
struct WorkingTreeFile {
  QString path;
  bool tracked = false;
  bool ignored = false;
  bool assumeUnchanged = false;
  bool skipWorktree = false;
  bool stageZero = false;
};
struct WorkingTreeInventory {
  QList<WorkingTreeFile> files;
  QString error;
};
class WorkingTreeFiles {
public:
  enum Flag { AssumeUnchanged, SkipWorktree };
  static WorkingTreeInventory scan(const QString &workdir, bool includeIgnored);
  // Changes index metadata only; empty string means success.
  static QString setFlag(const QString &workdir, const QStringList &paths,
                         Flag flag, bool enabled);
};
}
