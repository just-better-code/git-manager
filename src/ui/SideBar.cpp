//
//          Copyright (c) 2018, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "SideBar.h"
#include "MenuBar.h"
#include "Icons.h"
#include "ContextMenuAction.h"
#include "Footer.h"
#include "MainWindow.h"
#include "RepoView.h"
#include "TabWidget.h"
#include "conf/RecentRepositories.h"
#include "conf/RecentRepository.h"
#include "conf/RepositoryGroups.h"
#include "dialogs/AccountDialog.h"
#include "dialogs/CloneDialog.h"
#include "host/Account.h"
#include "git/Repository.h"
#include "git/Remote.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTabBar>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>
#include <QRegularExpression>
#include <QKeyEvent>
#include <functional>

void SideBar::recordFetch(const QString &path, const QString &remote,
                                     const QString &expectedUrl, const QString &currentUrl,
                                     bool success, const QString &reason) {
  if (path.isEmpty() || remote.isEmpty() || expectedUrl.isEmpty() ||
      expectedUrl != currentUrl) return;
  const auto normalized = RepositoryGroups::normalizedPath(path);
  if (success) {
    auto found = mUnavailable.find(normalized);
    if (found == mUnavailable.end() || found->value(remote).url != expectedUrl) return;
    auto &remotes = found.value();
    remotes.remove(remote);
    emit availabilityChanged();
    if (remotes.isEmpty()) mUnavailable.remove(normalized);
    return;
  }
  static const QRegularExpression missing(
      R"(\brepository not found\b|\brepository does not exist\b|\brepository .* (?:not found|does not exist|no longer exists|not accessible|not exported)\b|\brepository not exported\b|\bdoes not appear to be a git repository\b|\bproject .* (?:not found|could not be found|does not exist|not accessible)\b|\byou do not have access to (?:this |the )?repository\b)",
      QRegularExpression::CaseInsensitiveOption);
  if (!missing.match(reason).hasMatch()) return;
  auto &remotes = mUnavailable[normalized];
  QString safeReason = reason.simplified();
  safeReason.replace(expectedUrl, tr("[remote URL]"));
  if (safeReason.size() > 240) safeReason = safeReason.left(240) + QStringLiteral("…");
  if (remotes.contains(remote) && remotes.value(remote).url == expectedUrl &&
      remotes.value(remote).reason == safeReason) return;
  remotes.insert(remote, {expectedUrl, safeReason});
  emit availabilityChanged();
}

QStringList SideBar::unavailableRemotes(const QString &path) const {
  const auto normalized = RepositoryGroups::normalizedPath(path);
  const auto entries = mUnavailable.value(normalized);
  if (entries.isEmpty()) return {};
  const auto repo = git::Repository::open(normalized);
  if (!repo.isValid()) return {};
  QStringList names;
  for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
    const auto remote = repo.lookupRemote(it.key());
    if (remote.isValid() && remote.url() == it.value().url) names << it.key();
  }
  names.sort();
  return names;
}

QString SideBar::failureReason(const QString &path, const QString &remote) const {
  return mUnavailable.value(RepositoryGroups::normalizedPath(path)).value(remote).reason;
}

namespace {
enum Role { PathRole = Qt::UserRole, KindRole, GroupRole, KeyRole, SearchRole };
enum Kind { Section, Open, Recent, Group, Member };
const QString kMime = "application/x-git-manager-repository-paths";
const QString kCollapsed = "repositories/collapsed";

class RepositoryTree : public QTreeView {
public:
  using QTreeView::QTreeView;
  std::function<bool(QKeyEvent *)> handleKey;
protected:
  void keyPressEvent(QKeyEvent *event) override {
    if (handleKey && handleKey(event)) { event->accept(); return; }
    QTreeView::keyPressEvent(event);
  }
};

int tabForPath(TabWidget *tabs, const QString &path) {
  const auto normalized = RepositoryGroups::normalizedPath(path);
  for (int i = 0; i < tabs->count(); ++i)
    if (auto repo = qobject_cast<RepoView *>(tabs->widget(i)))
      if (RepositoryGroups::normalizedPath(repo->repo().dir(false).path()) == normalized) return i;
  return -1;
}

class RepositoryModel : public QStandardItemModel {
public:
  RepositoryModel(TabWidget *tabs, SideBar *sidebar) : QStandardItemModel(sidebar), mTabs(tabs), mSidebar(sidebar) {}

  void rebuild() {
    clear();
    auto opened = section(tr("Open"), "open");
    for (int i = 0; i < mTabs->count(); ++i) {
      auto repo = qobject_cast<RepoView *>(mTabs->widget(i));
      if (!repo) continue;
      auto item = repository(repo->repo().dir(false).path(), mTabs->tabText(i), Open);
      opened->appendRow(item);
    }
    auto recent = section(tr("Recent"), "recent");
    auto repos = RecentRepositories::instance();
    for (int i = 0; i < repos->count(); ++i) {
      auto repo = repos->repository(i);
      recent->appendRow(repository(repo->gitpath(), repo->name(), Recent));
    }
    for (const auto &group : RepositoryGroups::instance()->groups()) {
      auto item = section(group.name, "group/" + group.id);
      item->setData(Group, KindRole);
      item->setData(group.id, GroupRole);
      item->setIcon(Icons::get("folder-open"));
      item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled);
      for (const auto &path : group.paths) {
        auto child = repository(path, QFileInfo(path).fileName(), Member);
        child->setData(group.id, GroupRole);
        item->appendRow(child);
      }
    }
    for (auto root : {opened, recent}) if (!root->rowCount()) {
      auto none = new QStandardItem(tr("none"));
      none->setFlags(Qt::ItemIsEnabled);
      root->appendRow(none);
    }
  }

  QModelIndex locate(const QString &key, const QString &path = {}) const {
    for (int i = 0; i < rowCount(); ++i) {
      const auto root = index(i, 0);
      if (root.data(KeyRole).toString() != key) continue;
      if (path.isEmpty()) return root;
      for (int j = 0; j < rowCount(root); ++j) {
        const auto leaf = index(j, 0, root);
        if (leaf.data(PathRole).toString() == path) return leaf;
      }
    }
    return {};
  }

  QStringList mimeTypes() const override { return {kMime}; }
  Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
  QMimeData *mimeData(const QModelIndexList &indexes) const override {
    QJsonArray paths;
    for (const auto &index : indexes) {
      const auto path = index.data(PathRole).toString();
      if (!path.isEmpty() && !paths.contains(path)) paths.append(path);
    }
    auto data = new QMimeData;
    data->setData(kMime, QJsonDocument(paths).toJson(QJsonDocument::Compact));
    return data;
  }
  bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int, int,
                       const QModelIndex &parent) const override {
    return action == Qt::CopyAction && parent.data(KindRole).toInt() == Group &&
        !parent.data(GroupRole).toString().isEmpty() && data->hasFormat(kMime);
  }
  bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                    const QModelIndex &parent) override {
    if (action == Qt::IgnoreAction) return true;
    if (!canDropMimeData(data, action, row, column, parent)) return false;
    const auto group = parent.data(GroupRole).toString();
    const auto paths = QJsonDocument::fromJson(data->data(kMime)).array();
    bool added = false;
    for (const auto &path : paths) if (path.isString())
      added = RepositoryGroups::instance()->addRepository(group, path.toString()) || added;
    return added;
  }
private:
  QStandardItem *section(const QString &name, const QString &key) {
    auto item = new QStandardItem(name);
    item->setData(Section, KindRole);
    item->setData(key, KeyRole);
    item->setData(name, SearchRole);
    item->setFlags(Qt::ItemIsEnabled);
    QFont font; font.setBold(true);
    item->setFont(font);
    appendRow(item);
    return item;
  }
  QStandardItem *repository(const QString &path, const QString &name, Kind kind) {
    const auto normalized = RepositoryGroups::normalizedPath(path);
    const bool active = mTabs->currentIndex() >= 0 && tabForPath(mTabs, normalized) == mTabs->currentIndex();
    const bool full = QSettings().value("start/recent/fullpath").toBool();
    auto item = new QStandardItem(Icons::get("folder-git-2", active ? QPalette::Highlight : QPalette::WindowText),
                                  full ? path : name);
    item->setData(normalized, PathRole);
    item->setData(kind, KindRole);
    item->setData(name + "\n" + path, SearchRole);
    item->setToolTip(path);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
    QFont font; font.setBold(active);
    const auto unavailable = mSidebar->unavailableRemotes(normalized);
    if (!unavailable.isEmpty()) {
      font.setStrikeOut(true);
      QStringList descriptions;
      for (const auto &remote : unavailable)
        descriptions << tr("Remote %1 unavailable: %2 (possibly inaccessible)").arg(remote,
            mSidebar->failureReason(normalized, remote));
      item->setToolTip(path + "\n" + descriptions.join("\n"));
    }
    item->setFont(font);
    return item;
  }
  TabWidget *mTabs;
  SideBar *mSidebar;
};
} // namespace

SideBar::SideBar(TabWidget *tabs, MainWindow *, QWidget *parent) : QWidget(parent) {
  setStyleSheet("QTreeView { border: none; } Footer { border-left: none; border-right: none; }");
  auto filter = new QLineEdit(this);
  filter->setObjectName("RepositoriesFilter");
  filter->setPlaceholderText(tr("Filter repositories by name, path or group"));
  filter->setClearButtonEnabled(true);
  auto view = new RepositoryTree(this);
  view->setObjectName("RepositoriesTree");
  view->setProperty("clipboardPathRole", PathRole);
  view->setHeaderHidden(true);
  view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  view->setContextMenuPolicy(Qt::CustomContextMenu);
  view->setIconSize(QSize(20, 20));
  view->setEditTriggers(QAbstractItemView::NoEditTriggers);
  view->setDragDropMode(QAbstractItemView::DragDrop);
  view->setDefaultDropAction(Qt::CopyAction);
  view->setDragDropOverwriteMode(false);
  auto model = new RepositoryModel(tabs, this);
  auto proxy = new QSortFilterProxyModel(this);
  proxy->setSourceModel(model);
  proxy->setFilterRole(SearchRole);
  proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
  proxy->setRecursiveFilteringEnabled(true);
  proxy->setAutoAcceptChildRows(true);
  view->setModel(proxy);
  auto footer = new Footer(this);
  footer->setMinusEnabled(false);
  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(filter);
  layout->addWidget(view, 1);
  layout->addWidget(footer);

  auto restoreExpansion = [view, filter] {
    const auto collapsed = QSettings().value(kCollapsed).toStringList();
    for (int i = 0; i < view->model()->rowCount(); ++i) {
      const auto root = view->model()->index(i, 0);
      view->setExpanded(root, !filter->text().isEmpty() || !collapsed.contains(root.data(KeyRole).toString()));
    }
  };
  auto selectActive = [view, proxy, model, tabs] {
    if (auto repo = qobject_cast<RepoView *>(tabs->currentWidget())) {
      const auto index = model->locate("open", RepositoryGroups::normalizedPath(repo->repo().dir(false).path()));
      const auto mapped = proxy->mapFromSource(index);
      if (mapped.isValid()) { view->setCurrentIndex(mapped); return true; }
    }
    return false;
  };
  auto rebuild = [this, view, proxy, model, restoreExpansion, selectActive] {
    const auto selected = view->currentIndex();
    const auto path = selected.data(PathRole).toString();
    const auto key = (path.isEmpty() ? selected : selected.parent()).data(KeyRole).toString();
    model->rebuild();
    restoreExpansion();
    if (mSelectActive) {
      mSelectActive = false;
      if (selectActive()) return;
    }
    const auto restored = proxy->mapFromSource(model->locate(key, path));
    if (restored.isValid()) view->setCurrentIndex(restored);
    else selectActive();
  };
  auto refresh = new QTimer(this);
  refresh->setSingleShot(true);
  connect(refresh, &QTimer::timeout, this, rebuild);
  auto schedule = [refresh] { refresh->start(0); };
  connect(tabs, QOverload<>::of(&TabWidget::tabInserted), this, schedule);
  connect(tabs, QOverload<>::of(&TabWidget::tabRemoved), this, schedule);
  connect(tabs->tabBar(), &QTabBar::tabMoved, this, schedule);
  connect(tabs, &QTabWidget::currentChanged, this, [this, schedule, selectActive] {
    mSelectActive = true; schedule(); selectActive();
  });
  auto recent = RecentRepositories::instance();
  connect(recent, &RecentRepositories::repositoryAdded, this, schedule);
  connect(recent, &RecentRepositories::repositoryRemoved, this, schedule);
  connect(RepositoryGroups::instance(), &RepositoryGroups::changed, this, schedule);
  connect(this, &SideBar::availabilityChanged, this, schedule);
  auto connectRepositories = [this, tabs] {
    for (int i = 0; i < tabs->count(); ++i)
      if (auto repo = qobject_cast<RepoView *>(tabs->widget(i)))
        connect(repo, &RepoView::fetchAvailabilityChanged, this,
                &SideBar::recordFetch, Qt::UniqueConnection);
  };
  connect(tabs, QOverload<>::of(&TabWidget::tabInserted), this, connectRepositories);
  connectRepositories();
  connect(filter, &QLineEdit::textChanged, this, [proxy, restoreExpansion](const QString &text) {
    proxy->setFilterFixedString(text); restoreExpansion();
  });
  auto saveExpansion = [view, filter](const QModelIndex &index, bool expanded) {
    if (!filter->text().isEmpty() || index.parent().isValid()) return;
    auto collapsed = QSettings().value(kCollapsed).toStringList();
    const auto key = index.data(KeyRole).toString();
    collapsed.removeAll(key);
    if (!expanded) collapsed << key;
    QSettings().setValue(kCollapsed, collapsed);
  };
  connect(view, &QTreeView::expanded, this, [saveExpansion](const QModelIndex &i) { saveExpansion(i, true); });
  connect(view, &QTreeView::collapsed, this, [saveExpansion](const QModelIndex &i) { saveExpansion(i, false); });

  auto activate = [tabs](const QString &path) {
    const int tab = tabForPath(tabs, path);
    if (tab >= 0) tabs->setCurrentIndex(tab);
    else if (!path.isEmpty()) MainWindow::open(path);
  };
  connect(view, &QTreeView::clicked, this, [tabs](const QModelIndex &index) {
    if (index.data(KindRole).toInt() == Open) {
      const auto tab = tabForPath(tabs, index.data(PathRole).toString());
      if (tab >= 0) tabs->setCurrentIndex(tab);
    }
  });
  connect(view, &QTreeView::doubleClicked, this, [activate](const QModelIndex &index) {
    if (!index.data(PathRole).toString().isEmpty()) activate(index.data(PathRole).toString());
  });
  auto newGroup = [this](const QString &path = QString()) {
    bool ok = false;
    const auto name = QInputDialog::getText(this, tr("New Repository Group"), tr("Group name:"),
                                          QLineEdit::Normal, {}, &ok);
    if (!ok) return;
    const auto id = RepositoryGroups::instance()->create(name);
    if (id.isEmpty()) {
      QMessageBox::information(this, tr("Repository Group"), tr("Enter a non-empty, unique group name."));
      return;
    }
    if (!path.isEmpty()) RepositoryGroups::instance()->addRepository(id, path);
  };
  auto removeRecent = [](const QString &path) {
    auto repos = RecentRepositories::instance();
    for (int i = 0; i < repos->count(); ++i)
      if (RepositoryGroups::normalizedPath(repos->repository(i)->gitpath()) == path) {
        repos->remove(i); return;
      }
  };
  const auto contextMenu = [this, tabs, view, activate, newGroup, removeRecent](const QModelIndex &index,
      const QPoint &globalPos, const QString &requestedAction = QString()) {
    const auto path = index.data(PathRole).toString();
    const auto group = index.data(GroupRole).toString();
    const auto kind = index.data(KindRole).toInt();
    QMenu menu(this);
    if (!path.isEmpty()) {
      menu.addAction(tr("Open"), this, [activate, path] { activate(path); })->setObjectName("repository.open");
      const int tab = tabForPath(tabs, path);
      if (tab >= 0) menu.addAction(tr("Close"), this, [tabs, path] {
        const int current = tabForPath(tabs, path);
        if (current >= 0) tabs->widget(current)->close();
      })->setObjectName("repository.close");
      auto add = menu.addMenu(tr("Add to Group"));
      for (const auto &entry : RepositoryGroups::instance()->groups()) {
        auto action = add->addAction(entry.name, this, [id = entry.id, path] {
          RepositoryGroups::instance()->addRepository(id, path);
        });
        action->setEnabled(!entry.paths.contains(path));
      }
      add->addSeparator();
      add->addAction(tr("New Group…"), this, [newGroup, path] { newGroup(path); });
      if (kind == Member) menu.addAction(tr("Remove from Group"), this, [group, path] {
        RepositoryGroups::instance()->removeRepository(group, path);
      })->setObjectName("repository.removeMember");
      if (kind == Recent) menu.addAction(tr("Remove from Recent"), this, [removeRecent, path] { removeRecent(path); })->setObjectName("repository.removeRecent");
      menu.addSeparator();
    }
    if (kind == Group) {
      const auto name = index.data(Qt::DisplayRole).toString();
      menu.addAction(tr("Rename Group…"), this, [this, group, name] {
        bool ok = false;
        const auto text = QInputDialog::getText(this, tr("Rename Repository Group"), tr("Group name:"),
                                               QLineEdit::Normal, name, &ok);
        if (ok && !RepositoryGroups::instance()->rename(group, text))
          QMessageBox::information(this, tr("Repository Group"), tr("Enter a non-empty, unique group name."));
      })->setObjectName("repository.renameGroup");
      menu.addAction(tr("Delete Group…"), this, [this, group, name] {
        if (QMessageBox::question(this, tr("Delete Repository Group"),
              tr("Delete group “%1”? The repositories and their files will remain on disk.").arg(name),
              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
          RepositoryGroups::instance()->remove(group);
      })->setObjectName("repository.deleteGroup");
      menu.addSeparator();
    }
    menu.addAction(tr("New Group…"), this, [newGroup] { newGroup(); });
    presentContextMenu(menu, globalPos, requestedAction);
  };
  connect(view, &QTreeView::customContextMenuRequested, this, [view, contextMenu](const QPoint &point) {
    contextMenu(view->indexAt(point), view->viewport()->mapToGlobal(point), {});
  });
  view->handleKey = [view, contextMenu](QKeyEvent *event) {
    if (event->matches(QKeySequence::Copy)) {
      MenuBar::copyObjectSelection(view);
      return true;
    }
    if (event->modifiers() != Qt::NoModifier || event->isAutoRepeat()) return false;
    const auto selected = view->selectionModel()->selectedRows();
    const auto index = selected.size() == 1 ? selected.first() : QModelIndex();
    if (!index.isValid()) return false;
    const auto kind = index.data(KindRole).toInt();
    QString action;
    if (event->key() == Qt::Key_F2 && kind == Group) action = "repository.renameGroup";
    if (event->key() == Qt::Key_Delete)
      action = kind == Group ? "repository.deleteGroup" : kind == Member ? "repository.removeMember"
          : kind == Recent ? "repository.removeRecent" : kind == Open ? "repository.close" : QString();
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        !index.data(PathRole).toString().isEmpty()) action = "repository.open";
    if (action.isEmpty()) return false;
    contextMenu(index, {}, action);
    return true;
  };

  auto plus = new QMenu(this);
  footer->setPlusMenu(plus);
  auto clone = plus->addAction(tr("Clone Repository"));
  connect(clone, &QAction::triggered, this, [this] {
    auto dialog = new CloneDialog(CloneDialog::Clone, this);
    connect(dialog, &CloneDialog::accepted, dialog, [dialog] {
      if (auto window = MainWindow::open(dialog->path()))
        window->currentView()->addLogEntry(dialog->message(), dialog->messageTitle());
    });
    dialog->open();
  });
  plus->addAction(tr("Open Existing Repository"), this, [this] {
    auto dialog = new QFileDialog(this, tr("Open Repository"), QDir::homePath());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::Directory);
    dialog->setOption(QFileDialog::ShowDirsOnly);
    connect(dialog, &QFileDialog::fileSelected, dialog, [](const QString &path) { MainWindow::open(path); });
    dialog->open();
  });
  plus->addAction(tr("Initialize New Repository"), this, [this] {
    auto dialog = new CloneDialog(CloneDialog::Init, this);
    connect(dialog, &CloneDialog::accepted, dialog, [dialog] {
      if (auto window = MainWindow::open(dialog->path()))
        window->currentView()->addLogEntry(dialog->message(), dialog->messageTitle());
    });
    dialog->open();
  });
  plus->addSeparator();
  plus->addAction(tr("New Group…"), this, [newGroup] { newGroup(); });
  auto accounts = plus->addMenu(tr("Accounts"));
  for (int i = 0; i < Account::NUM_KINDS; ++i) {
    const auto kind = static_cast<Account::Kind>(i);
    accounts->addAction(tr("Add %1 Account").arg(Account::name(kind)), this, [this, kind] {
      auto dialog = new AccountDialog(nullptr, this);
      dialog->setKind(kind);
      dialog->open();
    });
  }
  connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this, [view, footer] {
    footer->setMinusEnabled(!view->currentIndex().data(PathRole).toString().isEmpty());
  });
  connect(footer, &Footer::minusClicked, this, [view, tabs, removeRecent] {
    const auto index = view->currentIndex();
    const auto path = index.data(PathRole).toString();
    switch (index.data(KindRole).toInt()) {
      case Open: {
        const int tab = tabForPath(tabs, path);
        if (tab >= 0) tabs->widget(tab)->close();
        break;
      }
      case Recent: removeRecent(path); break;
      case Member: RepositoryGroups::instance()->removeRepository(index.data(GroupRole).toString(), path); break;
      default: break;
    }
  });
  auto options = new QMenu(this);
  footer->setContextMenu(options);
  options->addAction(tr("Clear All Recent"), this, [] { RecentRepositories::instance()->clear(); });
  auto full = options->addAction(tr("Show Full Path"));
  full->setCheckable(true);
  full->setChecked(QSettings().value("start/recent/fullpath").toBool());
  connect(full, &QAction::toggled, this, [schedule](bool checked) {
    QSettings().setValue("start/recent/fullpath", checked); schedule();
  });
  auto existing = options->addAction(tr("Filter Non-existent Recent Paths"));
  existing->setCheckable(true);
  existing->setChecked(QSettings().value("recent/filter", true).toBool());
  connect(existing, &QAction::toggled, this, [](bool checked) { QSettings().setValue("recent/filter", checked); });
  rebuild();
}

QSize SideBar::sizeHint() const { return QSize(240, 0); }
QSize SideBar::minimumSizeHint() const { return QSize(0, 0); }
