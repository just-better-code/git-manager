// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QProcessEnvironment>

namespace git {
class Repository;
class Signature;
struct CommitHookResult {
  QString error, output, message, messagePath;
};
class CommitHooks {
public:
  static CommitHookResult run(const Repository &repo, const QString &hook,
      const QStringList &args = {}, const QString &indexPath = {}, const QByteArray &input = {},
      const QProcessEnvironment &identity = {});
  static CommitHookResult prepare(const Repository &repo, const QString &message,
      const QString &indexPath = {}, const QString &source = QStringLiteral("message"),
      const QString &sourceCommit = {}, bool preCommit = true, const QProcessEnvironment &identity = {});
  static QProcessEnvironment identity(const Signature &author, const Signature &committer);
  static QString standaloneIndex(const Repository &repo, const QString &indexPath);
  static bool readIndexSnapshot(const QString &indexPath, QByteArray &bytes);
  static QString rewriteNotes(const Repository &repo, const QByteArray &mapping, const QString &indexPath);
};
}
