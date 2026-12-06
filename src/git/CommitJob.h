// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "CommitScope.h"
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>

namespace git::CommitJob {
inline QJsonObject signature(const Signature &value) {
  return {{"name", value.name()}, {"email", value.email()}, {"date", value.date().toString(Qt::ISODateWithMs)}};
}
inline Signature signature(Repository &repo, const QJsonObject &value) {
  return repo.signature(value["name"].toString(), value["email"].toString(), QDateTime::fromString(value["date"].toString(), Qt::ISODateWithMs));
}
inline QJsonObject review(const CommitScopeReview &s) {
  return {{"workdir", s.workdir}, {"gitdir", s.gitdir}, {"indexPath", s.indexPath}, {"paths", QJsonArray::fromStringList(s.paths)},
      {"headKey", QString::fromLatin1(s.headKey.toBase64())}, {"tree", QString::fromLatin1(s.tree.toBase64())},
      {"diff", QString::fromLatin1(s.diff.toBase64())}, {"indexBytes", QString::fromLatin1(s.indexBytes.toBase64())},
      {"error", s.error}, {"amend", s.amend}};
}
inline CommitScopeReview review(const QJsonObject &value) {
  CommitScopeReview s;
  s.workdir = value["workdir"].toString(); s.gitdir = value["gitdir"].toString(); s.indexPath = value["indexPath"].toString();
  for (const auto &path : value["paths"].toArray()) s.paths << path.toString();
  s.headKey = QByteArray::fromBase64(value["headKey"].toString().toLatin1());
  s.tree = QByteArray::fromBase64(value["tree"].toString().toLatin1());
  s.diff = QByteArray::fromBase64(value["diff"].toString().toLatin1());
  s.indexBytes = QByteArray::fromBase64(value["indexBytes"].toString().toLatin1());
  s.error = value["error"].toString(); s.amend = value["amend"].toBool();
  return s;
}
}
