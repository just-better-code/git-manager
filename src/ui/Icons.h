// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QIcon>
#include <QPalette>

namespace Icons {
// Lucide SVGs, rendered with the current application palette at every size.
QIcon get(const QString &name, QPalette::ColorRole role = QPalette::WindowText);
// The same operation glyph is used by workflow buttons, menus and selectors.
QIcon flow(const QString &operation);
}
