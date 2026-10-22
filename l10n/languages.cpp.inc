#include "languages.h"

#include <QList>
#include <QString>
#include <QLocale>

namespace Languages {
  const QString system = QStringLiteral("@SYSTEM_LANG_KEY@");
  const QMap<const char*, const char*> languages = { @SUPPORTED_LANGUAGES@ };

  QString resolve(const QStringList &preferences) {
    QStringList supported;
    for (auto code : languages)
      if (QString::fromLatin1(code) != system) supported << QString::fromLatin1(code);
    for (const auto &preference : preferences) {
      const auto locale = QLocale(preference).name();
      if (supported.contains(preference)) return preference;
      if (supported.contains(locale)) return locale;
      const auto base = locale.section('_', 0, 0);
      if (supported.contains(base)) return base;
    }
    return QStringLiteral("en");
  }
}
