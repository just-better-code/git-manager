// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QMenu>
#include <QKeySequence>

// Keyboard and pointer entry points build the same menu from the same snapshot.
inline void presentContextMenu(QMenu &menu, const QPoint &globalPos,
                               const QString &requestedAction = {}) {
  if (requestedAction.isEmpty()) {
    for (auto action : menu.actions()) {
      const auto name = action->objectName();
      if (name == "file.moveRename" || name == "branch.rename" || name == "stash.rename" ||
          name == "commit.editCommitMessage" || name == "repository.renameGroup")
        action->setShortcut(QKeySequence(Qt::Key_F2));
      if (name == "branch.delete" || name == "reference.delete" || name == "stash.drop" ||
          name == "repository.deleteGroup" || name == "repository.removeMember" ||
          name == "repository.removeRecent" || name == "repository.close")
        action->setShortcut(QKeySequence(Qt::Key_Delete));
      if (name == "repository.open" || name == "branch.checkout")
        action->setShortcut(QKeySequence(Qt::Key_Return));
    }
    menu.exec(globalPos);
    return;
  }
  for (auto action : menu.actions()) {
    if (action->objectName() == requestedAction && action->isEnabled() && action->isVisible()) {
      action->trigger();
      return;
    }
  }
}
