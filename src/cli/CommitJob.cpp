// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "git/CommitJob.h"
#include "git/Commit.h"
#include "git/Reference.h"
#include "git/NativeReplay.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include "util/AtomicSaveFile.h"
#include <cstdio>
#include <git2/errors.h>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  if (app.arguments().contains("--version")) { std::printf("Git Manager commit job %s\n", GITTYUP_VERSION); return 0; }
  if (app.arguments().size() != 3) return 2;
  QFile requestFile(app.arguments()[1]);
  if (!requestFile.open(QIODevice::ReadOnly)) return 2;
  const auto request = QJsonDocument::fromJson(requestFile.readAll()).object();
  git::Repository::init();
  QJsonObject result;
  {
    auto repo = git::Repository::open(request["workdir"].toString());
    QString error, warning;
    if (!repo.isValid()) error = QObject::tr("Could not reopen the repository for the commit job.");
    if (error.isEmpty()) {
      QFile head(repo.dir().filePath("HEAD")), index(repo.dir().filePath("index"));
      const auto current = repo.head();
      if (!head.open(QIODevice::ReadOnly) || head.readAll() != QByteArray::fromBase64(request["rawHead"].toString().toLatin1()) ||
          (current.isValid() ? current.target().id().toString() : QString()) != request["headOid"].toString() ||
          index.exists() != request["indexExists"].toBool() ||
          (index.exists() && (!index.open(QIODevice::ReadOnly) || index.readAll() != QByteArray::fromBase64(request["indexBytes"].toString().toLatin1()))) ||
          int(repo.state()) != request["state"].toInt())
        error = QObject::tr("HEAD, staging or the operation state changed before the commit job started. Review the commit again.");
      const auto author = git::CommitJob::signature(repo, request["author"].toObject());
      const auto committer = git::CommitJob::signature(repo, request["committer"].toObject());
      const auto operation = request["operation"].toString();
      if (error.isEmpty() && git::NativeReplay::isActive(repo.workdir().path())) error = QObject::tr("Finish the active cherry-pick or revert before committing.");
      if (error.isEmpty()) {
        if (operation == "selected") {
          error = git::CommitScope::commit(git::CommitJob::review(request["review"].toObject()), request["message"].toString(), author, committer,
              request["review"].toObject()["amend"].toBool(), &warning);
        } else if (operation == "amend") {
          const auto original = repo.lookupCommit(request["amendOid"].toString());
          if (!original.isValid() || !repo.amend(original, author, committer, request["message"].toString(), &warning)) {
            const auto last = git_error_last(); error = last && last->message ? QString::fromUtf8(last->message) : QObject::tr("Amend failed.");
          }
        } else if (operation == "commit") {
          git::AnnotatedCommit upstream;
          const auto oid = request["upstream"].toString();
          if (!oid.isEmpty()) {
            const auto commit = repo.lookupCommit(oid);
            if (!commit.isValid()) error = QObject::tr("The reviewed merge parent is unavailable.");
            else upstream = commit.annotatedCommit();
          }
          if (error.isEmpty() && !repo.commit(author, committer, request["message"].toString(), upstream, &warning).isValid()) {
            const auto last = git_error_last(); error = last && last->message ? QString::fromUtf8(last->message) : QObject::tr("Commit failed.");
          }
        } else error = QObject::tr("Unknown commit operation.");
      }
      result["head"] = repo.head().isValid() ? repo.head().target().id().toString() : QString();
    }
    result["error"] = error; result["warning"] = warning;
  }
  git::Repository::shutdown();
  AtomicSaveFile resultFile(app.arguments()[2]);
  const auto bytes = QJsonDocument(result).toJson(QJsonDocument::Compact);
  if (!resultFile.open(QIODevice::WriteOnly) || resultFile.write(bytes) != bytes.size() || !resultFile.commit()) return 2;
  return 0;
}
