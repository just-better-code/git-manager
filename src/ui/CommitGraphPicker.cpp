// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "CommitGraphPicker.h"
#include "CommitList.h"
#include "Icons.h"
#include "git/Config.h"
#include <QAbstractListModel>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>

namespace {
struct RefDescription { QString qualified, name, group, folderIcon; };
}

CommitGraphPicker::CommitGraphPicker(const git::Repository &repo, QWidget *parent)
    : QWidget(parent), mRepo(repo) {
  setObjectName("CommitGraphPicker");
  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  auto tools = new QHBoxLayout;
  mFilter = new QLineEdit(this);
  mFilter->setObjectName("CommitGraphFilter");
  mFilter->setPlaceholderText(tr("Filter subject, commit ID or author"));
  mFilter->setToolTip(tr("Search subjects, IDs and authors. Graph edges are hidden in filtered results because intervening commits are omitted."));
  mFilter->setClearButtonEnabled(true);
  tools->addWidget(mFilter, 1);
  auto branches = new QPushButton(tr("Branches…"), this);
  branches->setObjectName("CommitGraphBranches");
  tools->addWidget(branches);
  layout->addLayout(tools);
  mModel = CommitList::createPickerModel(repo, this);
  mGraph = new QListView(this);
  mGraph->setObjectName("CommitGraphView");
  mGraph->setProperty("readOnlyCommitPicker", true);
  mGraph->setContextMenuPolicy(Qt::NoContextMenu);
  mGraph->setSelectionMode(QAbstractItemView::SingleSelection);
  mGraph->setUniformItemSizes(true);
  mGraph->setModel(mModel);
  mGraph->setItemDelegate(CommitList::createPickerDelegate(repo, mGraph));
  layout->addWidget(mGraph, 1);
  auto targetRow = new QHBoxLayout;
  targetRow->addWidget(new QLabel(tr("Commit or reference:"), this));
  mTargetInput = new QLineEdit(this);
  mTargetInput->setObjectName("CommitGraphTarget");
  mTargetInput->setPlaceholderText(tr("Commit ID, branch or tag"));
  targetRow->addWidget(mTargetInput, 1);
  auto select = new QPushButton(tr("Select"), this);
  select->setObjectName("CommitGraphResolve");
  targetRow->addWidget(select);
  layout->addLayout(targetRow);
  mStatus = new QLabel(tr("Loading branches…"), this);
  mStatus->setObjectName("CommitGraphStatus");
  mStatus->setTextFormat(Qt::PlainText);
  layout->addWidget(mStatus);
  mBranchesDialog = new QDialog(this);
  mBranchesDialog->setObjectName("CommitGraphBranchesDialog");
  mBranchesDialog->setWindowTitle(tr("Select shown branches"));
  mBranchesDialog->setWindowFlag(Qt::WindowMaximizeButtonHint);
  mBranchesDialog->resize(480, 520);
  auto branchLayout = new QVBoxLayout(mBranchesDialog);
  auto help = new QLabel(tr("Choose the roots whose reachable commits appear in the graph."), mBranchesDialog);
  help->setWordWrap(true);
  branchLayout->addWidget(help);
  mBranches = new QTreeWidget(mBranchesDialog);
  mBranches->setObjectName("CommitGraphRoots");
  mBranches->setHeaderHidden(true);
  branchLayout->addWidget(mBranches, 1);
  mIncludeTracked = new QCheckBox(tr("Include tracked remote branches"), mBranchesDialog);
  mIncludeTracked->setObjectName("CommitGraphIncludeTracked");
  mIncludeTracked->setChecked(true);
  branchLayout->addWidget(mIncludeTracked);
  auto close = new QDialogButtonBox(QDialogButtonBox::Close, mBranchesDialog);
  branchLayout->addWidget(close);
  connect(close, &QDialogButtonBox::rejected, mBranchesDialog, &QDialog::reject);
  connect(branches, &QPushButton::clicked, mBranchesDialog, &QDialog::show);
  mDebounce.setSingleShot(true);
  mDebounce.setInterval(120);
  connect(&mDebounce, &QTimer::timeout, this, &CommitGraphPicker::reload);
  connect(mFilter, &QLineEdit::textChanged, this, [this] {
    if (!mProgrammatic) clearTarget();
    mDebounce.start();
  });
  connect(select, &QPushButton::clicked, this, &CommitGraphPicker::resolveTarget);
  connect(mTargetInput, &QLineEdit::returnPressed, this, &CommitGraphPicker::resolveTarget);
  connect(mBranches, &QTreeWidget::itemChanged, this, [this] { readRoots(); });
  connect(mIncludeTracked, &QCheckBox::toggled, this, [this] { clearTarget(); mDebounce.start(); });
  connect(mModel, SIGNAL(loadingChanged(bool)), this, SLOT(pickerLoadingChanged(bool)));
  connect(mModel, &QAbstractItemModel::rowsInserted, this, [this] { selectPending(); });
  connect(mGraph->selectionModel(), &QItemSelectionModel::currentChanged, this,
      [this](const QModelIndex &current) {
    if (mProgrammatic || !current.isValid()) return;
    const auto commit = current.data(CommitList::CommitRole).value<git::Commit>();
    if (!commit.isValid()) return;
    mPendingSelection = false;
    if (commit.id().toString() != mSelectedId) mReference = {};
    mTarget = commit;
    mSelectedId = commit.id().toString();
    mTargetInput->setText(mReference.isValid() ? mReference.qualifiedName() : mSelectedId);
    mStatus->setText(commit.shortId() + "  " + commit.summary());
    emit targetChanged();
  });
  loadReferences();
}

CommitGraphPicker::~CommitGraphPicker() {
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
  if (mReferenceWatcher) mReferenceWatcher->waitForFinished();
}

bool CommitGraphPicker::isLoading() const {
  return mLoadingRefs || mDebounce.isActive() || mPendingSelection || mModel->property("loading").toBool();
}

void CommitGraphPicker::clearTarget() {
  mTarget = {};
  mReference = {};
  mSelectedId.clear();
  mPendingSelection = false;
  mTargetInput->clear();
  mGraph->selectionModel()->clear();
  mStatus->setText(tr("Select a commit or reference."));
  emit targetChanged();
}

void CommitGraphPicker::reload() {
  if (mLoadingRefs) return;
  mDebounce.stop();
  mSelectionScanRow = 0;
  mPendingSelection = !mSelectedId.isEmpty();
  CommitList::configurePicker(mModel, mRoots, mFilter->text(), mIncludeTracked->isChecked());
}

void CommitGraphPicker::pickerLoadingChanged(bool loading) {
  if (loading) mStatus->setText(tr("Loading graph…"));
  else {
    selectPending();
    if (mTarget.isValid()) mStatus->setText(mTarget.shortId() + "  " + mTarget.summary());
    else mStatus->setText(mModel->rowCount() ? tr("Select a commit or reference.") : tr("No matching commits."));
  }
}

void CommitGraphPicker::selectPending() {
  if (mSelectedId.isEmpty() || !mPendingSelection) return;
  for (int row = mSelectionScanRow; row < mModel->rowCount(); ++row) {
    const auto index = mModel->index(row, 0);
    if (index.data(CommitList::CommitRole).value<git::Commit>().id().toString() == mSelectedId) {
      QScopedValueRollback guard(mProgrammatic, true);
      mGraph->setCurrentIndex(index);
      mGraph->scrollTo(index);
      mPendingSelection = false;
      return;
    }
  }
  mSelectionScanRow = mModel->rowCount();
  if (mModel->canFetchMore({})) {
    QTimer::singleShot(0, this, [this] {
      if (mPendingSelection && mModel->canFetchMore({})) mModel->fetchMore({});
    });
  } else if (!mModel->property("loading").toBool()) {
    mPendingSelection = false;
  }
}

git::Commit CommitGraphPicker::target() const {
  // Model rows belong to a private reader which is destroyed with the picker.
  // Export a commit owned by the caller's repository for delayed operations.
  return mTarget.isValid() ? mRepo.lookupCommit(mTarget.id()) : git::Commit();
}

void CommitGraphPicker::setCommit(const git::Commit &commit) {
  if (!commit.isValid()) { clearTarget(); return; }
  QScopedValueRollback guard(mProgrammatic, true);
  mTarget = commit;
  mReference = {};
  mSelectedId = commit.id().toString();
  mTargetInput->setText(mSelectedId);
  if (!mRoots.contains(mSelectedId)) mRoots << mSelectedId;
  mFilter->clear();
  mDebounce.start();
  mStatus->setText(commit.shortId() + "  " + commit.summary());
  emit targetChanged();
}

void CommitGraphPicker::setReference(const git::Reference &ref) {
  if (!ref.isValid() || !ref.target().isValid()) { clearTarget(); return; }
  QScopedValueRollback guard(mProgrammatic, true);
  mReference = ref;
  mTarget = ref.target();
  mSelectedId = mTarget.id().toString();
  mTargetInput->setText(ref.qualifiedName());
  if (!mRoots.contains(ref.qualifiedName())) mRoots << ref.qualifiedName();
  updateRootChecks();
  mFilter->clear();
  mDebounce.start();
  mStatus->setText(mTarget.shortId() + "  " + mTarget.summary());
  emit targetChanged();
}

void CommitGraphPicker::setRoots(const QStringList &roots) {
  mRootsExplicit = true;
  mRoots = roots;
  clearTarget();
  updateRootChecks();
  mDebounce.start();
}

void CommitGraphPicker::setIncludeTrackedRemoteBranches(bool include) { mIncludeTracked->setChecked(include); }

void CommitGraphPicker::updateRootChecks() {
  QSignalBlocker blocker(mBranches);
  for (QTreeWidgetItemIterator it(mBranches); *it; ++it) {
    const auto name = (*it)->data(0, Qt::UserRole).toString();
    if (!name.isEmpty()) (*it)->setCheckState(0, mRoots.contains(name) ? Qt::Checked : Qt::Unchecked);
  }
}

void CommitGraphPicker::readRoots() {
  mRootsExplicit = true;
  mRoots.clear();
  for (QTreeWidgetItemIterator it(mBranches); *it; ++it) {
    const auto name = (*it)->data(0, Qt::UserRole).toString();
    if (!name.isEmpty() && (*it)->checkState(0) == Qt::Checked) mRoots << name;
  }
  clearTarget();
  mDebounce.start();
}

void CommitGraphPicker::resolveTarget() {
  const auto text = mTargetInput->text().trimmed();
  for (const auto &name : {text, "refs/heads/" + text, "refs/remotes/" + text, "refs/tags/" + text}) {
    auto ref = mRepo.lookupRef(name);
    if (ref.isValid()) { setReference(ref); return; }
  }
  static const QRegularExpression id("^[a-fA-F0-9]{4,64}$");
  if (id.match(text).hasMatch()) {
    auto commit = mRepo.lookupCommit(text);
    if (commit.isValid()) { setCommit(commit); return; }
  }
  clearTarget();
  mTargetInput->setText(text);
  mStatus->setText(tr("No commit or reference matches '%1'.").arg(text));
}

void CommitGraphPicker::loadReferences() {
  mReferenceReader = git::Repository::open(mRepo.workdir().path());
  const auto repo = mReferenceReader;
  auto watcher = new QFutureWatcher<QList<RefDescription>>(this);
  mReferenceWatcher = watcher;
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
    const auto refs = watcher->result();
    watcher->deleteLater();
    mReferenceWatcher = nullptr;
    QSignalBlocker blocker(mBranches);
    auto head = new QTreeWidgetItem(mBranches, {tr("HEAD")});
    head->setData(0, Qt::UserRole, QStringLiteral("HEAD"));
    head->setFlags(head->flags() | Qt::ItemIsUserCheckable);
    head->setIcon(0, Icons::get("git-commit-horizontal"));
    QMap<QString, QTreeWidgetItem *> groups;
    auto group = [&](const QString &key, const QString &label, const QString &icon) {
      if (groups.contains(key)) return groups.value(key);
      auto item = new QTreeWidgetItem(mBranches, {label});
      item->setIcon(0, Icons::get(icon));
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
      groups[key] = item;
      return item;
    };
    auto local = group(":local", tr("Local Branches"), "git-branch");
    for (const auto &ref : refs) {
      if (!mRootsExplicit && !mRoots.contains(ref.qualified)) mRoots << ref.qualified;
      auto parent = ref.group == ":local" ? local : ref.group == ":tags"
          ? group(":tags", tr("Tags"), "tag") : group(ref.group, ref.group, "cloud");
      const auto parts = ref.name.split('/');
      for (int i = 0; i + 1 < parts.size(); ++i) {
        QTreeWidgetItem *folder = nullptr;
        for (int n = 0; n < parent->childCount(); ++n)
          if (parent->child(n)->text(0) == parts[i]) folder = parent->child(n);
        if (!folder) {
          folder = new QTreeWidgetItem(parent, {parts[i]});
          folder->setIcon(0, Icons::get(i == 0 ? ref.folderIcon : "folder-open"));
          folder->setFlags(folder->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        }
        parent = folder;
      }
      auto leaf = new QTreeWidgetItem(parent, {parts.last()});
      leaf->setData(0, Qt::UserRole, ref.qualified);
      leaf->setToolTip(0, ref.qualified);
      leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
      leaf->setIcon(0, Icons::get(ref.group == ":tags" ? "tag" : "git-branch"));
    }
    if (!mRootsExplicit && !mRoots.contains("HEAD")) mRoots.prepend("HEAD");
    mLoadingRefs = false;
    updateRootChecks();
    mBranches->expandToDepth(0);
    reload();
  });
  watcher->setFuture(QtConcurrent::run([repo] {
    QList<RefDescription> result;
    if (!repo.isValid()) return result;
    const auto config = repo.gitConfig();
    for (const auto &ref : repo.refs()) {
      if (!ref.isLocalBranch() && !ref.isRemoteBranch() && !ref.isTag()) continue;
      QString name = ref.name();
      QString group = ref.isTag() ? ":tags" : ":local";
      if (ref.isRemoteBranch()) { group = name.section('/', 0, 0); name = name.section('/', 1); }
      QString icon = "folder-open";
      for (const auto &topic : {QString("feature"), QString("release"), QString("hotfix"), QString("support")}) {
        const auto prefix = config.value<QString>("gitflow.branch." + topic + ".prefix",
            config.value<QString>("gitflow.prefix." + topic, topic + "/"));
        if (!prefix.isEmpty() && name.startsWith(prefix))
          icon = topic == "feature" ? "folder-git-2" : topic == "release" ? "folder-check"
              : topic == "hotfix" ? "folder-cog" : "folder-heart";
      }
      result << RefDescription{ref.qualifiedName(), name, group, icon};
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
      return a.group == b.group ? a.name < b.name : a.group < b.group;
    });
    return result;
  }));
}
