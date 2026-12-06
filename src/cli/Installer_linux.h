// Internal Linux launcher path resolution, also used by the installer tests.
#ifndef INSTALLER_LINUX_H
#define INSTALLER_LINUX_H

#include <QString>

namespace launcher {
QString sourcePath(const QString &applicationPath, const QString &appDir,
                   const QString &appImage);
}

#endif
