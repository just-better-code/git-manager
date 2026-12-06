// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "Repository.h"
#include "Signature.h"

namespace git {
struct CommitScopeReview {
  QString workdir, gitdir, indexPath;
  QStringList paths;
  QByteArray headKey, tree, diff, indexBytes;
  QString error;
  bool amend = false;
};
class CommitScope {
public:
  static QString stageSelected(const Repository &repo, const QStringList &paths);
  static CommitScopeReview review(const Repository &repo, const QStringList &paths = {}, bool amend = false);
  static QString commit(const CommitScopeReview &review, const QString &message,
                        const Signature &author, const Signature &committer, bool amend = false,
                        QString *hookWarning = nullptr);
};
}
