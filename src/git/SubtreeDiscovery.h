// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "SubtreeWorkflow.h"
#include <QHash>
#include <QMetaType>
#include <QSet>
#include <atomic>
#include <memory>

namespace git {
class SubtreeDiscovery {
public:
  struct Result {
    QList<SubtreeWorkflow::Record> records;
    QHash<QString, QList<SubtreeWorkflow::Record>> refs;
    QHash<QString, QString> refObjectIds;
    QSet<QString> rootCommits;
    QString error;
    bool cacheHit = false, canceled = false;
  };
  static Result read(const QString &root,
      const std::shared_ptr<std::atomic_bool> &cancel = {});
  // Reads only the current native config/ref fingerprint; never walks history.
  static Result cached(const QString &root);
  struct SourceResult { QList<SubtreeWorkflow::Record> records; QString error; };
  static SourceResult source(const QString &root, const QString &commit,
      const std::shared_ptr<std::atomic_bool> &cancel = {});
};
}
Q_DECLARE_METATYPE(git::SubtreeWorkflow::Record)
Q_DECLARE_METATYPE(git::SubtreeWorkflow::Action)
