// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QDir>
#include <QFileInfo>

namespace git {
inline bool hasPendingApplicationOperation(const QString &gitdir) {
  for (const auto name : {"git-manager-native-replay.json", "git-manager-historical-changes.json"}) {
    const QFileInfo marker(QDir(gitdir).filePath(name));
    if (marker.exists() || marker.isSymLink()) return true;
  }
  return false;
}
}
