// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "SubtreeDiscovery.h"
#include "git2.h"
#include <QCache>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QMap>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QScopeGuard>

namespace {
using Discovery = git::SubtreeDiscovery;
using Record = git::SubtreeWorkflow::Record;
QString oid(const git_oid *id) {
  char text[GIT_OID_MAX_HEXSIZE + 1];
  return QString::fromLatin1(git_oid_tostr(text, sizeof(text), id));
}
QString nativeError() {
  const auto error = git_error_last();
  return error ? QString::fromUtf8(error->message) : QObject::tr("Could not discover subtree history.");
}
bool canceled(const std::shared_ptr<std::atomic_bool> &cancel) { return cancel && cancel->load(); }
bool validPrefix(const QString &prefix) {
  if (prefix.isEmpty() || prefix == "." || prefix == ".." || QDir::isAbsolutePath(prefix) ||
      QDir::cleanPath(prefix) != prefix || prefix.startsWith("../") || prefix.contains(QRegularExpression("[\\x00-\\x1f\\x7f]"))) return false;
  for (const auto &part : prefix.split('/')) if (part.compare(".git", Qt::CaseInsensitive) == 0) return false;
  return true;
}
bool validId(const QString &id) {
  static const QRegularExpression pattern("\\A(?:[0-9a-f]{40}|[0-9a-f]{64})\\z");
  return pattern.match(id).hasMatch();
}
bool isActualRoot(const git_commit *commit) {
  const auto header = QByteArray(git_commit_raw_header(commit));
  return !header.isEmpty() && !header.startsWith("parent ") && !header.contains("\nparent ");
}
struct Ref { QString id; bool direct = false; };
struct Context {
  git_repository *repo = nullptr;
  git_oid head{};
  bool hasHead = false;
  QString root;
  QString headName;
  QByteArray fingerprint;
  QMap<QString, QString> config;
  QMap<QString, Ref> refs;
  ~Context() { git_repository_free(repo); }
};
QString open(const QString &root, Context &ctx) {
  ctx.root = QFileInfo(root).canonicalFilePath();
  if (ctx.root.isEmpty() || git_repository_open_ext(&ctx.repo, ctx.root.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr)) return nativeError();
  git_reference *head = nullptr;
  const int headCode = git_repository_head(&head, ctx.repo);
  const auto freeHead = qScopeGuard([&] { git_reference_free(head); });
  if (headCode && headCode != GIT_EUNBORNBRANCH && headCode != GIT_ENOTFOUND) return nativeError();
  QByteArray key;
  if (head && git_reference_target(head)) { ctx.head = *git_reference_target(head); ctx.hasHead = true; key += oid(&ctx.head).toUtf8(); ctx.headName = QString::fromUtf8(git_reference_name(head)); }
  QFile shallow(QDir(QString::fromUtf8(git_repository_commondir(ctx.repo))).filePath("shallow"));
  if (shallow.exists()) {
    if (!shallow.open(QIODevice::ReadOnly)) return shallow.errorString();
    key += QByteArray("\0shallow\0", 9) + shallow.readAll();
    if (shallow.error() != QFileDevice::NoError) return shallow.errorString();
  }
  git_config *config = nullptr;
  if (git_repository_config_snapshot(&config, ctx.repo)) return nativeError();
  const auto freeConfig = qScopeGuard([&] { git_config_free(config); });
  if (git_config_foreach(config, [](const git_config_entry *entry, void *payload) {
    const auto name = QString::fromUtf8(entry->name);
    if (name.startsWith("gitmanager.subtree-") || name.startsWith("remote.")) {
      auto values = static_cast<QMap<QString, QString> *>(payload);
      values->insert(name, values->value(name) + QString::fromUtf8(entry->value ? entry->value : "") + QChar::Null);
    }
    return 0;
  }, &ctx.config)) return nativeError();
  git_reference_iterator *iterator = nullptr;
  if (git_reference_iterator_new(&iterator, ctx.repo)) return nativeError();
  const auto freeIterator = qScopeGuard([&] { git_reference_iterator_free(iterator); });
  git_reference *ref = nullptr;
  int code = 0;
  while (!(code = git_reference_next(&ref, iterator))) {
    const auto freeRef = qScopeGuard([&] { git_reference_free(ref); ref = nullptr; });
    const auto name = QString::fromUtf8(git_reference_name(ref));
    if (!name.startsWith("refs/heads/") && !name.startsWith("refs/remotes/")) continue;
    const bool direct = git_reference_type(ref) == GIT_REFERENCE_DIRECT;
    if (direct && git_reference_target(ref)) ctx.refs.insert(name, {oid(git_reference_target(ref)), true});
    else ctx.refs.insert(name, {QString::fromUtf8(git_reference_symbolic_target(ref)), false});
  }
  if (code != GIT_ITEROVER) return nativeError();
  for (auto i = ctx.config.cbegin(); i != ctx.config.cend(); ++i) key += i.key().toUtf8() + '\0' + i.value().toUtf8() + '\0';
  for (auto i = ctx.refs.cbegin(); i != ctx.refs.cend(); ++i) key += i.key().toUtf8() + '\0' + i->id.toUtf8() + char(i->direct) + '\0';
  ctx.fingerprint = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
  return {};
}
struct Cached { QByteArray fingerprint; Discovery::Result result; };
QMutex cacheMutex;
QCache<QString, Cached> cache(16);
Discovery::Result cachedContext(const Context &ctx) {
  QMutexLocker lock(&cacheMutex);
  if (const auto stored = cache.object(ctx.root); stored && stored->fingerprint == ctx.fingerprint) {
    auto result = stored->result; result.cacheHit = true; return result;
  }
  return {};
}
QString field(const Context &ctx, const QString &key) {
  const auto values = ctx.config.value(key).split(QChar::Null, Qt::SkipEmptyParts);
  return values.isEmpty() ? QString() : values.last();
}
QStringList remoteTargets(Context &ctx, const QString &remoteName, const QString &branch) {
  QStringList result;
  git_remote *remote = nullptr;
  if (git_remote_lookup(&remote, ctx.repo, remoteName.toUtf8())) return result;
  const auto freeRemote = qScopeGuard([&] { git_remote_free(remote); });
  const auto source = ("refs/heads/" + branch).toUtf8();
  for (size_t i = 0; i < git_remote_refspec_count(remote); ++i) {
    const auto spec = git_remote_get_refspec(remote, i);
    if (git_refspec_direction(spec) != GIT_DIRECTION_FETCH || !git_refspec_src_matches(spec, source)) continue;
    git_buf target = GIT_BUF_INIT;
    if (!git_refspec_transform(&target, spec, source)) {
      const auto name = QString::fromUtf8(target.ptr, target.size);
      if (name.startsWith("refs/remotes/") && ctx.refs.value(name).direct) result << name;
    }
    git_buf_dispose(&target);
  }
  result.removeDuplicates(); return result;
}
bool hasAncestor(Context &ctx, const QString &tip, const QSet<QString> &known) {
  git_oid tipId{};
  if (git_oid_fromstr(&tipId, tip.toLatin1())) return false;
  for (const auto &id : known) {
    if (id == tip) return true;
    git_oid ancestor{};
    if (!git_oid_fromstr(&ancestor, id.toLatin1()) && git_graph_descendant_of(ctx.repo, &tipId, &ancestor) == 1) return true;
  }
  return false;
}
Discovery::Result discover(Context &ctx, const std::shared_ptr<std::atomic_bool> &cancel) {
  Discovery::Result result;
  QMap<QString, Record> records;
  QSet<QString> configured;
  QHash<QString, QSet<QString>> splits;
  for (auto i = ctx.config.cbegin(); i != ctx.config.cend(); ++i) {
    if (!i.key().startsWith("gitmanager.subtree-") || !i.key().endsWith(".path")) continue;
    const auto prefix = field(ctx, i.key()); if (!validPrefix(prefix)) continue;
    const auto key = i.key().left(i.key().size() - 5);
    Record record; record.prefix = prefix; record.remote = field(ctx, key + ".remote"); record.branch = field(ctx, key + ".branch");
    record.localBranch = field(ctx, key + ".localbranch"); record.annotate = field(ctx, key + ".annotate");
    record.squash = field(ctx, key + ".squash") == "true"; record.splitId = field(ctx, key + ".split").toLatin1();
    records.insert(prefix, record); configured.insert(prefix);
    if (validId(QString::fromLatin1(record.splitId))) splits[prefix].insert(QString::fromLatin1(record.splitId));
  }
  git_revwalk *walk = nullptr;
  if (git_revwalk_new(&walk, ctx.repo)) { result.error = nativeError(); return result; }
  const auto freeWalk = qScopeGuard([&] { git_revwalk_free(walk); });
  git_revwalk_sorting(walk, GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME);
  if (ctx.hasHead && git_revwalk_push(walk, &ctx.head)) { result.error = nativeError(); return result; }
  git_oid next{}; int code = 0;
  while (!(code = git_revwalk_next(&next, walk))) {
    if (canceled(cancel)) { result.canceled = true; return result; }
    git_commit *commit = nullptr;
    if (git_commit_lookup(&commit, ctx.repo, &next)) { result.error = nativeError(); break; }
    const auto freeCommit = qScopeGuard([&] { git_commit_free(commit); });
    const auto message = QByteArray(git_commit_message_raw(commit));
    QString prefix, split; bool mainline = false;
    for (const auto &line : message.split('\n')) {
      if (line.startsWith("git-subtree-dir: ")) prefix = QString::fromUtf8(line.mid(17));
      if (line.startsWith("git-subtree-split: ")) split = QString::fromLatin1(line.mid(19)).trimmed();
      if (line.startsWith("git-subtree-mainline: ")) mainline = true;
    }
    while (prefix.endsWith('/')) prefix.chop(1);
    if (!validPrefix(prefix) || !validId(split)) continue;
    if (isActualRoot(commit)) result.rootCommits.insert(oid(&next));
    splits[prefix].insert(split);
    if (!records.contains(prefix)) { Record record; record.prefix = prefix; record.splitId = split.toLatin1(); record.squash = !mainline; records.insert(prefix, record); }
    else if (!configured.contains(prefix) && !mainline) records[prefix].squash = true;
  }
  if (code != GIT_ITEROVER && result.error.isEmpty()) result.error = nativeError();
  if (canceled(cancel)) { result.canceled = true; return result; }
  git_strarray remotes{};
  if (git_remote_list(&remotes, ctx.repo)) { result.error = nativeError(); return result; }
  const auto freeRemotes = qScopeGuard([&] { git_strarray_dispose(&remotes); });
  for (auto i = records.begin(); i != records.end(); ++i) {
    auto &record = i.value(); const auto known = splits.value(record.prefix);
    if (canceled(cancel)) { result.canceled = true; return result; }
    if (record.localBranch.isEmpty()) {
      QStringList candidates;
      for (auto ref = ctx.refs.cbegin(); ref != ctx.refs.cend(); ++ref)
        if (ref.key().startsWith("refs/heads/") && ref->direct && known.contains(ref->id)) candidates << ref.key().mid(11);
      if (candidates.size() == 1) record.localBranch = candidates.first();
    }
    if (record.remote.isEmpty() && record.branch.isEmpty()) {
      QSet<QString> candidates;
      for (size_t remoteIndex = 0; remoteIndex < remotes.count; ++remoteIndex) {
        const auto remoteName = QString::fromUtf8(remotes.strings[remoteIndex]);
        git_remote *remote = nullptr; if (git_remote_lookup(&remote, ctx.repo, remotes.strings[remoteIndex])) continue;
        const auto freeRemote = qScopeGuard([&] { git_remote_free(remote); });
        for (auto ref = ctx.refs.cbegin(); ref != ctx.refs.cend(); ++ref) {
          if (!ref.key().startsWith("refs/remotes/") || !ref->direct || !known.contains(ref->id)) continue;
          for (size_t specIndex = 0; specIndex < git_remote_refspec_count(remote); ++specIndex) {
            const auto spec = git_remote_get_refspec(remote, specIndex);
            if (git_refspec_direction(spec) != GIT_DIRECTION_FETCH || !git_refspec_dst_matches(spec, ref.key().toUtf8())) continue;
            git_buf source = GIT_BUF_INIT;
            if (!git_refspec_rtransform(&source, spec, ref.key().toUtf8())) {
              const auto name = QString::fromUtf8(source.ptr, source.size);
              if (name.startsWith("refs/heads/")) candidates.insert(remoteName + QChar::Null + name.mid(11));
            }
            git_buf_dispose(&source);
          }
        }
      }
      if (candidates.size() == 1) { const auto pair = candidates.values().first().split(QChar::Null); record.remote = pair[0]; record.branch = pair[1]; }
    }
    const auto localName = "refs/heads/" + record.localBranch;
    if (!record.localBranch.isEmpty() && ctx.refs.value(localName).direct && hasAncestor(ctx, ctx.refs.value(localName).id, known)) {
      result.refs[localName] << record; result.refObjectIds[localName] = ctx.refs.value(localName).id;
    }
    if (!record.remote.isEmpty() && !record.branch.isEmpty())
      for (const auto &target : remoteTargets(ctx, record.remote, record.branch)) {
        if (!hasAncestor(ctx, ctx.refs.value(target).id, known)) continue;
        result.refs[target] << record; result.refObjectIds[target] = ctx.refs.value(target).id;
      }
    result.records << record;
  }
  git_revwalk_reset(walk); QSet<QString> pushed;
  for (auto i = splits.cbegin(); i != splits.cend(); ++i)
    for (const auto &split : i.value()) {
      if (pushed.contains(split)) continue;
      git_oid id{};
      if (!git_oid_fromstr(&id, split.toLatin1()) && !git_revwalk_push(walk, &id)) pushed.insert(split);
      else if (result.error.isEmpty()) result.error = QObject::tr("A subtree split commit is unavailable locally; its roots could not be read.");
    }
  while (!(code = git_revwalk_next(&next, walk))) {
    if (canceled(cancel)) { result.canceled = true; return result; }
    git_commit *commit = nullptr;
    if (git_commit_lookup(&commit, ctx.repo, &next)) { result.error = nativeError(); break; }
    if (isActualRoot(commit)) result.rootCommits.insert(oid(&next));
    git_commit_free(commit);
  }
  if (code != GIT_ITEROVER && result.error.isEmpty()) result.error = nativeError();
  return result;
}
}

git::SubtreeDiscovery::Result git::SubtreeDiscovery::cached(const QString &root) {
  Context ctx; Result result; result.error = open(root, ctx);
  return result.error.isEmpty() ? cachedContext(ctx) : result;
}
git::SubtreeDiscovery::Result git::SubtreeDiscovery::read(const QString &root,
    const std::shared_ptr<std::atomic_bool> &cancel) {
  if (canceled(cancel)) { Result result; result.canceled = true; return result; }
  Context ctx; Result result; result.error = open(root, ctx); if (!result.error.isEmpty()) return result;
  if (canceled(cancel)) { result.canceled = true; return result; }
  result = cachedContext(ctx); if (result.cacheHit) return result;
  result = discover(ctx, cancel); if (result.canceled || canceled(cancel)) { result.canceled = true; return result; }
  Context fresh; const auto error = open(root, fresh);
  if (!error.isEmpty() || fresh.fingerprint != ctx.fingerprint) {
    result = {}; result.error = QObject::tr("Repository refs or subtree configuration changed during discovery. Refresh to read the new state."); return result;
  }
  {
    QMutexLocker lock(&cacheMutex);
    if (result.error.isEmpty()) cache.insert(ctx.root, new Cached{ctx.fingerprint, result});
  }
  return result;
}

git::SubtreeDiscovery::SourceResult git::SubtreeDiscovery::source(const QString &root,
    const QString &commit, const std::shared_ptr<std::atomic_bool> &cancel) {
  SourceResult result;
  const auto discovery = read(root, cancel);
  if (discovery.canceled || canceled(cancel)) { result.error = QObject::tr("Subtree source recognition was canceled."); return result; }
  if (!discovery.error.isEmpty()) { result.error = discovery.error; return result; }
  if (discovery.records.isEmpty()) return result;
  Context ctx; result.error = open(root, ctx); if (!result.error.isEmpty()) return result;
  git_oid sourceId{};
  if (!validId(commit) || git_oid_fromstr(&sourceId, commit.toLatin1())) { result.error = QObject::tr("Choose a full source commit ID."); return result; }
  git_commit *source = nullptr, *head = nullptr; git_tree *sourceTree = nullptr, *headTree = nullptr;
  const auto release = qScopeGuard([&] { git_tree_free(sourceTree); git_tree_free(headTree); git_commit_free(source); git_commit_free(head); });
  if (git_commit_lookup(&source, ctx.repo, &sourceId) || git_commit_tree(&sourceTree, source) ||
      !ctx.hasHead || git_commit_lookup(&head, ctx.repo, &ctx.head) || git_commit_tree(&headTree, head)) { result.error = nativeError(); return result; }
  QMap<QString, Record> matches;
  auto ancestor = [&](const QString &tip, const QString &candidate) {
    if (tip == candidate) return true;
    git_oid tipId{}, ancestorId{};
    return !git_oid_fromstr(&tipId, tip.toLatin1()) && !git_oid_fromstr(&ancestorId, candidate.toLatin1()) &&
        git_graph_descendant_of(ctx.repo, &tipId, &ancestorId) == 1;
  };
  for (auto ref = discovery.refs.cbegin(); ref != discovery.refs.cend(); ++ref) {
    if (canceled(cancel)) { result.error = QObject::tr("Subtree source recognition was canceled."); return result; }
    if (ctx.refs.value(ref.key()).id != discovery.refObjectIds.value(ref.key()) || !ancestor(ctx.refs.value(ref.key()).id, commit)) continue;
    for (const auto &record : ref.value()) matches.insert(record.prefix, record);
  }
  for (const auto &record : discovery.records) {
    if (canceled(cancel)) { result.error = QObject::tr("Subtree source recognition was canceled."); return result; }
    const auto split = QString::fromLatin1(record.splitId);
    if (validId(split) && ancestor(split, commit)) matches.insert(record.prefix, record);
    if (!matches.contains(record.prefix) && validId(split) && ancestor(commit, split)) {
      git_tree_entry *entry = nullptr;
      const bool mainTree = !git_tree_entry_bypath(&entry, sourceTree, record.prefix.toUtf8()) && git_tree_entry_type(entry) == GIT_OBJECT_TREE;
      git_tree_entry_free(entry);
      if (!mainTree) { result.error = QObject::tr("This source is related to a subtree, but its identity is not proven by an imported split or subtree branch. Fetch/select its actual subtree branch before merging; no root-level merge was attempted."); return result; }
    }
  }
  for (const auto &record : matches) {
    git_tree_entry *entry = nullptr;
    const bool embedded = !git_tree_entry_bypath(&entry, headTree, record.prefix.toUtf8()) && git_tree_entry_type(entry) == GIT_OBJECT_TREE;
    git_tree_entry_free(entry);
    if (!embedded) {
      bool rootBranch = false;
      if (ctx.refs.value(ctx.headName).id == oid(&ctx.head))
        for (const auto &current : discovery.refs.value(ctx.headName)) rootBranch |= current.prefix == record.prefix;
      if (rootBranch) continue; // A checked-out split branch uses ordinary root-level Git operations.
      result.error = QObject::tr("The selected subtree folder '%1' is absent from the current branch. No root-level merge was attempted.").arg(record.prefix); return result;
    }
    result.records << record;
  }
  return result;
}
