//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "ReferenceView.h"
#include "Icons.h"
#include "RepoView.h"
#include "TabBar.h"
#include "dialogs/DeleteBranchDialog.h"
#include "dialogs/DeleteTagDialog.h"
#include "dialogs/MergeDialog.h"
#include "git/Branch.h"
#include "git/Repository.h"
#include "git/TagRef.h"
#include "log/LogEntry.h"
#include <QAbstractItemModel>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QVBoxLayout>
#include <QTimer>
#include <QSignalBlocker>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QtConcurrent>
#include "git/BranchCleanup.h"

#include "ReferenceModel.h"

namespace {

const int kHeight = 200;

class FilterProxyModel : public QSortFilterProxyModel {
public:
  FilterProxyModel(QObject *parent = nullptr) : QSortFilterProxyModel(parent) {}

  void setFilter(const QString &filter) {
    setFilterCaseSensitivity(Qt::CaseSensitivity::CaseInsensitive);
    setFilterFixedString(filter);
  }

protected:
  bool filterAcceptsRow(int row, const QModelIndex &parent) const override {
    if (!parent.isValid() && !isRecursiveFilteringEnabled())
      return true;

    return QSortFilterProxyModel::filterAcceptsRow(row, parent);
  }
};

class Delegate : public QStyledItemDelegate {
public:
  Delegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

protected:
  void initStyleOption(QStyleOptionViewItem *option,
                       const QModelIndex &index) const {
    QStyledItemDelegate::initStyleOption(option, index);
    option->state |= QStyle::State_Active;
  }
};

class Header : public QHeaderView {
  Q_OBJECT

public:
  Header(ReferenceView *view = nullptr) : QHeaderView(Qt::Horizontal, view) {
    setStretchLastSection(true);

    mTabs = new TabBar(this);
    mTabConnection = connect(mTabs, &TabBar::currentChanged, this, [this, view](int tab) {
      if (mUnified) return;
      QAbstractItemModel *model = view->model();
      QModelIndex index = model->index(tab, 0);
      view->setRootIndex(index);

      QString name = index.data().toString();
      mField->setPlaceholderText(tr("Filter %1").arg(name));

      QModelIndex child = model->index(0, 0, index);
      view->setRootIsDecorated(model->rowCount(child) > 0);

      // Select the first index.
      QModelIndex parent = view->currentIndex().parent();
      if (parent != view->rootIndex() && view->isPopup())
        view->setCurrentIndex(child);
    });

    // Forward up/down key presses from field to view.
    mField = new QLineEdit(this);
    mField->installEventFilter(view);
    mField->setClearButtonEnabled(true);

    QHBoxLayout *fieldLayout = new QHBoxLayout;
    fieldLayout->setContentsMargins(2, 2, 2, 2);
    fieldLayout->addWidget(mField);

    mWidget = new QWidget(this);
    mWidget->setAutoFillBackground(true);

    QVBoxLayout *layout = new QVBoxLayout(mWidget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    layout->addWidget(mTabs);
    layout->addLayout(fieldLayout);
  }

  QLineEdit *field() const { return mField; }
  ~Header() override { disconnect(mTabConnection); }
  QTabBar *tabs() const { return mTabs; }
  void setUnified(bool enabled) {
    mUnified = enabled;
    mTabs->setVisible(!enabled);
    if (enabled) mField->setPlaceholderText(tr("Filter branches, remotes, tags, stashes and subtrees"));
    updateGeometry();
  }

  QSize sizeHint() const override { return mWidget->sizeHint(); }

protected:
  void hideEvent(QHideEvent *event) override { mField->clear(); }

  void resizeEvent(QResizeEvent *event) override {
    QHeaderView::resizeEvent(event);
    mWidget->resize(size());
  }

private:
  QLineEdit *mField;
  QTabBar *mTabs;
  QWidget *mWidget;
  bool mUnified = false;
  QMetaObject::Connection mTabConnection;
};

} // namespace

ReferenceView::ReferenceView(const git::Repository &repo, Kinds kinds,
                             bool popup, QWidget *parent)
    : QTreeView(parent), mPopup(popup), mRepo(repo) {
  if (auto view = RepoView::parentView(this))
    connect(view, &RepoView::checkoutSucceeded, this, &ReferenceView::checkedOut);
  qRegisterMetaType<git::SubtreeWorkflow::Record>();
  qRegisterMetaType<git::SubtreeWorkflow::Action>();
  // Constrain height.
  setMinimumHeight(kHeight);
  setMaximumHeight(kHeight);
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

  if (popup)
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  // Set delegate.
  setItemDelegate(new Delegate(this));

  // Set header.
  Header *header = new Header(this);
  setHeader(header);

  QTabBar *tabs = header->tabs();
  QLineEdit *field = header->field();

  // Set model.
  FilterProxyModel *model = new FilterProxyModel(this);
  mSource = new ReferenceModel(repo, kinds, this);
  connect(static_cast<ReferenceModel *>(mSource), &ReferenceModel::subtreeRootsChanged,
          this, &ReferenceView::subtreeRootsChanged);
  model->setSourceModel(mSource);
  setModel(model);

  mDerivedConnections << connect(field, &QLineEdit::textChanged, this, [this, model](const QString &text) {
    model->setFilter(text);
    if (mHierarchical) {
      restoreExpansion();
      QTimer::singleShot(0, this, [this] { restoreExpansion(); });
    }
    QModelIndex root = rootIndex();
    if (!currentIndex().isValid() && model->rowCount(root) > 0)
      setCurrentIndex(model->index(0, 0, root));
  });

  mDerivedConnections << connect(model, &QAbstractItemModel::modelReset, this, [this, tabs] {
    if (mHierarchical) {
      setRootIndex(QModelIndex());
      setRootIsDecorated(true);
      restoreExpansion();
      return;
    }
    // Reset tabs.
    while (tabs->count() > 0)
      tabs->removeTab(0);

    QAbstractItemModel *model = this->model();
    for (int i = 0; i < model->rowCount(); ++i)
      tabs->addTab(model->index(i, 0).data().toString());
  });
  mDerivedConnections << connect(model, &QAbstractItemModel::modelAboutToBeReset, this, [this] {
    mRestoreSelectionRef = currentIndex().data(QualifiedNameRole).toString();
    mRestoreSelectionStash = currentIndex().data(StashIdRole).toString();
    mRestoreSelectionSubtree = currentIndex().data(SubtreePrefixRole).toString();
  });
  mDerivedConnections << connect(model, &QAbstractItemModel::modelReset, this, [this, model] {
    const int role = !mRestoreSelectionRef.isEmpty() ? QualifiedNameRole :
        !mRestoreSelectionStash.isEmpty() ? StashIdRole : SubtreePrefixRole;
    const auto key = !mRestoreSelectionRef.isEmpty() ? mRestoreSelectionRef :
        !mRestoreSelectionStash.isEmpty() ? mRestoreSelectionStash : mRestoreSelectionSubtree;
    if (key.isEmpty()) return;
    const auto indexes = model->match(model->index(0, 0), role, key, 1,
        Qt::MatchFixedString | Qt::MatchCaseSensitive | Qt::MatchRecursive);
    if (!indexes.isEmpty()) {
      const QSignalBlocker blocker(selectionModel());
      setCurrentIndex(indexes.first());
    }
  });
  mDerivedConnections << connect(this, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
    if (mHierarchical && !mRestoringExpansion && static_cast<Header *>(this->header())->field()->text().isEmpty())
      mCollapsedPaths.insert(index.data(Qt::EditRole).toString());
  });
  mDerivedConnections << connect(this, &QTreeView::expanded, this, [this](const QModelIndex &index) {
    if (mHierarchical && !mRestoringExpansion && static_cast<Header *>(this->header())->field()->text().isEmpty())
      mCollapsedPaths.remove(index.data(Qt::EditRole).toString());
  });

  if (!popup) {
    // Checkout on double-click.
    mDerivedConnections << connect(this, &ReferenceView::doubleClicked, this,
            [this, repo](const QModelIndex &index) {
              if (repo.isBare())
                return;

              git::Reference ref =
                  index.data(Qt::UserRole).value<git::Reference>();
              if (ref.isValid() && !ref.isHead() && !ref.isStash())
                checkout(ref);
            });
  }

  // Keep focus on the field.
  if (popup) setFocusProxy(field);

  // Update model last.
  static_cast<ReferenceModel *>(mSource)->update();
}

void ReferenceView::setCommit(const git::Commit &commit) {
  static_cast<ReferenceModel *>(mSource)->setCommit(commit);
}

void ReferenceView::offerMissingUpstreamCleanup(const QString &remoteName, const QStringList &advertised, bool advertisementKnown) {
  if (remoteName != "origin" || mPopup || property("cleanupReading").toBool() ||
      findChild<QDialog *>("MissingUpstreamCleanup") || findChild<QDialog *>("PruneMissingUpstreams")) return;
  setProperty("cleanupReading", true);
  const auto directory = mRepo.workdir().path();
  const auto expectedRemote = mRepo.lookupRemote(remoteName);
  if (!expectedRemote.isValid()) { setProperty("cleanupReading", false); return; }
  const auto expectedUrl = expectedRemote.url();
  const auto expectedMappings = expectedRemote.fetchRefspecs();
  auto watcher = new QFutureWatcher<git::BranchCleanupResult>(this);
  connect(watcher, &QFutureWatcher<git::BranchCleanupResult>::finished, this, [=] {
    setProperty("cleanupReading", false);
    const auto result = watcher->result(); watcher->deleteLater();
    if (!result.error.isEmpty()) {
      auto error = new QMessageBox(QMessageBox::Warning, tr("Missing upstream branches"), result.error, QMessageBox::Ok, this);
      error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
    }
    if (result.branches.isEmpty()) return;
    bool needsPrune = false;
    QStringList names;
    for (const auto &branch : result.branches) { needsPrune |= !branch.pruned; names << branch.name.mid(11); }
    if (needsPrune) {
      auto dialog = new QMessageBox(QMessageBox::Question, tr("Upstream branches were removed from origin"),
          tr("The fetched origin advertisement no longer contains upstream branches for:\n%1\n\n"
             "Prune stale remote-tracking refs, then review local branches for optional deletion? "
             "Your permanent Fetch pruning setting is unchanged.").arg(names.join('\n')),
          QMessageBox::Cancel, this);
      dialog->setObjectName("PruneMissingUpstreams"); dialog->setAttribute(Qt::WA_DeleteOnClose);
      auto prune = dialog->addButton(tr("Prune and Review"), QMessageBox::AcceptRole);
      for (const auto &mapping : expectedMappings) {
        if (mapping.startsWith('^')) continue;
        const auto destination = mapping.section(':', 1);
        if (!destination.startsWith("refs/remotes/origin/")) {
          prune->setEnabled(false);
          dialog->setInformativeText(tr("Configured fetch refspecs write outside origin's remote-tracking namespace. Review those mappings before pruning."));
          break;
        }
      }
      connect(prune, &QPushButton::clicked, this, [=] {
        const auto current = mRepo.lookupRemote(remoteName);
        if (!current.isValid() || current.url() != expectedUrl || current.fetchRefspecs() != expectedMappings) {
          auto error = new QMessageBox(QMessageBox::Warning, tr("Origin changed"), tr("Review the new remote configuration before pruning."), QMessageBox::Ok, this);
          error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
        }
        if (auto owner = RepoView::parentView(this)) owner->fetch(current, false, true, nullptr, nullptr, true);
      });
      dialog->open(); return;
    }
    auto dialog = new QDialog(this); dialog->setObjectName("MissingUpstreamCleanup");
    dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Local branches with removed upstreams"));
    dialog->setWindowModality(Qt::WindowModal); dialog->resize(850, 420);
    auto layout = new QVBoxLayout(dialog);
    auto explanation = new QLabel(tr("Origin no longer has these upstream branches. Select merged local branches to delete. "
        "Checked-out branches and unmerged work are kept; no branch is deleted automatically."), dialog);
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto list = new QTreeWidget(dialog); list->setObjectName("MissingUpstreamBranches");
    list->setHeaderLabels({tr("Local branch"), tr("Missing upstream"), tr("Safety")});
    for (const auto &branch : result.branches) {
      auto item = new QTreeWidgetItem(list, {branch.name.mid(11), branch.upstream, branch.warning.isEmpty() ? tr("Merged; optional cleanup") : branch.warning});
      item->setData(0, Qt::UserRole, branch.name);
      if (branch.warning.isEmpty()) { item->setFlags(item->flags() | Qt::ItemIsUserCheckable); item->setCheckState(0, Qt::Unchecked); }
      else item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    for (int column = 0; column < 3; ++column) list->resizeColumnToContents(column);
    layout->addWidget(list, 1);
    auto status = new QLabel(dialog); status->setWordWrap(true); layout->addWidget(status);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto remove = buttons->addButton(tr("Delete Selected Local Branches"), QDialogButtonBox::ActionRole);
    remove->setObjectName("DeleteMissingUpstreamBranches"); remove->setEnabled(false);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(list, &QTreeWidget::itemChanged, dialog, [=] {
      bool selected = false;
      for (int row = 0; row < list->topLevelItemCount(); ++row) selected |= list->topLevelItem(row)->checkState(0) == Qt::Checked;
      remove->setEnabled(selected);
    });
    connect(remove, &QPushButton::clicked, dialog, [=] {
      QStringList failures;
      for (int row = 0; row < list->topLevelItemCount(); ++row) {
        auto item = list->topLevelItem(row);
        if (item->checkState(0) != Qt::Checked) continue;
        const auto name = item->data(0, Qt::UserRole).toString();
        for (const auto &branch : result.branches) {
          if (branch.name != name) continue;
          const auto removed = git::BranchCleanup::remove(directory, branch);
          if (removed.removed) {
            item->setCheckState(0, Qt::Unchecked); item->setDisabled(true); item->setText(2, tr("Deleted"));
            emit mRepo.notifier()->referenceRemoved(branch.name);
          }
          if (!removed.error.isEmpty()) failures << branch.name.mid(11) + ": " + removed.error;
        }
      }
      if (failures.isEmpty()) dialog->accept(); else status->setText(failures.join('\n'));
    });
    layout->addWidget(buttons); dialog->open();
  });
  watcher->setFuture(QtConcurrent::run([directory, remoteName, advertised, advertisementKnown] {
    return git::BranchCleanup::inspect(directory, remoteName, advertised, advertisementKnown);
  }));
}

void ReferenceView::setHierarchical(bool enabled) {
  mHierarchical = enabled;
  static_cast<Header *>(header())->setUnified(enabled);
  auto proxy = static_cast<FilterProxyModel *>(model());
  proxy->setRecursiveFilteringEnabled(enabled);
  proxy->setFilterRole(enabled ? int(FilterTextRole) : int(Qt::DisplayRole));
  setIndentation(enabled ? 14 : 20);
  setRootIndex(QModelIndex());
  setRootIsDecorated(enabled);
  static_cast<ReferenceModel *>(mSource)->setHierarchical(enabled);
}

void ReferenceView::restoreExpansion() {
  mRestoringExpansion = true;
  expandAll();
  if (static_cast<Header *>(header())->field()->text().isEmpty()) {
    for (const auto &path : mCollapsedPaths) {
      const auto indexes = model()->match(model()->index(0, 0), Qt::EditRole, path, 1,
          Qt::MatchFixedString | Qt::MatchRecursive);
      if (!indexes.isEmpty()) collapse(indexes.first());
    }
  }
  mRestoringExpansion = false;
}

ReferenceView::~ReferenceView() {
  for (const auto &connection : mDerivedConnections) disconnect(connection);
}

void ReferenceView::resetTabIndex() {
  if (mHierarchical) {
    if (rootIndex().isValid()) setRootIndex(QModelIndex());
    restoreExpansion();
    return;
  }
  QModelIndex root = currentIndex();
  while (root.parent().isValid())
    root = root.parent();

  static_cast<Header *>(header())->tabs()->setCurrentIndex(root.row());
}

QModelIndex ReferenceView::firstBranch() {
  auto index = static_cast<ReferenceModel *>(mSource)->firstBranch();
  index = static_cast<FilterProxyModel *>(model())->mapFromSource(index);
  if (!index.isValid())
    return QModelIndex();
  return index;
}

QModelIndex ReferenceView::firstTag() {
  auto index = static_cast<ReferenceModel *>(mSource)->firstTag();
  index = static_cast<FilterProxyModel *>(model())->mapFromSource(index);
  if (!index.isValid())
    return QModelIndex();
  return index;
}

QModelIndex ReferenceView::firstRemote() {
  auto index = static_cast<ReferenceModel *>(mSource)->firstRemote();
  index = static_cast<FilterProxyModel *>(model())->mapFromSource(index);
  if (!index.isValid())
    return QModelIndex();
  return index;
}

git::Reference ReferenceView::currentReference() const {
  return currentIndex().data(Qt::UserRole).value<git::Reference>();
}

bool ReferenceView::eventFilter(QObject *watched, QEvent *event) {
  if (event->type() != QEvent::KeyPress)
    return false;

  QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
  switch (keyEvent->key()) {
    case Qt::Key_Up:
    case Qt::Key_Down:
      keyPressEvent(keyEvent);
      return true;
  }

  return false;
}

QString ReferenceView::kindString(const git::Reference &ref) {
  if (ref.isLocalBranch())
    return tr("Branch");

  if (ref.isRemoteBranch())
    return tr("Remote");

  if (ref.isTag())
    return tr("Tag");

  return QString();
}

void ReferenceView::checkout(git::Reference &ref) {
  RepoView::parentView(this)->checkout(ref);
}

void ReferenceView::showEvent(QShowEvent *event) {
  resetTabIndex();
  setFocus();

  QTreeView::showEvent(event);
  if (mHierarchical) restoreExpansion();
}

void ReferenceView::contextMenuEvent(QContextMenuEvent *event) {
  QModelIndex index = indexAt(event->pos());
  const auto stash = index.data(StashCommitRole).value<git::Commit>();
  if (stash.isValid()) {
    QMenu menu(this);
    menu.setObjectName("StashContextMenu");
    auto view = RepoView::parentView(this);
    auto apply = menu.addAction(tr("Apply Stash"), [view, stash] {
      view->runStashAction(stash, RepoView::ApplyStash);
    });
    auto pop = menu.addAction(tr("Pop Stash"), [view, stash] {
      view->runStashAction(stash, RepoView::PopStash);
    });
    menu.addAction(tr("Rename Stash…"), [view, stash] { view->promptToRenameStash(stash); });
    menu.addAction(tr("Drop Stash…"), [view, stash] { view->promptToDropStash(stash); });
    apply->setEnabled(!view->repo().isBare());
    pop->setEnabled(!view->repo().isBare());
    menu.exec(event->globalPos());
    return;
  }
  const auto subtree = index.data(SubtreeRecordRole).value<git::SubtreeWorkflow::Record>();
  const auto subtreeActions = [this, subtree](QMenu &menu) {
    for (const auto &operation : QList<QPair<QString, git::SubtreeWorkflow::Action>>{
        {tr("Pull Subtree…"), git::SubtreeWorkflow::Pull}, {tr("Split Subtree…"), git::SubtreeWorkflow::Split},
        {tr("Push Subtree…"), git::SubtreeWorkflow::Push}}) {
      auto action = menu.addAction(operation.first, this, [this, subtree, kind = operation.second] {
        emit subtreeOperationRequested(kind, subtree);
      });
      action->setObjectName(operation.second == git::SubtreeWorkflow::Pull ? "subtree.pull" :
          operation.second == git::SubtreeWorkflow::Split ? "subtree.split" : "subtree.push");
    }
  };
  git::Reference ref = index.data(Qt::UserRole).value<git::Reference>();
  if (!ref.isValid()) {
    if (!subtree.prefix.isEmpty()) {
      QMenu menu; menu.setObjectName("SubtreeContextMenu"); subtreeActions(menu); menu.exec(event->globalPos());
    }
    return;
  }

  QMenu menu;
  if (!subtree.prefix.isEmpty()) { menu.setObjectName("SubtreeContextMenu"); subtreeActions(menu); menu.addSeparator(); }
  QAction *checkout =
      menu.addAction(Icons::get("arrow-right"), tr("Checkout"), [this, &ref] { this->checkout(ref); });

  RepoView *view = RepoView::parentView(this);
  checkout->setEnabled(!ref.isHead() && !ref.isStash() && !view->repo().isBare());

  menu.addSeparator();

  if (ref.isLocalBranch()) {
    QAction *rename = menu.addAction(tr("Rename"), [this, ref] {
      RepoView::parentView(this)->promptToRenameBranch(git::Branch(ref));
    });
    rename->setObjectName("branch.rename");
  }

  if (ref.isTag() || ref.isLocalBranch()) {
    QAction *remove = menu.addAction(tr("Delete"), [this, ref] {
      if (ref.isTag()) {
        DeleteTagDialog *dialog = new DeleteTagDialog(ref, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();

      } else {
        DeleteBranchDialog *dialog = new DeleteBranchDialog(ref, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
      }
    });

    remove->setEnabled(ref.isTag() || !ref.isHead());
  }

  if (ref.isTag()) {
    git::Remote remote = ref.repo().defaultRemote();
    if (remote.isValid()) {
      menu.addAction(tr("Push Tag to %1").arg(remote.name()),
                     [ref, view, remote] { view->push(remote, ref); });
    }
  }

  if (ref.isRemoteBranch()) {
    menu.addAction(tr("New Local Branch"), [this, ref] {
      QString local = ref.name().section('/', 1);
      RepoView::parentView(this)->createBranch(local, ref.target(), ref, true);
    });
  }

  menu.addSeparator();

  QAction *merge = menu.addAction(tr("Merge..."), [this, ref] {
    RepoView *view = RepoView::parentView(this);
    MergeDialog *dialog = new MergeDialog(RepoView::Merge, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      view->merge(dialog->flags(), dialog->reference());
    });

    dialog->setReference(ref);
    dialog->open();
  });

  QAction *rebase = menu.addAction(tr("Rebase..."), [this, ref] {
    RepoView *view = RepoView::parentView(this);
    MergeDialog *dialog = new MergeDialog(RepoView::Rebase, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      view->merge(dialog->flags(), dialog->reference());
    });

    dialog->setReference(ref);
    dialog->open();
  });

  QAction *squash = menu.addAction(tr("Squash..."), [this, ref] {
    RepoView *view = RepoView::parentView(this);
    MergeDialog *dialog = new MergeDialog(RepoView::Squash, view->repo(), view);
    connect(dialog, &QDialog::accepted, [view, dialog] {
      view->merge(dialog->flags(), dialog->reference());
    });

    dialog->setReference(ref);
    dialog->open();
  });

  bool isStash = ref.isStash();
  merge->setEnabled(!isStash);
  rebase->setEnabled(!isStash);
  squash->setEnabled(!isStash);

  menu.exec(event->globalPos());
}

#include "ReferenceView.moc"
