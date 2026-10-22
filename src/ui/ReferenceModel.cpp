#include "ReferenceModel.h"
#include "Debug.h"
#include "git/Signature.h"
#include "git/Tag.h"
#include "git/Branch.h"
#include "git/TagRef.h"
#include "git/Config.h"
#include "git/Remote.h"
#include "Icons.h"

#include <QDateTime>
#include <functional>
#include <QMap>

namespace {
const QString kNowrapFmt = "<span style='white-space: nowrap'>%1</span>";

bool refComparator(const git::Reference &lhs, const git::Reference &rhs) {
  git::Commit lhsCommit = lhs.target();
  git::Commit rhsCommit = rhs.target();
  return (lhsCommit.isValid() && rhsCommit.isValid() &&
          lhsCommit.committer().date() > rhsCommit.committer().date());
}
} // namespace

ReferenceModel::ReferenceModel(const git::Repository &repo,
                               ReferenceView::Kinds kinds, QObject *parent)
    : QAbstractItemModel(parent), mRepo(repo), mKinds(kinds) {
  if (repo.isValid()) {
    git::RepositoryNotifier *notifier = repo.notifier();
    connect(notifier, &git::RepositoryNotifier::referenceAdded, this,
            &ReferenceModel::update);
    connect(notifier, &git::RepositoryNotifier::referenceRemoved, this,
            &ReferenceModel::update);
    connect(notifier, &git::RepositoryNotifier::referenceUpdated, this,
            &ReferenceModel::update);
    connect(notifier, &git::RepositoryNotifier::remoteAdded, this,
            &ReferenceModel::update);
    connect(notifier, &git::RepositoryNotifier::remoteRemoved, this,
            &ReferenceModel::update);
  }
}

int ReferenceModel::referenceTypeToIndex(ReferenceType t) const {
  int index = t;
  // No local branches header exists, so the index must be lowered
  if (!(mKinds & ReferenceView::Kind::LocalBranches)) {
    index--;
  }

  // No remote branches header exists, so the index must be lowered
  if (t != ReferenceType::Branches &&
      !(mKinds & ReferenceView::Kind::RemoteBranches)) {
    index--;
  }
  return index - 1;
}

int ReferenceModel::indexToReferenceType(int index) const {
  int type = index + 1;
  // No local branches header exists, so the index must be lowered
  if (!(mKinds & ReferenceView::Kind::LocalBranches)) {
    type++;
  }

  // No remote branches header exists, so the index must be lowered
  if (type != ReferenceType::Branches &&
      !(mKinds & ReferenceView::Kind::RemoteBranches)) {
    type++;
  }
  return static_cast<ReferenceType>(type);
}

void ReferenceModel::setCommit(const git::Commit &commit) {
  mCommit = commit;
  update();
}

void ReferenceModel::setHierarchical(bool enabled) {
  if (mWantHierarchy == enabled) return;
  mWantHierarchy = enabled;
  update();
}

QModelIndex ReferenceModel::nodeIndex(Node *node) const {
  if (!node || !node->parent) return {};
  for (int row = 0; row < node->parent->children.size(); ++row)
    if (node->parent->children[row].data() == node) return createIndex(row, 0, node);
  return {};
}

void ReferenceModel::buildHierarchy() {
  mRoot.reset(new Node);
  const auto config = mRepo.gitConfig();
  auto folderIcon = [&config](const QString &path) {
    const QList<QPair<QString, QString>> types{{"feature", "folder-git-2"},
        {"release", "folder-check"}, {"hotfix", "folder-cog"}, {"support", "folder-heart"}};
    for (const auto &type : types) {
      const auto prefix = config.value<QString>("gitflow.branch." + type.first + ".prefix",
          config.value<QString>("gitflow.prefix." + type.first, type.first + "/"));
      if (!prefix.isEmpty() && (path.startsWith(prefix) || prefix.startsWith(path))) return type.second;
    }
    return path.startsWith("bugfix/") || path.startsWith("bug/")
        ? QString("folder-cog") : QString("folder-open");
  };
  auto append = [](Node *parent, const QString &text, const QString &path,
                   const QString &icon, const git::Reference &ref = git::Reference()) {
    auto node = QSharedPointer<Node>::create();
    node->parent = parent;
    node->text = text;
    node->path = path;
    node->icon = icon;
    node->ref = ref;
    parent->children << node;
    return node.data();
  };
  Node *stashes = nullptr;
  QMap<QString, Node *> remoteRoots;
  auto remoteRoot = [&](const QString &name) {
    if (remoteRoots.contains(name)) return remoteRoots.value(name);
    auto root = append(mRoot.data(), name, ":remote/" + name, "cloud");
    const auto remote = mRepo.lookupRemote(name);
    root->tooltip = remote.isValid() ? remote.url() : name;
    remoteRoots.insert(name, root);
    return root;
  };
  for (const auto &list : mRefs) {
    Node *root = nullptr;
    if (list.type == Branches) root = append(mRoot.data(), tr("Local Branches"), ":local", "git-branch");
    else if (list.type == Tags) root = append(mRoot.data(), tr("Tags"), ":tags", "tag");
    else {
      auto remotes = mRepo.remotes();
      std::sort(remotes.begin(), remotes.end(), [](const auto &a, const auto &b) {
        return a.name().localeAwareCompare(b.name()) < 0;
      });
      for (const auto &remote : remotes) remoteRoot(remote.name());
    }
    for (const auto &ref : list.refs) {
      if (!ref.isValid()) continue;
      if (ref.isStash()) {
        if (!stashes) stashes = append(mRoot.data(), tr("Stashes"), ":stashes", "archive");
        const auto commits = mRepo.stashes();
        for (int i = 0; i < commits.size(); ++i) {
          if (mCommit.isValid() && commits[i] != mCommit) continue;
          const auto text = QString("stash@{%1}: %2").arg(i).arg(commits[i].summary());
          auto node = append(stashes, text, text, "archive-restore", ref);
          node->stash = commits[i];
          node->stashIndex = i;
          node->tooltip = text + "\n" + commits[i].id().toString();
        }
        continue;
      }
      auto parent = root;
      auto shortName = ref.name();
      if (list.type == Remotes) {
        const auto remote = git::Branch(ref).remote();
        const auto name = remote.isValid() ? remote.name() : shortName.section('/', 0, 0);
        parent = remoteRoot(name);
        shortName.remove(0, name.size() + 1);
      }
      const auto parts = shortName.split('/');
      QString path;
      for (int i = 0; i + 1 < parts.size(); ++i) {
        path += parts[i] + "/";
        Node *folder = nullptr;
        for (const auto &child : parent->children)
          if (!child->ref.isValid() && child->text == parts[i]) { folder = child.data(); break; }
        if (!folder) folder = append(parent, parts[i], parent->path + "/" + parts[i], folderIcon(path));
        parent = folder;
      }
      append(parent, parts.last(), ref.name(), ref.isTag() ? "tag" :
          ref.isDetachedHead() ? "git-commit-horizontal" : "git-branch", ref);
    }
  }
  // Keep the section order from the reference: local branches, each remote,
  // tags, then stashes. Within every section folders precede real references.
  if (stashes) {
    for (int i = 0; i < mRoot->children.size(); ++i)
      if (mRoot->children[i].data() == stashes) { mRoot->children.move(i, mRoot->children.size() - 1); break; }
  }
  std::function<int(Node *)> finish = [&finish](Node *node) {
      std::stable_sort(node->children.begin(), node->children.end(), [](const auto &a, const auto &b) {
        if (a->stashIndex >= 0 && b->stashIndex >= 0) return a->stashIndex < b->stashIndex;
        if (a->children.isEmpty() != b->children.isEmpty()) return !a->children.isEmpty();
        return a->text.localeAwareCompare(b->text) < 0;
      });
      int count = node->ref.isValid() ? 1 : 0;
      for (const auto &child : node->children) count += finish(child.data());
      return count;
  };
  for (const auto &section : mRoot->children) {
    const int count = finish(section.data());
    section->text += tr(" (%1)").arg(count);
  }
}

void ReferenceModel::update() {
  beginResetModel();
  mHierarchical = mWantHierarchy;

  mRefs.clear();

  // Add detached head.
  git::Reference detachedHead;
  if (mKinds & ReferenceView::DetachedHead) {
    git::Reference head = mRepo.head();
    if (head.isValid() && !head.isBranch()) {
      if (!mCommit.isValid() || head.annotatedCommit().commit() == mCommit) {
        detachedHead = head;
      }
    }
  }

  // Add local branches.
  if (mKinds & ReferenceView::LocalBranches) {
    QList<git::Reference> branches;
    for (const git::Branch &branch : mRepo.branches(GIT_BRANCH_LOCAL)) {
      Debug("ReferenceView: Local branches: " << branch.name());
      const bool branchOnCommit =
          !mCommit.isValid() || branch.annotatedCommit().commit() == mCommit;
      if ((!(mKinds & ReferenceView::ExcludeHead) || !branch.isHead()) &&
          branchOnCommit)
        branches.append(branch);
    }

    std::sort(branches.begin(), branches.end(), refComparator);

    // Add top references.
    if (detachedHead.isValid())
      branches.prepend(detachedHead);
    if (mKinds & ReferenceView::InvalidRef)
      branches.prepend(git::Reference());

    // Add bottom references.
    const bool stashOnCommit =
        !mCommit.isValid() || mHierarchical ||
        (mRepo.stashRef().isValid() &&
         mRepo.stashRef().annotatedCommit().commit() == mCommit);
    if ((mKinds & ReferenceView::Stash) && stashOnCommit) {
      if (git::Reference stash = mRepo.stashRef())
        branches.append(stash);
    }

    mRefs.append({tr("Branches"), branches,
                  ReferenceType::Branches}); // First element in mRefs
  }

  // Add remote branches.
  if (mKinds & ReferenceView::RemoteBranches) {
    QList<git::Reference> remotes;
    for (const git::Branch &branch : mRepo.branches(GIT_BRANCH_REMOTE)) {
      // Filter remote HEAD branches.
      Debug("ReferenceView: Remote branches: " << branch.name());
      const bool remoteOnCommit =
          !mCommit.isValid() || branch.annotatedCommit().commit() == mCommit;
      if (!branch.name().endsWith("HEAD") && remoteOnCommit)
        remotes.append(branch);
    }

    std::sort(remotes.begin(), remotes.end(), refComparator);
    if (mKinds & ReferenceView::InvalidRef)
      remotes.prepend(git::Reference());
    mRefs.append({tr("Remotes"), remotes,
                  ReferenceType::Remotes}); // Second element in mRefs
  }

  // Add tags.
  if (mKinds & ReferenceView::Tags) {
    QList<git::Reference> tags;
    for (const git::TagRef &tag : mRepo.tags()) {
      Debug("ReferenceView: Tags: " << tag.name());
      const bool tagOnCommit =
          !mCommit.isValid() || tag.annotatedCommit().commit() == mCommit;
      if (tagOnCommit)
        tags.append(tag);
    }

    std::sort(tags.begin(), tags.end(), refComparator);
    mRefs.append(
        {tr("Tags"), tags, ReferenceType::Tags}); // Third element in mRefs
  }

  if (mHierarchical) buildHierarchy();
  endResetModel();
}

QModelIndex ReferenceModel::firstRemote() {
  if (mHierarchical) return firstHierarchicalReference(Remotes);
  // Return first remote if available, otherwise an invalid modelIndex
  for (auto &ref : mRefs) {
    if (ref.type == ReferenceType::Remotes && ref.refs.count() > 0) {
      if (mKinds & ReferenceView::InvalidRef) {
        if (ref.refs.count() > 1) {
          // use the first valid ref after the invalid ref
          return createIndex(1, 0, ReferenceType::Remotes);
        }
      } else
        return createIndex(0, 0, ReferenceType::Remotes);
      break; // Remotes are already found so no need to continue searching
    }
  }
  return QModelIndex();
}

QModelIndex ReferenceModel::firstBranch() {
  if (mHierarchical) return firstHierarchicalReference(Branches);
  // Return first branch if available, otherwise an invalid modelIndex
  // Ignore stash
  for (auto &ref : mRefs) {
    if (ref.type == ReferenceType::Branches && ref.refs.count() > 0) {
      if (mKinds & ReferenceView::InvalidRef) {
        // use the first valid ref after the invalid ref but only
        // it is not the stash
        if (ref.refs.count() > 1 &&
            (!mRepo.stashRef().isValid() ||
             ref.refs.at(1).annotatedCommit().commit() !=
                 mRepo.stashRef().annotatedCommit().commit()))
          return createIndex(1, 0, ReferenceType::Branches);
      } else if (ref.refs.count() > 0)
        return createIndex(0, 0, ReferenceType::Branches);
      break; // Remotes are already found so no need to continue searching
    }
  }
  return QModelIndex();
}

QModelIndex ReferenceModel::firstTag() {
  if (mHierarchical) return firstHierarchicalReference(Tags);
  // Return first tag if available, otherwise an invalid modelIndex

  for (auto &ref : mRefs) {
    if (ref.type == ReferenceType::Tags && ref.refs.count() > 0)
      return createIndex(0, 0, ReferenceType::Tags);
  }
  return QModelIndex();
}

QModelIndex ReferenceModel::firstHierarchicalReference(ReferenceType type) const {
  if (!mRoot) return {};
  std::function<QModelIndex(Node *)> first = [this, type, &first](Node *node) -> QModelIndex {
    const auto &ref = node->ref;
    if (ref.isValid() && ((type == Branches && (ref.isLocalBranch() || ref.isDetachedHead())) ||
        (type == Remotes && ref.isRemoteBranch()) || (type == Tags && ref.isTag()))) return nodeIndex(node);
    for (const auto &child : node->children) {
      const auto result = first(child.data());
      if (result.isValid()) return result;
    }
    return {};
  };
  return first(mRoot.data());
}

QModelIndex ReferenceModel::index(int row, int column,
                                  const QModelIndex &parent) const {
  if (!hasIndex(row, column, parent))
    return QModelIndex();
  if (mHierarchical) {
    auto node = parent.isValid() ? static_cast<Node *>(parent.internalPointer()) : mRoot.data();
    return createIndex(row, column, node->children[row].data());
  }

  // headers do not have a parent
  bool header = !parent.isValid();
  return createIndex(row, column,
                     header ? 0 : indexToReferenceType(parent.row()));
}

QModelIndex ReferenceModel::parent(const QModelIndex &index) const {
  if (!index.isValid())
    return QModelIndex();
  if (mHierarchical) return nodeIndex(static_cast<Node *>(index.internalPointer())->parent);

  // The header sections (Branches, Remotes, Tags) (Elements of mRefs)
  // do not have any parents, only the refs in each mRefs element
  const quintptr id = index.internalId();
  if (id == COMBOBOX_HEADER)
    return QModelIndex();
  const auto row = referenceTypeToIndex(static_cast<ReferenceType>(id));
  return createIndex(row, 0);
}

int ReferenceModel::rowCount(const QModelIndex &parent) const {
  if (mHierarchical) {
    if (parent.column() > 0) return 0;
    auto node = parent.isValid() ? static_cast<Node *>(parent.internalPointer()) : mRoot.data();
    return node ? node->children.size() : 0;
  }
  if (!parent.isValid())
    return mRefs.size();

  if (parent.internalId() != COMBOBOX_HEADER)
    return 0; // refs it self do not have childs

  return mRefs.at(parent.row()).refs.size();
}

int ReferenceModel::columnCount(const QModelIndex &parent) const { return 1; }

QVariant ReferenceModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid()) return {};
  if (mHierarchical) {
    const auto node = static_cast<Node *>(index.internalPointer());
    switch (role) {
      case Qt::DisplayRole: return node->text;
      case Qt::EditRole: return node->path;
      case Qt::ToolTipRole: return node->tooltip.isEmpty()
          ? (node->ref.isValid() ? node->ref.name() : node->text) : node->tooltip;
      case Qt::DecorationRole: return node->icon.isEmpty() ? QVariant() : QVariant::fromValue(Icons::get(node->icon));
      case Qt::UserRole: return node->ref.isValid() ? QVariant::fromValue(node->ref) : QVariant();
      case ReferenceView::QualifiedNameRole:
        if (node->stash.isValid()) return node->stashIndex == 0 ? QString("refs/stash")
            : QString("stash@{%1}").arg(node->stashIndex);
        return node->ref.isValid() ? QVariant(node->ref.qualifiedName()) : QVariant();
      case ReferenceView::StashCommitRole:
        return node->stash.isValid() ? QVariant::fromValue(node->stash) : QVariant();
      case ReferenceView::StashIdRole:
        return node->stash.isValid() ? QVariant(node->stash.id().toString()) : QVariant();
      case Qt::FontRole: {
        QFont font;
        font.setBold(node->parent == mRoot.data() || (node->ref.isValid() && node->ref.isHead()));
        return font;
      }
      default: return {};
    }
  }
  // kinds
  int row = index.row();
  quintptr id = index.internalId();
  if (id == COMBOBOX_HEADER)
    return (role == Qt::DisplayRole) ? mRefs.at(row).name : QVariant();

  auto refType = static_cast<ReferenceType>(id);

  // refs
  git::Reference ref = mRefs.at(referenceTypeToIndex(refType)).refs.at(row);
  switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
      return ref.isValid() ? ref.name() : QString();

    case Qt::ToolTipRole: {
      if (!ref.isValid() || !ref.isTag())
        return QVariant();

      git::Tag tag = git::TagRef(ref).tag();
      if (!tag.isValid())
        return QVariant();

      QStringList lines;
      if (git::Signature signature = tag.tagger()) {
        QString name = QString("<b>%1</b>").arg(signature.name());
        QString email = QString("&lt;%1&gt;").arg(signature.email());
        lines.append(kNowrapFmt.arg(QString("%1 %2").arg(name, email)));

        QString date =
            QLocale().toString(signature.date(), QLocale::LongFormat);
        lines.append(kNowrapFmt.arg(date));
      }

      QString msg = tag.message();
      if (!msg.isEmpty())
        lines.append(QString("<p>%1</p>").arg(msg));

      return lines.join('\n');
    }

    case Qt::FontRole: {
      QFont font = static_cast<QWidget *>(QObject::parent())->font();
      font.setBold(ref.isValid() && ref.isHead());
      return font;
    }

    case Qt::UserRole:
      return QVariant::fromValue(ref);
    case ReferenceView::QualifiedNameRole:
      return ref.isValid() ? QVariant(ref.qualifiedName()) : QVariant();

    default:
      return QVariant();
  }
}

Qt::ItemFlags ReferenceModel::flags(const QModelIndex &index) const {
  if (mHierarchical && index.isValid() &&
      !static_cast<Node *>(index.internalPointer())->ref.isValid()) return Qt::ItemIsEnabled;
  return QAbstractItemModel::flags(index);
}

QVariant ReferenceModel::headerData(int section, Qt::Orientation orientation,
                                    int role) const {
  return QVariant();
}
