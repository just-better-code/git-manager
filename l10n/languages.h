#ifndef LANGUAGES_H
#define LANGUAGES_H

#include <QMap>
#include <QStringList>

namespace Languages {
extern const QString system;
extern const QMap<const char *, const char *> languages;
QString resolve(const QStringList &preferences);
} // namespace Languages

#endif // LANGUAGES_H
