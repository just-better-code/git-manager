//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "ReferenceView.h"
#include "MenuBar.h"
#include "ContextMenuAction.h"
#include "Icons.h"
#include "RepoView.h"
#include "MainWindow.h"
#include "TabBar.h"
#include "dialogs/DeleteBranchDialog.h"
#include "dialogs/DeleteTagDialog.h"
#include "dialogs/MergeDialog.h"
#include "dialogs/RemoteDialog.h"
#include "dialogs/ResetDialog.h"
#include "ui/ReferenceList.h"
#include "git/Branch.h"
#include "git/Config.h"
#include "git/Repository.h"
#include "git/TagRef.h"
#include "log/LogEntry.h"
#include <QAbstractItemModel>
#include <QApplication>
#include <QClipboard>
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
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QStyle>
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
  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override {
    const auto alert = index.data(ReferenceView::AlertTrackingRole).toStringList();
    if (alert.size() != 2) { QStyledItemDelegate::paint(painter, option, index); return; }
    QStyleOptionViewItem base(option);
    initStyleOption(&base, index);
    base.text = alert[0];
    auto style = base.widget->style();
    style->drawControl(QStyle::CE_ItemViewItem, &base, painter, base.widget);
    const auto textRect = style->subElementRect(QStyle::SE_ItemViewItemText, &base, base.widget);
    const auto left = textRect.left() + base.fontMetrics.horizontalAdvance(alert[0]);
    if (left >= textRect.right()) return;
    painter->save();
    painter->setClipRect(textRect);
    painter->setPen(QColor("#d42b2b"));
    painter->drawText(QRect(left, textRect.top(), textRect.right() - left, textRect.height()),
                      Qt::AlignVCenter | Qt::AlignLeft, alert[1]);
    painter->restore();
  }
  void initStyleOption(QStyleOptionViewItem *option,
                       const QModelIndex &index) const override {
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
      findChild<QDialog *>("MissingUpstreamCleanup")) return;
  setProperty("cleanupReading", true);
  const auto directory = mRepo.workdir().path();
  const auto expectedRemote = mRepo.lookupRemote(remoteName);
  if (!expectedRemote.isValid()) { setProperty("cleanupReading", false); return; }
  auto watcher = new QFutureWatcher<git::BranchCleanupResult>(this);
  connect(watcher, &QFutureWatcher<git::BranchCleanupResult>::finished, this, [=] {
    setProperty("cleanupReading", false);
    const auto result = watcher->result(); watcher->deleteLater();
    if (!result.error.isEmpty()) {
      auto error = new QMessageBox(QMessageBox::Warning, tr("Missing upstream branches"), result.error, QMessageBox::Ok, this);
      error->setAttribute(Qt::WA_DeleteOnClose); error->open(); return;
    }
    if (advertisementKnown)
      static_cast<ReferenceModel *>(mSource)->setConfirmedMissingUpstreams(result.branches);
    QStringList review;
    for (const auto &branch : result.branches)
      review << branch.name + '\t' + branch.oid + '\t' + branch.upstream + '\t' + branch.upstreamOid + '\t' + branch.warning + '\t' + QString::number(branch.unmerged) + '\t' + QString::fromUtf8(branch.rawUrls) + '\t' + QString::fromUtf8(branch.fetchMappings);
    review.sort();
    const auto fingerprint = review.join('\n');
    if (result.branches.isEmpty()) { mLastCleanupReview.clear(); return; }
    if (fingerprint == mLastCleanupReview) return;
    mLastCleanupReview = fingerprint;
    auto dialog = new QDialog(this); dialog->setObjectName("MissingUpstreamCleanup");
    dialog->setAttribute(Qt::WA_DeleteOnClose); dialog->setWindowTitle(tr("Remote branches deleted"));
    dialog->setWindowModality(Qt::WindowModal); dialog->resize(850, 420);
    auto layout = new QVBoxLayout(dialog);
    auto explanation = new QLabel(tr("These branches were deleted from origin. Keep your local copies, or select local branches to delete. "
        "Deleting an unmerged branch discards commits that may exist only on that branch and requires confirmation. Branches in use remain protected."), dialog);
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto list = new QTreeWidget(dialog); list->setObjectName("MissingUpstreamBranches");
    list->setHeaderLabels({tr("Local branch"), tr("Reason"), tr("Safety")});
    for (const auto &branch : result.branches) {
      auto item = new QTreeWidgetItem(list, {branch.name.mid(11), tr("Remote branch deleted"),
          !branch.warning.isEmpty() ? branch.warning : branch.unmerged ? tr("Unmerged commits; confirmation required") : tr("Merged; can be deleted")});
      item->setToolTip(1, branch.upstream);
      item->setData(0, Qt::UserRole, branch.name);
      if (branch.warning.isEmpty()) { item->setFlags(item->flags() | Qt::ItemIsUserCheckable); item->setCheckState(0, Qt::Unchecked); }
      else item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    for (int column = 0; column < 3; ++column) list->resizeColumnToContents(column);
    layout->addWidget(list, 1);
    auto status = new QLabel(dialog); status->setWordWrap(true); layout->addWidget(status);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Keep Local Branches"));
    auto remove = buttons->addButton(tr("Delete Selected"), QDialogButtonBox::ActionRole);
    remove->setObjectName("DeleteMissingUpstreamBranches"); remove->setEnabled(false);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(list, &QTreeWidget::itemChanged, dialog, [=] {
      bool selected = false;
      for (int row = 0; row < list->topLevelItemCount(); ++row) selected |= list->topLevelItem(row)->checkState(0) == Qt::Checked;
      remove->setEnabled(selected);
    });
    connect(remove, &QPushButton::clicked, dialog, [=] {
      QStringList unmerged;
      for (int row = 0; row < list->topLevelItemCount(); ++row) {
        const auto item = list->topLevelItem(row);
        if (item->checkState(0) != Qt::Checked) continue;
        for (const auto &branch : result.branches)
          if (branch.name == item->data(0, Qt::UserRole).toString() && branch.unmerged)
            unmerged << branch.name.mid(11);
      }
      if (!unmerged.isEmpty()) {
        const auto answer = QMessageBox::warning(dialog, tr("Delete unmerged local branches?"),
            tr("The following local branches contain commits not merged into the current branch:\n%1\n\nDelete them anyway?")
                .arg(unmerged.join('\n')),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) return;
      }
      QStringList failures;
      for (int row = 0; row < list->topLevelItemCount(); ++row) {
        auto item = list->topLevelItem(row);
        if (item->checkState(0) != Qt::Checked) continue;
        const auto name = item->data(0, Qt::UserRole).toString();
        for (const auto &branch : result.branches) {
          if (branch.name != name) continue;
          const auto removed = git::BranchCleanup::remove(directory, branch, branch.unmerged);
          if (removed.removed) {
            item->setCheckState(0, Qt::Unchecked); item->setDisabled(true); item->setText(2, tr("Deleted"));
            emit mRepo.notifier()->referenceRemoved(branch.name);
          }
          if (!removed.error.isEmpty()) failures << branch.name.mid(11) + ": " + removed.error;
        }
      }
      if (failures.isEmpty()) dialog->accept();
      else {
        const auto reason = failures.join('\n');
        status->setText(reason);
        MainWindow::showOperationError(dialog, tr("Delete local branches"), reason, directory);
      }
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

void ReferenceView::promptToDeleteBranch(const git::Reference &ref) {
  if (mPopup || !ref.isValid() || !ref.isLocalBranch() || ref.isHead()) return;
  if (auto view = RepoView::parentView(this)) view->promptToDeleteBranch(ref);
}

void ReferenceView::keyPressEvent(QKeyEvent *event) {
  if (event->matches(QKeySequence::Copy)) {
    MenuBar::copyObjectSelection(this);
    event->accept();
    return;
  }
  if (!mPopup && !event->isAutoRepeat() && event->modifiers() == Qt::NoModifier) {
    const auto selected = selectionModel()->selectedRows();
    const auto target = selected.size() == 1 ? selected.first() : QModelIndex();
    const auto ref = target.data(Qt::UserRole).value<git::Reference>();
    const bool stash = target.data(StashCommitRole).value<git::Commit>().isValid();
    QString action;
    if (event->key() == Qt::Key_F2) action = stash ? "stash.rename" : ref.isLocalBranch() ? "branch.rename" : QString();
    if (event->key() == Qt::Key_Delete) action = stash ? "stash.drop" : ref.isLocalBranch() ? "branch.delete" : ref.isTag() ? "reference.delete" : QString();
    if (!action.isEmpty()) {
      event->accept();
      showContextMenu(target, {}, action);
      return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && target.isValid()) {
      event->accept();
      emit doubleClicked(target);
      return;
    }
  }
  QTreeView::keyPressEvent(event);
}

void ReferenceView::contextMenuEvent(QContextMenuEvent *event) {
  const auto index = event->reason() == QContextMenuEvent::Keyboard ? currentIndex() : indexAt(event->pos());
  showContextMenu(index, event->globalPos());
}

void ReferenceView::showContextMenu(const QModelIndex &index, const QPoint &globalPos, const QString &requestedAction) {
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
    menu.addAction(tr("Rename Stash…"), [view, stash] { view->promptToRenameStash(stash); })->setObjectName("stash.rename");
    menu.addAction(tr("Drop Stash…"), [view, stash] { view->promptToDropStash(stash); })->setObjectName("stash.drop");
    apply->setEnabled(!view->repo().isBare());
    pop->setEnabled(!view->repo().isBare());
    presentContextMenu(menu, globalPos, requestedAction);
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
      QMenu menu; menu.setObjectName("SubtreeContextMenu"); subtreeActions(menu); presentContextMenu(menu, globalPos, requestedAction);
    }
    return;
  }

  RepoView *view = RepoView::parentView(this);
  if (ref.isLocalBranch() && !mPopup && view) {
    QMenu menu(this); menu.setObjectName("BranchContextMenu");
    const auto branch = git::Branch(ref);
    auto checkout = menu.addAction(tr("Check Out…"), [view, ref] { view->checkout(ref); });
    checkout->setObjectName("branch.checkout");
    checkout->setEnabled(!ref.isHead() && !view->repo().isBare());
    menu.addSeparator();
    auto integration = [view, ref](RepoView::MergeFlags flags) {
      auto dialog = new MergeDialog(flags, view->repo(), view);
      connect(dialog, &QDialog::accepted, view, [view, dialog] {
        const auto chosen = dialog->reference();
        view->merge(dialog->flags(), chosen,
            chosen.isValid() ? git::AnnotatedCommit() : dialog->target().annotatedCommit());
      });
      dialog->setReference(ref); dialog->open();
    };
    auto merge = menu.addAction(tr("Merge…"), [integration] { integration(RepoView::Merge); });
    merge->setObjectName("branch.merge");
    auto rebase = menu.addAction(tr("Rebase…"), [integration] { integration(RepoView::Rebase); });
    rebase->setObjectName("branch.rebase");
    auto fastForward = menu.addAction(tr("Fast-Forward Merge"), [view, ref] {
      view->merge(RepoView::MergeFlags(RepoView::Merge) | RepoView::FastForward, ref);
    });
    fastForward->setObjectName("branch.fastForward");
    for (auto action : {merge, rebase, fastForward})
      action->setEnabled(!ref.isHead() && !view->repo().isBare());
    menu.addSeparator();
    auto push = menu.addAction(tr("Push"), [view, ref, branch] {
      const auto configured = view->repo().gitConfig().value<QString>("branch." + branch.name() + ".remote");
      view->push(configured.isEmpty() ? git::Remote() : view->repo().lookupRemote(configured), ref);
    });
    push->setObjectName("branch.push");
    auto pushTo = menu.addAction(tr("Push To…"), [view, ref] {
      auto dialog = new RemoteDialog(RemoteDialog::Push, view);
      if (auto refs = dialog->findChild<ReferenceList *>()) refs->select(ref);
      dialog->open();
    });
    pushTo->setObjectName("branch.pushTo");
    menu.addSeparator();
    auto log = menu.addAction(tr("Log"), [view, ref] {
      view->setWorkspaceLayout(RepoView::HistoryLayout);
      view->selectCommit(ref.target(), {});
      view->focusPanel(RepoView::JournalPanel);
    });
    log->setObjectName("branch.log");
    auto openReset = [view, ref] {
      auto dialog = new ResetDialog(view->repo(), view);
      dialog->setCommit(ref.target());
      connect(dialog, &ResetDialog::resetFinished, view, [view](const QString &error, bool attempted) {
        if (attempted) view->refresh(true);
        if (!error.isEmpty()) MainWindow::showOperationError(view, QObject::tr("Reset"), error,
            view->repo().workdir().path());
      });
      dialog->show();
    };
    auto reset = menu.addAction(tr("Reset…"), openReset);
    reset->setObjectName("branch.reset");
    auto advanced = menu.addAction(tr("Reset Advanced…"), openReset);
    advanced->setObjectName("branch.resetAdvanced");
    for (auto action : {reset, advanced})
      action->setEnabled(!view->repo().isBare() && view->repo().head().isLocalBranch());
    menu.addSeparator();
    auto rename = menu.addAction(tr("Rename…"), [view, branch] { view->promptToRenameBranch(branch); });
    rename->setObjectName("branch.rename");
    auto remove = menu.addAction(tr("Delete…"), [this, ref] { promptToDeleteBranch(ref); });
    remove->setObjectName("branch.delete"); remove->setEnabled(!ref.isHead());
    menu.addSeparator();
    auto track = menu.addAction(tr("Set Tracked Branch…"), [view, ref] {
      auto dialog = new QDialog(view); dialog->setAttribute(Qt::WA_DeleteOnClose);
      dialog->setObjectName("SetTrackedBranchDialog"); dialog->setWindowTitle(tr("Set Tracked Branch"));
      auto layout = new QFormLayout(dialog);
      auto refs = new ReferenceList(view->repo(), ReferenceView::RemoteBranches, dialog);
      layout->addRow(tr("Tracked branch:"), refs);
      auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
      layout->addRow(buttons);
      connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
      connect(buttons, &QDialogButtonBox::accepted, dialog, [view, dialog, refs, ref] {
        const auto chosen = refs->currentReference();
        const auto current = view->repo().lookupRef(ref.qualifiedName());
        const auto target = view->repo().lookupRef(chosen.qualifiedName());
        if (!chosen.isRemoteBranch() || !current.isLocalBranch() || current.target().id() != ref.target().id() ||
            !target.isRemoteBranch()) {
          MainWindow::showOperationError(dialog, QObject::tr("Set Tracked Branch"),
              QObject::tr("The selected branch changed. Reopen tracking settings."), view->repo().workdir().path());
          return;
        }
        git::Branch(current).setUpstream(git::Branch(target));
        const auto updated = git::Branch(view->repo().lookupRef(ref.qualifiedName())).upstream();
        if (!updated.isValid() || updated.qualifiedName() != target.qualifiedName()) {
          MainWindow::showOperationError(dialog, QObject::tr("Set Tracked Branch"),
              git::Repository::lastError(), view->repo().workdir().path());
          return;
        }
        dialog->accept();
      });
      dialog->open();
    });
    track->setObjectName("branch.setTracked");
    auto stop = menu.addAction(tr("Stop Tracking…"), [view, ref] {
      auto current = git::Branch(view->repo().lookupRef(ref.qualifiedName()));
      if (!current.isValid() || current.target().id() != ref.target().id()) {
        MainWindow::showOperationError(view, QObject::tr("Stop Tracking"),
            QObject::tr("The selected branch changed. Reopen its menu."), view->repo().workdir().path());
        return;
      }
      current.setUpstream(git::Branch());
      const auto config = view->repo().gitConfig();
      if (!config.value<QString>("branch." + current.name() + ".remote").isEmpty() ||
          !config.value<QString>("branch." + current.name() + ".merge").isEmpty())
        MainWindow::showOperationError(view, QObject::tr("Stop Tracking"),
            git::Repository::lastError(), view->repo().workdir().path());
    });
    stop->setObjectName("branch.stopTracking");
    const auto config = view->repo().gitConfig();
    stop->setEnabled(!config.value<QString>("branch." + branch.name() + ".remote").isEmpty() ||
                     !config.value<QString>("branch." + branch.name() + ".merge").isEmpty());
    menu.addSeparator();
    auto copy = menu.addAction(tr("Copy"), [ref] { QApplication::clipboard()->setText(ref.name()); });
    copy->setObjectName("branch.copy");
    presentContextMenu(menu, globalPos, requestedAction);
    return;
  }

  QMenu menu;
  if (!subtree.prefix.isEmpty()) { menu.setObjectName("SubtreeContextMenu"); subtreeActions(menu); menu.addSeparator(); }
  QAction *checkout =
      menu.addAction(Icons::get("arrow-right"), tr("Checkout"), [this, &ref] { this->checkout(ref); });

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

    remove->setObjectName("reference.delete");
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

  presentContextMenu(menu, globalPos, requestedAction);
}

#include "ReferenceView.moc"
