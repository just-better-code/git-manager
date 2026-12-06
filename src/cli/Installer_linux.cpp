//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Shane Gramlich
//

#include "Installer.h"
#include "Installer_linux.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

QString launcher::sourcePath(const QString &applicationPath,
                             const QString &appDir, const QString &appImage) {
  if (!QDir::isAbsolutePath(appDir))
    return applicationPath;
  const QDir root(appDir);
  const QFileInfo packagedExecutable(root.filePath("usr/bin/git-manager"));
  // APPIMAGE and APPDIR can be inherited by a child of another AppImage.
  // Only use them when this executable actually belongs to that AppDir.
  if (!QFileInfo(root.filePath("AppRun")).isExecutable() ||
      !packagedExecutable.exists() ||
      packagedExecutable.canonicalFilePath() !=
          QFileInfo(applicationPath).canonicalFilePath())
    return applicationPath;

  // A shortcut must point to the persistent AppImage, never its temporary
  // mounted/extracted binary. Fail without writing if the archive disappeared.
  const QFileInfo archive(appImage);
  if (!archive.isAbsolute() || !archive.isFile() || !archive.isExecutable())
    return {};
  const QString path = archive.canonicalFilePath();
  if (path.startsWith(root.canonicalPath() + '/'))
    return {};
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return {};
  const auto header = file.read(11);
  if (!header.startsWith("\x7f" "ELF") ||
      header.mid(8, 3) != QByteArray("AI\x02", 3))
    return {};
  return path;
}

namespace {
QString launcherSource() {
  return launcher::sourcePath(QCoreApplication::applicationFilePath(),
                              qEnvironmentVariable("APPDIR"),
                              qEnvironmentVariable("APPIMAGE"));
}
}

bool Installer::isInstalled() const {
  const QString path = launcherSource();
  return !path.isEmpty() &&
         QFile::symLinkTarget(QDir(mPath).filePath(mName)) == path;
}

bool Installer::install() {
  const QString source = launcherSource();
  if (source.isEmpty())
    return false;
  QDir dir(mPath);
  if (!dir.exists() && !dir.mkpath(".")) {
    QProcess proc;
    proc.start("/usr/bin/pkexec", {"/bin/mkdir", "-p", dir.path()});
    proc.waitForFinished();
  }

  if (!dir.exists())
    return false;

  QString target = dir.filePath(mName);
  if (QFile::link(source, target))
    return true;

  QProcess process;
  process.start("/usr/bin/pkexec", {"/bin/ln", "-s", source, target});
  process.waitForFinished();
  return true;
}

bool Installer::uninstall() {
  QDir dir(mPath);
  if (dir.remove(mName))
    return true;

  QProcess process;
  process.start("/usr/bin/pkexec", {"/bin/rm", dir.filePath(mName)});
  process.waitForFinished();
  return true;
}
