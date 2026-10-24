// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once

#include <QObject>
#include <QStringList>

class RepositoryGroups : public QObject {
  Q_OBJECT
public:
  struct Group { QString id, name; QStringList paths; };
  explicit RepositoryGroups(QObject *parent = nullptr);
  const QList<Group> &groups() const { return mGroups; }
  QString create(const QString &name);
  bool rename(const QString &id, const QString &name);
  bool remove(const QString &id);
  bool addRepository(const QString &id, const QString &path);
  bool removeRepository(const QString &id, const QString &path);
  static QString normalizedPath(const QString &path);
  static RepositoryGroups *instance();
signals:
  void changed();
private:
  bool validName(const QString &name, const QString &except = {}) const;
  void store();
  QList<Group> mGroups;
};
