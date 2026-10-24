// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "RepositoryGroups.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSet>
#include <QUuid>

RepositoryGroups::RepositoryGroups(QObject *parent) : QObject(parent) {
  QSettings settings;
  const int count = settings.beginReadArray("repositories/groups");
  QSet<QString> ids;
  for (int i = 0; i < count; ++i) {
    settings.setArrayIndex(i);
    Group group{settings.value("id").toString(), settings.value("name").toString().trimmed(), {}};
    if (group.id.isEmpty() || ids.contains(group.id) || !validName(group.name)) continue;
    ids.insert(group.id);
    for (const auto &path : settings.value("paths").toStringList()) {
      const auto normalized = normalizedPath(path);
      if (!normalized.isEmpty() && !group.paths.contains(normalized)) group.paths << normalized;
    }
    mGroups << group;
  }
  settings.endArray();
}

QString RepositoryGroups::normalizedPath(const QString &path) {
  if (path.isEmpty()) return {};
  const QFileInfo info(path);
  const auto canonical = info.canonicalFilePath();
  return canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
}

bool RepositoryGroups::validName(const QString &name, const QString &except) const {
  if (name.trimmed().isEmpty()) return false;
  for (const auto &group : mGroups)
    if (group.id != except && group.name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) return false;
  return true;
}

QString RepositoryGroups::create(const QString &name) {
  if (!validName(name)) return {};
  const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  mGroups << Group{id, name.trimmed(), {}};
  store();
  return id;
}

bool RepositoryGroups::rename(const QString &id, const QString &name) {
  if (!validName(name, id)) return false;
  for (auto &group : mGroups) if (group.id == id) {
    group.name = name.trimmed(); store(); return true;
  }
  return false;
}

bool RepositoryGroups::remove(const QString &id) {
  for (int i = 0; i < mGroups.size(); ++i) if (mGroups[i].id == id) {
    mGroups.removeAt(i); store(); return true;
  }
  return false;
}

bool RepositoryGroups::addRepository(const QString &id, const QString &path) {
  const auto normalized = normalizedPath(path);
  if (normalized.isEmpty()) return false;
  for (auto &group : mGroups) if (group.id == id) {
    for (const auto &existing : group.paths)
      if (normalizedPath(existing) == normalized) return false;
    group.paths << normalized; store(); return true;
  }
  return false;
}

bool RepositoryGroups::removeRepository(const QString &id, const QString &path) {
  for (auto &group : mGroups) if (group.id == id) {
    bool removed = false;
    const auto normalized = normalizedPath(path);
    for (int i = group.paths.size() - 1; i >= 0; --i)
      if (normalizedPath(group.paths[i]) == normalized) { group.paths.removeAt(i); removed = true; }
    if (!removed) return false;
    store(); return true;
  }
  return false;
}

void RepositoryGroups::store() {
  QSettings settings;
  settings.remove("repositories/groups");
  settings.beginWriteArray("repositories/groups", mGroups.size());
  for (int i = 0; i < mGroups.size(); ++i) {
    settings.setArrayIndex(i);
    const auto &group = mGroups[i];
    settings.setValue("id", group.id);
    settings.setValue("name", group.name);
    settings.setValue("paths", group.paths);
  }
  settings.endArray();
  emit changed();
}

RepositoryGroups *RepositoryGroups::instance() {
  static auto groups = new RepositoryGroups(qApp);
  return groups;
}
