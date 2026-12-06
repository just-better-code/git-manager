// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace git {
struct ReflogEntry {
  QString oid, source, action, actor, subject, sourcePath, privateRef;
  QDateTime time;
  QByteArray record;
  bool available = false;
};
struct ReflogSnapshot {
  QList<ReflogEntry> entries;
  QString error, warning;
  bool truncated = false;
};
struct ReflogResult { QString error; bool created = false; };
class ReflogRecovery {
public:
  static ReflogSnapshot inspect(const QString &directory, int perLogLimit = 500);
  static QString details(const QString &directory, const QString &oid, QString &error);
  static ReflogResult recover(const QString &directory, const ReflogEntry &reviewed, const QString &branch);
};
}
