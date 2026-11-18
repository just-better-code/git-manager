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
#include <QElapsedTimer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QtConcurrent>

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
  connect(&mTrackingWatcher, &QFutureWatcher<TrackingResult>::finished, this,
          &ReferenceModel::trackingFinished);
  connect(&mSubtreeWatcher, &QFutureWatcher<git::SubtreeDiscovery::Result>::finished,
          this, &ReferenceModel::subtreesFinished);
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

ReferenceModel::~ReferenceModel() {
  disconnect(&mSubtreeWatcher, nullptr, this, nullptr);
  if (mSubtreeCancel) mSubtreeCancel->store(true);
  disconnect(&mTrackingWatcher, nullptr, this, nullptr);
  if (mTrackingCancel) mTrackingCancel->store(true);
  mTrackingWatcher.waitForFinished();
}

void ReferenceModel::requestSubtrees() {
  if (!mHierarchical || !(mKinds & ReferenceView::LocalBranches) || !mRepo.isValid() || mSubtreeTaskActive) return;
  mSubtreeTaskActive = true;
  mRunningSubtreeGeneration = mSubtreeGeneration;
  mSubtreeCancel = std::make_shared<std::atomic_bool>(false);
  const auto root = mRepo.isBare() ? mRepo.dir().path() : mRepo.workdir().path();
  const auto cancel = mSubtreeCancel;
  mSubtreeWatcher.setFuture(QtConcurrent::run([root, cancel] { return git::SubtreeDiscovery::read(root, cancel); }));
}

void ReferenceModel::subtreesFinished() {
  mSubtreeTaskActive = false;
  if (mRunningSubtreeGeneration != mSubtreeGeneration) { requestSubtrees(); return; }
  const auto result = mSubtreeWatcher.result();
  if (result.canceled || !mHierarchical) return;
  const bool emptyPresentation = mSubtrees.records.isEmpty() && result.records.isEmpty() &&
      mSubtrees.error.isEmpty() && result.error.isEmpty();
  mSubtrees = result; mSubtreeLoading = false;
  if (!emptyPresentation) { beginResetModel(); buildHierarchy(); endResetModel(); }
  emit subtreeRootsChanged(mSubtrees.rootCommits);
}

git::SubtreeWorkflow::Record ReferenceModel::subtreeForRef(const git::Reference &ref) const {
  if (!ref.isValid()) return {};
  const auto key = ref.qualifiedName();
  const auto records = mSubtrees.refs.value(key);
  if (records.size() != 1 || mSubtrees.refObjectIds.value(key) != ref.target().id().toString()) return {};
  return records.first();
}

ReferenceModel::TrackingResult ReferenceModel::readTracking(
    const QString &root, const std::shared_ptr<std::atomic_bool> &cancel,
    const QList<git::MissingUpstreamBranch> &confirmedMissing) {
  TrackingResult result;
  if (cancel->load()) return result;
  QProcess process;
  auto environment = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"})
    environment.remove(key);
  environment.insert("GIT_OPTIONAL_LOCKS", "0");
  environment.insert("GIT_TERMINAL_PROMPT", "0");
  environment.insert("GIT_NO_LAZY_FETCH", "1");
  environment.insert("LC_ALL", "C");
  process.setProcessEnvironment(environment);
  process.setWorkingDirectory(root);
  process.start("git", {"for-each-ref", "--format=%(refname)%00%(objectname)%00%(upstream)%00%(upstream:short)%00%(upstream:remotename)%00%(upstream:remoteref)%00%(upstream:track)%00%(upstream:trackshort)", "refs/heads/"});
  process.closeWriteChannel();
  if (!process.waitForStarted(1000)) { result.error = process.errorString(); return result; }
  QElapsedTimer elapsed;
  elapsed.start();
  while (process.state() != QProcess::NotRunning && !process.waitForFinished(50)) {
    if (cancel->load() || elapsed.elapsed() > 30000) {
      process.kill();
      process.waitForFinished(1000);
      if (!cancel->load()) result.error = tr("Reading branch tracking information timed out.");
      return result;
    }
  }
  if (cancel->load()) return result;
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
    result.error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    if (result.error.isEmpty()) result.error = tr("Could not read branch tracking information.");
    return result;
  }
  const QRegularExpression ahead("ahead ([0-9]+)"), behind("behind ([0-9]+)");
  for (const auto &line : process.readAllStandardOutput().split('\n')) {
    if (line.isEmpty()) continue;
    const auto fields = line.split('\0');
    if (fields.size() != 8) {
      result.branches.clear();
      result.error = tr("Unexpected branch tracking information from Git.");
      return result;
    }
    Tracking value;
    value.objectId = QString::fromLatin1(fields[1]);
    value.upstream = QString::fromUtf8(fields[2]);
    value.label = QString::fromUtf8(fields[3]);
    const auto name = QString::fromUtf8(fields[0]).mid(11);
    const auto remote = QString::fromUtf8(fields[4]);
    if (remote == ".") value.label = "local/" + value.upstream.mid(11);
    else if (!remote.isEmpty() && QString::fromUtf8(fields[5]) == "refs/heads/" + name) value.label = remote;
    if (value.label.isEmpty()) value.label = value.upstream;
    const auto track = QString::fromLatin1(fields[6]);
    value.ahead = ahead.match(track).captured(1).toULongLong();
    value.behind = behind.match(track).captured(1).toULongLong();
    value.state = value.upstream.isEmpty() ? QString() : track == "[gone]" ? "missing"
        : fields[7] == "=" ? "equal" : fields[7] == ">" ? "ahead"
        : fields[7] == "<" ? "behind" : fields[7] == "<>" ? "diverged" : "unknown";
    result.branches.insert(QString::fromUtf8(fields[0]), value);
  }
  if (!confirmedMissing.isEmpty() && !cancel->load()) {
    auto read = [&](const QStringList &args, QByteArray &out) {
      QProcess reader; reader.setProcessEnvironment(environment); reader.setWorkingDirectory(root);
      reader.start("git", args); reader.closeWriteChannel();
      if (!reader.waitForStarted(1000)) return false;
      while (reader.state() != QProcess::NotRunning && !reader.waitForFinished(50)) {
        if (cancel->load() || elapsed.elapsed() > 30000) { reader.kill(); reader.waitForFinished(); return false; }
      }
      out = reader.readAllStandardOutput();
      return reader.exitStatus() == QProcess::NormalExit && reader.exitCode() == 0;
    };
    QByteArray urls, mappings, resolved, refs;
    const bool valid = read({"config", "--null", "--get-all", "remote.origin.url"}, urls) &&
        read({"config", "--null", "--get-all", "remote.origin.fetch"}, mappings) &&
        read({"remote", "get-url", "origin"}, resolved) &&
        read({"for-each-ref", "--format=%(refname)%00%(objectname)%00%(symref)", "refs/remotes/origin/"}, refs);
    QHash<QString, QString> cachedRefs;
    for (const auto &line : refs.split('\n')) {
      const auto fields = line.split('\0');
      if (fields.size() == 3 && fields[2].isEmpty()) cachedRefs.insert(QString::fromUtf8(fields[0]), QString::fromLatin1(fields[1]));
    }
    if (valid) for (const auto &branch : confirmedMissing) {
      auto value = result.branches.find(branch.name);
      if (!branch.advertisedMissing || value == result.branches.end() ||
          value->objectId != branch.oid || value->upstream != branch.upstream ||
          urls != branch.rawUrls || mappings != branch.fetchMappings ||
          resolved.trimmed() != branch.resolvedFetchUrl.trimmed() ||
          cachedRefs.value(branch.upstream) != branch.upstreamOid) continue;
      value->state = "removed";
    }
  }
  return result;
}

void ReferenceModel::setConfirmedMissingUpstreams(const QList<git::MissingUpstreamBranch> &branches) {
  mConfirmedMissing = branches;
  ++mTrackingGeneration;
  if (mTrackingCancel) mTrackingCancel->store(true);
  mTrackingLoading = true;
  requestTracking();
}

void ReferenceModel::requestTracking() {
  if (!mHierarchical || !(mKinds & ReferenceView::LocalBranches) || !mRepo.isValid()) return;
  if (mTrackingTaskActive) return;
  mTrackingTaskActive = true;
  mRunningTrackingGeneration = mTrackingGeneration;
  mTrackingCancel = std::make_shared<std::atomic_bool>(false);
  const auto root = mRepo.isBare() ? mRepo.dir().path() : mRepo.workdir().path();
  const auto cancel = mTrackingCancel;
  const auto confirmed = mConfirmedMissing;
  mTrackingWatcher.setFuture(QtConcurrent::run([root, cancel, confirmed] { return readTracking(root, cancel, confirmed); }));
}

void ReferenceModel::trackingFinished() {
  mTrackingTaskActive = false;
  if (mRunningTrackingGeneration != mTrackingGeneration) { requestTracking(); return; }
  const auto result = mTrackingWatcher.result();
  mTracking = result.branches;
  mTrackingError = result.error;
  mTrackingLoading = false;
  std::function<void(Node *)> changed = [&](Node *parent) {
    for (const auto &node : parent->children) {
      if (!node->trackingKey.isEmpty()) {
        const auto index = nodeIndex(node.data());
        emit dataChanged(index, index, {Qt::DisplayRole, Qt::ToolTipRole, ReferenceView::AlertTrackingRole});
      }
      changed(node.data());
    }
  };
  if (mHierarchical && mRoot) changed(mRoot.data());
}

QString ReferenceModel::trackingText(const Node *node, bool tooltip) const {
  if (node->trackingKey.isEmpty()) return {};
  const auto cached = mTracking.constFind(node->trackingKey);
  if (mTrackingLoading) return tooltip ? tr("\nReading locally cached upstream information…") : QString();
  if (!mTrackingError.isEmpty()) return tooltip ? tr("\nTracking unavailable: %1").arg(mTrackingError) : " ?";
  if (cached == mTracking.cend() || cached->objectId != node->objectId) return {};
  const auto &value = cached.value();
  if (value.upstream.isEmpty()) return {};
  QString symbol, description;
  if (value.state == "removed")
    return tooltip ? tr("\nUpstream: %1\nThe last Fetch confirmed this branch was deleted from origin. Your local branch is kept.").arg(value.upstream)
        : " ? " + value.label + tr(" (deleted on remote)");
  if (value.state == "equal") { symbol = "="; description = tr("Up to date with the cached upstream."); }
  else if (value.state == "ahead") { symbol = QString(">%1").arg(value.ahead); description = tr("Ahead by %1 commit(s).").arg(value.ahead); }
  else if (value.state == "behind") { symbol = QString("<%1").arg(value.behind); description = tr("Behind by %1 commit(s).").arg(value.behind); }
  else if (value.state == "diverged") { symbol = QString(">%1 <%2").arg(value.ahead).arg(value.behind); description = tr("Diverged: %1 ahead, %2 behind.").arg(value.ahead).arg(value.behind); }
  else if (value.state == "missing") { symbol = "?"; description = tr("The configured upstream is missing from locally cached refs."); }
  else { symbol = "?"; description = tr("The tracking state could not be determined."); }
  return tooltip ? tr("\nUpstream: %1\n%2\nBased on local refs; Fetch updates remote-tracking refs.").arg(value.upstream, description)
      : " " + symbol + " " + value.label + (value.state == "missing" ? tr(" (missing)") : QString());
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
    if (ref.isValid() && ref.isLocalBranch()) {
      node->trackingKey = ref.qualifiedName();
      node->objectId = ref.target().id().toString();
    }
    parent->children << node;
    return node.data();
  };
  Node *stashes = nullptr;
  Node *locals = nullptr;
  QHash<QString, git::Reference> subtreeBranches;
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
    if (list.type == Branches) locals = root = append(mRoot.data(), tr("Local Branches"), ":local", "git-branch");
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
      const auto subtree = subtreeForRef(ref);
      if (ref.isLocalBranch() && !subtree.prefix.isEmpty()) {
        subtreeBranches.insert(ref.qualifiedName(), ref);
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
      auto node = append(parent, parts.last(), ref.name(), !subtree.prefix.isEmpty() ? "folder-open" : ref.isTag() ? "tag" :
          ref.isDetachedHead() ? "git-commit-horizontal" : "git-branch", ref);
      node->subtree = subtree;
    }
  }
  if (!mSubtrees.records.isEmpty() || !mSubtrees.error.isEmpty()) {
    auto section = append(mRoot.data(), tr("Subtrees"), ":subtrees", "folder-open");
    section->tooltip = mSubtreeLoading ? tr("Reading native subtree history…") : mSubtrees.error;
    for (const auto &record : mSubtrees.records) {
      const auto local = subtreeBranches.value("refs/heads/" + record.localBranch);
      const auto verified = subtreeForRef(local);
      const auto ref = verified.prefix == record.prefix ? local : git::Reference();
      auto node = append(section, record.prefix + (ref.isValid() ? " — " + record.localBranch : QString()),
          ":subtree/" + record.prefix, "folder-open", ref);
      node->subtree = record; node->subtreeNode = true;
      node->tooltip = tr("Subtree folder: %1\nLocal branch: %2\nRemote: %3\nRemote branch: %4")
          .arg(record.prefix, record.localBranch, record.remote, record.branch);
    }
    const int position = locals ? 1 : 0;
    mRoot->children.move(mRoot->children.size() - 1, position);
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
      int count = node->ref.isValid() || !node->subtree.prefix.isEmpty() ? 1 : 0;
      for (const auto &child : node->children) count += finish(child.data());
      return count;
  };
  for (const auto &section : mRoot->children) {
    const int count = finish(section.data());
    section->text += tr(" (%1)").arg(count);
  }
}

void ReferenceModel::update() {
  ++mSubtreeGeneration;
  if (mSubtreeCancel) mSubtreeCancel->store(true);
  mSubtreeLoading = mWantHierarchy && (mKinds & ReferenceView::LocalBranches) && mRepo.isValid();
  ++mTrackingGeneration;
  if (mTrackingCancel) mTrackingCancel->store(true);
  mTracking.clear();
  mTrackingError.clear();
  mTrackingLoading = mWantHierarchy && (mKinds & ReferenceView::LocalBranches) && mRepo.isValid();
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
  requestTracking();
  requestSubtrees();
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
      case Qt::DisplayRole: return node->text + trackingText(node, false);
      case ReferenceView::AlertTrackingRole: {
        const auto tracking = mTracking.constFind(node->trackingKey);
        if (!node->trackingKey.isEmpty() && !mTrackingLoading && mTrackingError.isEmpty() &&
            tracking != mTracking.cend() && tracking->objectId == node->objectId &&
            (tracking->state == "removed" || tracking->state == "missing"))
          return QStringList{node->text, " ? " + tracking->label};
        return {};
      }
      case Qt::EditRole: return node->path;
      case ReferenceView::FilterTextRole:
        return node->path + ' ' + node->subtree.prefix + ' ' + node->subtree.localBranch + ' ' + node->subtree.remote + '/' + node->subtree.branch;
      case Qt::ToolTipRole: return (node->tooltip.isEmpty()
          ? (node->ref.isValid() ? node->ref.name() : node->text) : node->tooltip) + trackingText(node, true);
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
      case ReferenceView::SubtreeRecordRole:
        return node->subtree.prefix.isEmpty() ? QVariant() : QVariant::fromValue(node->subtree);
      case ReferenceView::SubtreePrefixRole:
        return node->subtreeNode ? QVariant(node->subtree.prefix) : QVariant();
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
      !static_cast<Node *>(index.internalPointer())->ref.isValid() &&
      static_cast<Node *>(index.internalPointer())->subtree.prefix.isEmpty()) return Qt::ItemIsEnabled;
  return QAbstractItemModel::flags(index);
}

QVariant ReferenceModel::headerData(int section, Qt::Orientation orientation,
                                    int role) const {
  return QVariant();
}
