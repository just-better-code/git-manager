// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "conf/Settings.h"
#include <QLineEdit>
#include <QSignalBlocker>

namespace BranchNameInput {
inline void normalize(QLineEdit *edit) {
  auto settings = Settings::instance();
  const auto text = edit->text();
  const auto normalized = settings->normalizeBranchName(text);
  if (text == normalized) return;
  const auto cursor = settings->normalizeBranchName(text.left(edit->cursorPosition())).size();
  const QSignalBlocker block(edit);
  edit->setText(normalized);
  edit->setCursorPosition(int(cursor));
}
}
