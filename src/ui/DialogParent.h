// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once

#include <QApplication>
#include <QWidget>

inline QWidget *operationDialogParent(QWidget *owner) {
  if (auto modal = QApplication::activeModalWidget())
    for (auto ancestor = static_cast<QObject *>(modal); ancestor; ancestor = ancestor->parent())
      if (ancestor == owner || ancestor == owner->window()) return modal;
  return owner;
}
