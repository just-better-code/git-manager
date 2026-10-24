//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "RepositoryWatcher.h"
#include "git/Reference.h"
#include "git/Index.h"
#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

constexpr int kDefaultDebounceMsec = 2000;

RepositoryWatcher::RepositoryWatcher(const git::Repository &repo,
                                     QObject *parent)
    : QObject(parent), mRepo(repo) {
  // The timer has to run on the main thread.
  mTimer.setInterval(kDefaultDebounceMsec);
  mTimer.setSingleShot(true);
  connect(&mTimer, &QTimer::timeout, repo.notifier(),
          &git::RepositoryNotifier::workdirChanged);

  // Worktree watchers deliberately skip .git. Watch only repository metadata
  // here: objects, logs and application caches must not cause refresh loops.
  mCommonDir = repo.dir().absolutePath();
  QFile common(repo.dir().filePath("commondir"));
  if (common.open(QIODevice::ReadOnly))
    mCommonDir = QDir::cleanPath(repo.dir().absoluteFilePath(QString::fromUtf8(common.readAll()).trimmed()));
  mGitTimer.setSingleShot(true);
  mGitTimer.setInterval(kDefaultDebounceMsec);
  auto changed = [this] { mGitTimer.start(); };
  connect(&mGitWatcher, &QFileSystemWatcher::fileChanged, this, changed);
  connect(&mGitWatcher, &QFileSystemWatcher::directoryChanged, this, changed);
  connect(&mGitTimer, &QTimer::timeout, this, [this] {
    updateGitWatches(); // Git normally replaces index/refs by atomic rename.
    const auto fingerprint = gitFingerprint();
    if (fingerprint == mGitFingerprint) return;
    mGitFingerprint = fingerprint;
    mRepo.index().read();
    emit mRepo.notifier()->referenceUpdated(mRepo.head(), true);
  });
  updateGitWatches();
  mGitFingerprint = gitFingerprint();
}

void RepositoryWatcher::setDebounceInterval(int msec) {
  mTimer.setInterval(msec);
  mGitTimer.setInterval(msec);
}

void RepositoryWatcher::cancelPendingNotification() {
  mTimer.stop();
  mGitTimer.stop();
  // A native operation already refreshed the UI. Acknowledge its writes so
  // the filesystem notification doesn't trigger another expensive refresh.
  updateGitWatches();
  mGitFingerprint = gitFingerprint();
}

void RepositoryWatcher::scheduleNotification() { mTimer.start(); }

void RepositoryWatcher::updateGitWatches() {
  const QDir common(mCommonDir);
  mGitFiles = {mRepo.dir().filePath("HEAD"), mRepo.dir().filePath("index"),
                common.filePath("packed-refs"), common.filePath("config"),
                common.filePath("shallow")};
  QStringList directories{mRepo.dir().absolutePath(), common.absolutePath()};
  const auto refs = common.filePath("refs");
  if (QFileInfo(refs).isDir()) {
    directories << refs;
    QDirIterator entries(refs, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                          QDirIterator::Subdirectories);
    while (entries.hasNext()) {
      entries.next();
      if (entries.fileInfo().isDir()) directories << entries.filePath();
      else if (!entries.fileName().endsWith(".lock")) mGitFiles << entries.filePath();
    }
  }
  directories.removeDuplicates();
  QStringList files;
  for (const auto &path : mGitFiles) if (QFileInfo(path).isFile()) files << path;
  for (const auto &path : mGitWatcher.files())
    if (!files.contains(path)) mGitWatcher.removePath(path);
  for (const auto &path : mGitWatcher.directories())
    if (!directories.contains(path)) mGitWatcher.removePath(path);
  const auto watchedFiles = mGitWatcher.files();
  const auto watchedDirs = mGitWatcher.directories();
  for (const auto &path : files) if (!watchedFiles.contains(path)) mGitWatcher.addPath(path);
  for (const auto &path : directories) if (!watchedDirs.contains(path)) mGitWatcher.addPath(path);
}

QByteArray RepositoryWatcher::gitFingerprint() const {
  QCryptographicHash hash(QCryptographicHash::Sha256);
  auto files = mGitFiles;
  files.sort();
  for (const auto &path : files) {
    hash.addData(path.toUtf8());
    hash.addData(QByteArray(1, '\0'));
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) hash.addData(&file);
    hash.addData(QByteArray(1, '\0'));
  }
  return hash.result();
}
