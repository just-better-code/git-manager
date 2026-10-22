// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "RemoteActions.h"
#include "RepoView.h"
#include <QMenu>
#include <QActionGroup>
#include <QPointer>
#include <QSettings>

namespace RemoteActions {
bool pushFirst() { return QSettings().value("remote/syncPushFirst", true).toBool(); }

void applyLatestStash(RepoView *view) {
  if (!view) return;
  const auto stashes = view->repo().stashes();
  if (!stashes.isEmpty()) view->runStashAction(stashes.first(), RepoView::ApplyStash);
}

QMenu *pullMenu(QWidget *parent, const Provider &provider) {
  auto menu = new QMenu(parent);
  menu->setObjectName("PullActionsMenu");
  QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, provider] {
    menu->clear();
    QPointer<RepoView> view(provider());
    auto fetch = menu->addAction(QObject::tr("Fetch"), [view] { if (view) view->fetch(); });
    fetch->setObjectName("remote.fetch");
    auto all = menu->addAction(QObject::tr("Fetch All"), [view] { if (view) view->fetchAll(); });
    all->setObjectName("remote.fetchAll");
    auto more = menu->addAction(QObject::tr("Fetch More…"), [view] { if (view) view->promptToFetchMore(); });
    more->setObjectName("remote.fetchMore");
    fetch->setEnabled(view && view->repo().defaultRemote().isValid());
    all->setEnabled(view && !view->repo().remotes().isEmpty());
    more->setEnabled(view && !view->repo().remotes().isEmpty() && git::Remote::supportsFetchDepth());
  });
  return menu;
}

QMenu *syncMenu(QWidget *parent, const Provider &provider) {
  Q_UNUSED(provider);
  auto menu = new QMenu(parent);
  menu->setObjectName("SyncActionsMenu");
  auto group = new QActionGroup(menu);
  group->setExclusive(true);
  for (bool first : {true, false}) {
    auto action = menu->addAction(first ? QObject::tr("Push, then Pull") : QObject::tr("Pull, then Push"));
    action->setObjectName(first ? "sync.pushThenPull" : "sync.pullThenPush");
    action->setCheckable(true);
    action->setData(first);
    group->addAction(action);
    QObject::connect(action, &QAction::triggered, menu, [first] {
      QSettings().setValue("remote/syncPushFirst", first);
    });
  }
  QObject::connect(menu, &QMenu::aboutToShow, menu, [group] {
    for (auto action : group->actions()) action->setChecked(action->data().toBool() == pushFirst());
  });
  return menu;
}

QMenu *applyStashMenu(QWidget *parent, const Provider &provider) {
  auto menu = new QMenu(parent);
  menu->setObjectName("ApplyStashMenu");
  QObject::connect(menu, &QMenu::aboutToShow, menu, [menu, provider] {
    menu->clear();
    QPointer<RepoView> view(provider());
    if (!view) return;
    const auto stashes = view->repo().stashes();
    for (int i = 0; i < stashes.size(); ++i) {
      const auto stash = stashes[i];
      auto action = menu->addAction(QString("stash@{%1}: %2").arg(i).arg(stash.summary()), [view, stash] {
        if (view) view->runStashAction(stash, RepoView::ApplyStash);
      });
      action->setData(stash.id().toString());
      action->setEnabled(!view->repo().isBare());
    }
    if (stashes.isEmpty()) menu->addAction(QObject::tr("No stashes"))->setEnabled(false);
  });
  return menu;
}
}
