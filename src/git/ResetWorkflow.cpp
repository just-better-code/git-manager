// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ResetWorkflow.h"
#include "ApplicationOperation.h"
#include "git2.h"
#include "git2/sys/errors.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>

namespace {
QString nativeError() {
  const auto error = git_error_last();
  return error && error->message ? QString::fromUtf8(error->message)
                                 : QObject::tr("Git could not reset the repository.");
}
QString oid(const git_oid *id) {
  if (!id) return {};
  char text[GIT_OID_MAX_HEXSIZE + 1];
  return QString::fromLatin1(git_oid_tostr(text, sizeof(text), id));
}
bool read(const QString &path, QByteArray &bytes, QString &error) {
  QFile file(path);
  if (!QFileInfo::exists(path)) { bytes.clear(); return true; }
  if (!file.open(QIODevice::ReadOnly)) { error = file.errorString(); return false; }
  bytes = file.readAll();
  if (file.error() == QFileDevice::NoError) return true;
  error = file.errorString();
  return false;
}
bool overlaps(const QString &a, const QString &b) {
  return a == b || a.startsWith(b + '/') || b.startsWith(a + '/');
}
int treeEntry(const char *root, const git_tree_entry *entry, void *payload) {
  if (git_tree_entry_type(entry) != GIT_OBJECT_TREE)
    static_cast<QSet<QString> *>(payload)->insert(
        QString::fromUtf8(root) + QString::fromUtf8(git_tree_entry_name(entry)));
  return 0;
}
struct CheckoutGuard { QSet<QString> targetPaths; };
int notify(git_checkout_notify_t why, const char *path, const git_diff_file *,
           const git_diff_file *, const git_diff_file *, void *payload) {
  if (!(why & (GIT_CHECKOUT_NOTIFY_UNTRACKED | GIT_CHECKOUT_NOTIFY_IGNORED)))
    return 0;
  const auto relative = QString::fromUtf8(path);
  for (const auto &target : static_cast<CheckoutGuard *>(payload)->targetPaths) {
    if (overlaps(relative, target)) {
      git_error_set_str(GIT_ERROR_CHECKOUT,
                       "Reset would overwrite an untracked or ignored path; move it first.");
      return GIT_EUSER;
    }
  }
  return 0;
}
QString pending(const QString &gitdir, const QString &common) {
  if (git::hasPendingApplicationOperation(gitdir))
    return QObject::tr("Finish or abort the pending history operation before resetting.");
  for (const auto &dir : {gitdir, common}) {
    for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD",
                             "rebase-merge", "rebase-apply", "sequencer", "BISECT_LOG",
                             "gitflow/state/merge.json"}) {
      if (QFileInfo::exists(QDir(dir).filePath(marker)))
        return QObject::tr("Finish or abort the pending Git operation before resetting.");
    }
  }
  return {};
}
QString branchElsewhere(const QString &gitdir, const QString &common,
                        const QString &branch) {
  if (branch == "HEAD") return {};
  QStringList dirs{common};
  const QDir worktrees(QDir(common).filePath("worktrees"));
  for (const auto &name : worktrees.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    dirs << worktrees.filePath(name);
  for (const auto &dir : dirs) {
    if (QFileInfo(dir).canonicalFilePath() == QFileInfo(gitdir).canonicalFilePath())
      continue;
    QByteArray bytes;
    QString error;
    if (!read(QDir(dir).filePath("HEAD"), bytes, error)) return error;
    if (bytes.trimmed() == "ref: " + branch.toUtf8())
      return QObject::tr("This branch is also checked out in another worktree. "
                         "Check out a different branch there before resetting.");
  }
  return {};
}
QString fingerprint(const QString &workdir, const QSet<QString> &paths,
                    QByteArray &digest) {
  auto sorted = paths.values();
  std::sort(sorted.begin(), sorted.end());
  QCryptographicHash hash(QCryptographicHash::Sha256);
  for (const auto &relative : sorted) {
    const auto path = QDir(workdir).filePath(relative);
    const QFileInfo info(path);
    hash.addData(relative.toUtf8());
    hash.addData(QByteArray(1, '\0'));
    hash.addData(QByteArray::number(int(info.permissions())));
    if (info.isSymLink()) {
      hash.addData("link");
      hash.addData(info.symLinkTarget().toUtf8());
    } else if (info.isFile()) {
      hash.addData("file");
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return file.errorString();
    } else {
      hash.addData(info.isDir() ? "directory" : "absent");
    }
    hash.addData(QByteArray(1, '\0'));
  }
  digest = hash.result();
  return {};
}
}

git::ResetResult git::ResetWorkflow::inspect(const QString &workdir,
                                            const QString &target,
                                            git_reset_t mode,
                                            const QString &targetRef) {
  ResetResult result;
  auto &s = result.snapshot;
  auto &error = result.error;
  s.mode = mode;
  if (mode != GIT_RESET_SOFT && mode != GIT_RESET_MIXED && mode != GIT_RESET_HARD) {
    error = QObject::tr("Choose Soft, Mixed or Hard reset."); return result;
  }
  git_repository *repo = nullptr;
  if (git_repository_open_ext(&repo, workdir.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr)) {
    error = nativeError(); return result;
  }
  const auto close = qScopeGuard([&] { git_repository_free(repo); });
  if (git_repository_is_bare(repo) || !git_repository_workdir(repo)) {
    error = QObject::tr("Reset requires a working-tree repository."); return result;
  }
  s.workdir = QFileInfo(QString::fromUtf8(git_repository_workdir(repo))).canonicalFilePath();
  s.gitdir = QDir(QString::fromUtf8(git_repository_path(repo))).absolutePath();
  const auto common = QDir(QString::fromUtf8(git_repository_commondir(repo))).absolutePath();
  error = pending(s.gitdir, common);
  if (!error.isEmpty()) return result;
  if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE) {
    error = QObject::tr("Finish or abort the pending Git operation before resetting."); return result;
  }
  git_reference *head = nullptr;
  if (git_repository_head(&head, repo)) { error = nativeError(); return result; }
  const auto freeHead = qScopeGuard([&] { git_reference_free(head); });
  s.branch = git_repository_head_detached(repo) ? "HEAD"
                                             : QString::fromUtf8(git_reference_name(head));
  s.head = oid(git_reference_target(head));
  if (!read(QDir(s.gitdir).filePath("HEAD"), s.headBytes, error)) return result;
  error = branchElsewhere(s.gitdir, common, s.branch);
  if (!error.isEmpty()) return result;
  if (QFileInfo::exists(QDir(s.gitdir).filePath("HEAD.lock")) ||
      QFileInfo::exists(QDir(common).filePath(s.branch + ".lock"))) {
    error = QObject::tr("HEAD or the current branch is locked by another Git operation."); return result;
  }
  git_index *index = nullptr;
  if (git_repository_index(&index, repo)) { error = nativeError(); return result; }
  const auto freeIndex = qScopeGuard([&] { git_index_free(index); });
  s.indexPath = QString::fromUtf8(git_index_path(index));
  if (QFileInfo::exists(s.indexPath + ".lock")) {
    error = QObject::tr("The index is locked by another Git operation."); return result;
  }
  if (git_index_read(index, true)) { error = nativeError(); return result; }
  if (git_index_has_conflicts(index)) {
    error = QObject::tr("Resolve index conflicts before resetting."); return result;
  }
  s.indexExists = QFileInfo::exists(s.indexPath);
  if (!read(s.indexPath, s.indexBytes, error)) return result;
  git_object *object = nullptr;
  if (git_revparse_single(&object, repo, (target + "^{commit}").toUtf8())) {
    error = nativeError(); return result;
  }
  const auto freeObject = qScopeGuard([&] { git_object_free(object); });
  s.target = oid(git_object_id(object));
  s.targetRef = targetRef;
  if (!targetRef.isEmpty()) {
    git_object *ref = nullptr;
    const int code = git_revparse_single(&ref, repo, (targetRef + "^{commit}").toUtf8());
    const auto refId = ref ? oid(git_object_id(ref)) : QString();
    git_object_free(ref);
    if (code || refId != s.target) {
      error = QObject::tr("The selected target reference changed. Select it again."); return result;
    }
  }
  if (mode != GIT_RESET_HARD) return result;
  git_tree *tree = nullptr;
  if (git_commit_tree(&tree, reinterpret_cast<git_commit *>(object))) {
    error = nativeError(); return result;
  }
  const auto freeTree = qScopeGuard([&] { git_tree_free(tree); });
  QSet<QString> targetPaths;
  if (git_tree_walk(tree, GIT_TREEWALK_PRE, treeEntry, &targetPaths)) {
    error = nativeError(); return result;
  }
  QSet<QString> watched = targetPaths;
  for (size_t i = 0; i < git_index_entrycount(index); ++i)
    watched.insert(QString::fromUtf8(git_index_get_byindex(index, i)->path));
  git_status_options options = GIT_STATUS_OPTIONS_INIT;
  options.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_INCLUDE_IGNORED |
                  GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS | GIT_STATUS_OPT_RECURSE_IGNORED_DIRS |
                  GIT_STATUS_OPT_EXCLUDE_SUBMODULES;
  git_status_list *status = nullptr;
  if (git_status_list_new(&status, repo, &options)) { error = nativeError(); return result; }
  const auto freeStatus = qScopeGuard([&] { git_status_list_free(status); });
  for (size_t i = 0; i < git_status_list_entrycount(status); ++i) {
    const auto entry = git_status_byindex(status, i);
    if (!(entry->status & (GIT_STATUS_WT_NEW | GIT_STATUS_IGNORED)) || !entry->index_to_workdir)
      continue;
    auto path = QString::fromUtf8(entry->index_to_workdir->new_file.path);
    if (path.endsWith('/')) path.chop(1);
    for (const auto &tracked : targetPaths) {
      if (overlaps(path, tracked)) {
        error = QObject::tr("Hard reset would overwrite untracked or ignored path '%1'. "
                            "Move it elsewhere before resetting.").arg(path);
        return result;
      }
    }
  }
  error = fingerprint(s.workdir, watched, s.worktreeHash);
  return result;
}

git::ResetResult git::ResetWorkflow::apply(const ResetSnapshot &snapshot) {
  auto result = inspect(snapshot.workdir, snapshot.target, snapshot.mode, snapshot.targetRef);
  if (!result.ok()) return result;
  const auto &now = result.snapshot;
  if (now.branch != snapshot.branch || now.head != snapshot.head ||
      now.headBytes != snapshot.headBytes || now.gitdir != snapshot.gitdir ||
      now.indexPath != snapshot.indexPath || now.indexExists != snapshot.indexExists ||
      now.indexBytes != snapshot.indexBytes || now.worktreeHash != snapshot.worktreeHash ||
      now.target != snapshot.target) {
    result.error = QObject::tr("HEAD, the current branch, index or working files changed. "
                              "Review the latest state and reopen Reset.");
    return result;
  }
  git_repository *repo = nullptr;
  if (git_repository_open_ext(&repo, snapshot.workdir.toUtf8(),
                              GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr)) {
    result.error = nativeError(); return result;
  }
  const auto close = qScopeGuard([&] { git_repository_free(repo); });
  git_object *target = nullptr;
  if (git_revparse_single(&target, repo, (snapshot.target + "^{commit}").toUtf8())) {
    result.error = nativeError(); return result;
  }
  const auto freeTarget = qScopeGuard([&] { git_object_free(target); });
  CheckoutGuard guard;
  git_tree *tree = nullptr;
  if (git_commit_tree(&tree, reinterpret_cast<git_commit *>(target))) {
    result.error = nativeError(); return result;
  }
  const auto freeTree = qScopeGuard([&] { git_tree_free(tree); });
  if (git_tree_walk(tree, GIT_TREEWALK_PRE, treeEntry, &guard.targetPaths)) {
    result.error = nativeError(); return result;
  }
  git_checkout_options checkout = GIT_CHECKOUT_OPTIONS_INIT;
  checkout.notify_flags = GIT_CHECKOUT_NOTIFY_UNTRACKED | GIT_CHECKOUT_NOTIFY_IGNORED;
  checkout.notify_cb = notify;
  checkout.notify_payload = &guard;
  result.attempted = true;
  if (git_reset(repo, target, snapshot.mode, &checkout)) result.error = nativeError();
  return result;
}
