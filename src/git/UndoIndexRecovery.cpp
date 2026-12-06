// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "UndoIndexRecovery.h"
#include "git2.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryFile>
#include <algorithm>

namespace {
QString nativeError() {
  const auto error = git_error_last();
  return error && error->message ? QString::fromUtf8(error->message)
                                 : QObject::tr("Git could not read or restore the saved index.");
}
QString oid(const git_oid *id) {
  char text[GIT_OID_MAX_HEXSIZE + 1];
  return QString::fromLatin1(git_oid_tostr(text, sizeof(text), id));
}
QString read(const QString &path, QByteArray &bytes) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
struct Context {
  git_repository *repo = nullptr;
  QString workdir, gitdir, indexPath, branch;
  QByteArray headKey;
  ~Context() { git_repository_free(repo); }
};
QString readHead(Context &ctx) {
  QByteArray bytes;
  auto error = read(QDir(ctx.gitdir).filePath("HEAD"), bytes);
  if (!error.isEmpty()) return error;
  git_reference *head = nullptr;
  const int code = git_repository_head(&head, ctx.repo);
  const auto release = qScopeGuard([&] { git_reference_free(head); });
  if (code && code != GIT_EUNBORNBRANCH && code != GIT_ENOTFOUND) return nativeError();
  ctx.headKey = bytes + '\0' + (head ? oid(git_reference_target(head)).toLatin1() : QByteArray());
  ctx.branch = bytes.startsWith("ref: ") ? QString::fromUtf8(bytes.mid(5)).trimmed() : QString();
  if (!ctx.branch.isEmpty()) {
    git_reference *branch = nullptr;
    const int branchCode = git_reference_lookup(&branch, ctx.repo, ctx.branch.toUtf8());
    const auto freeBranch = qScopeGuard([&] { git_reference_free(branch); });
    if (branchCode && branchCode != GIT_ENOTFOUND) return nativeError();
    if (branch && git_reference_type(branch) == GIT_REFERENCE_SYMBOLIC)
      return QObject::tr("Saved staging recovery requires a direct branch or detached HEAD. Check out the actual branch before recovering staging.");
  }
  return {};
}
QString open(const QString &workdir, Context &ctx) {
  if (git_repository_open_ext(&ctx.repo, workdir.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr))
    return nativeError();
  if (git_repository_is_bare(ctx.repo) || !git_repository_workdir(ctx.repo))
    return QObject::tr("Saved staging recovery requires a working-tree repository.");
  ctx.workdir = QFileInfo(QString::fromUtf8(git_repository_workdir(ctx.repo))).canonicalFilePath();
  ctx.gitdir = QDir(QString::fromUtf8(git_repository_path(ctx.repo))).absolutePath();
  git_buf index = GIT_BUF_INIT;
  const int code = git_repository_item_path(&index, ctx.repo, GIT_REPOSITORY_ITEM_INDEX);
  ctx.indexPath = QString::fromUtf8(index.ptr, index.size);
  git_buf_dispose(&index);
  if (code) return nativeError();
  if (QFileInfo(ctx.indexPath).isSymLink() ||
      QFileInfo(ctx.indexPath).dir().canonicalPath() != QDir(ctx.gitdir).canonicalPath())
    return QObject::tr("Recovery requires this worktree's regular index file inside its Git directory.");
  return readHead(ctx);
}
QString available(const Context &ctx) {
  if (git_repository_state(ctx.repo) != GIT_REPOSITORY_STATE_NONE)
    return QObject::tr("Finish or abort the pending Git operation before recovering staging.");
  const auto common = QString::fromUtf8(git_repository_commondir(ctx.repo));
  for (const auto &dir : {ctx.gitdir, common})
    for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge",
                             "rebase-apply", "sequencer", "gitflow/state/merge.json"})
      if (QFileInfo::exists(QDir(dir).filePath(marker)))
        return QObject::tr("Finish or abort the pending Git operation before recovering staging.");
  return {};
}
QString backupBytes(const Context &ctx, const QString &path, QByteArray &bytes) {
  const QFileInfo file(path);
  if (!file.exists() || !file.isFile() || file.isSymLink() ||
      file.dir().canonicalPath() != QDir(ctx.gitdir).canonicalPath() ||
      !file.fileName().startsWith("undo-index-backup-"))
    return QObject::tr("The saved index is missing or does not belong to this worktree.");
  return read(file.absoluteFilePath(), bytes);
}
QString run(const Context &ctx, const QStringList &args, const QString &index) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"})
    env.remove(key);
  env.insert("GIT_INDEX_FILE", index);
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(ctx.workdir);
  process.start("git", QStringList{"-c", "core.fsmonitor=false", "-c", "core.splitIndex=false"} + args);
  process.closeWriteChannel();
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished();
    return QObject::tr("Preparing the private index timed out.");
  }
  if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not prepare the private index.") : error;
}
struct PrivateIndex {
  QTemporaryFile file;
  git_index *index = nullptr;
  ~PrivateIndex() {
    git_index_free(index);
    if (!file.fileName().isEmpty()) QFile::remove(file.fileName() + ".lock");
  }
  QString load(const Context &ctx, const QByteArray &bytes, bool expand, bool exists = true) {
    file.setFileTemplate(QFileInfo(ctx.indexPath).dir().filePath("git-manager-recover-index-XXXXXX"));
    if (!file.open() || file.write(bytes) != bytes.size() || !file.flush()) return file.errorString();
    file.close();
    QString error;
    if (!exists) {
      QFile::remove(file.fileName());
      error = run(ctx, {"read-tree", "--empty"}, file.fileName());
    } else if (expand) {
      error = run(ctx, {"update-index", "--no-split-index"}, file.fileName());
    }
    if (!error.isEmpty()) return error;
#ifdef GIT_EXPERIMENTAL_SHA256
    git_index_options options = GIT_INDEX_OPTIONS_INIT;
    options.oid_type = git_repository_oid_type(ctx.repo);
    const int code = git_index_open_ext(&index, file.fileName().toUtf8(), &options);
#else
    const int code = git_index_open(&index, file.fileName().toUtf8());
#endif
    if (code) return nativeError();
    if (git_index_has_conflicts(index)) return QObject::tr("Recovery is unavailable for an index with unresolved conflicts.");
    return {};
  }
};
bool same(const git_index_entry *a, const git_index_entry *b) {
  if (!a || !b) return a == b;
  return a->mode == b->mode && git_oid_equal(&a->id, &b->id) &&
      (a->flags & GIT_INDEX_ENTRY_VALID) == (b->flags & GIT_INDEX_ENTRY_VALID) &&
      (a->flags_extended & GIT_INDEX_ENTRY_EXTENDED_FLAGS) ==
          (b->flags_extended & GIT_INDEX_ENTRY_EXTENDED_FLAGS);
}
void describe(git::UndoIndexRecoveryEntry &row, const git_index_entry *current,
              const git_index_entry *saved) {
  row.currentExists = current;
  row.savedExists = saved;
  if (current) {
    row.currentId = oid(&current->id); row.currentMode = current->mode;
    row.currentFlags = current->flags & GIT_INDEX_ENTRY_VALID;
    row.currentExtended = current->flags_extended & GIT_INDEX_ENTRY_EXTENDED_FLAGS;
  }
  if (saved) {
    row.savedId = oid(&saved->id); row.savedMode = saved->mode;
    row.savedFlags = saved->flags & GIT_INDEX_ENTRY_VALID;
    row.savedExtended = saved->flags_extended & GIT_INDEX_ENTRY_EXTENDED_FLAGS;
  }
}
bool matches(const git::UndoIndexRecoveryEntry &row, const git_index_entry *entry) {
  return row.currentExists == bool(entry) && (!entry ||
      (row.currentId == oid(&entry->id) && row.currentMode == entry->mode &&
       row.currentFlags == (entry->flags & GIT_INDEX_ENTRY_VALID) &&
       row.currentExtended == (entry->flags_extended & GIT_INDEX_ENTRY_EXTENDED_FLAGS)));
}
QString currentBytes(const Context &ctx, QByteArray &bytes) {
  return QFileInfo::exists(ctx.indexPath) ? read(ctx.indexPath, bytes) : QString();
}
QString prepare(const git::UndoIndexRecoverySnapshot &snapshot, Context &ctx,
                PrivateIndex &current, PrivateIndex &saved) {
  auto error = open(snapshot.workdir, ctx);
  if (error.isEmpty()) error = available(ctx);
  if (!error.isEmpty()) return error;
  if (ctx.gitdir != snapshot.gitdir || ctx.indexPath != snapshot.indexPath || ctx.headKey != snapshot.headKey)
    return QObject::tr("HEAD or the current worktree changed. Reload saved staging before restoring.");
  QByteArray backup, bytes;
  error = backupBytes(ctx, snapshot.backupPath, backup);
  if (!error.isEmpty()) return error;
  if (QCryptographicHash::hash(backup, QCryptographicHash::Sha256) != snapshot.backupHash)
    return QObject::tr("The saved index changed. Reload it before restoring.");
  error = saved.load(ctx, backup, false);
  if (error.isEmpty()) error = currentBytes(ctx, bytes);
  if (error.isEmpty()) error = current.load(ctx, bytes, true, QFileInfo::exists(ctx.indexPath));
  return error;
}
QString blob(git_repository *repo, const git_index_entry *entry, QByteArray &bytes) {
  if (!entry) return {};
  if (entry->mode == GIT_FILEMODE_COMMIT)
    return QObject::tr("Submodule commit: %1").arg(oid(&entry->id));
  git_blob *object = nullptr;
  if (git_blob_lookup(&object, repo, &entry->id)) return nativeError();
  const auto free = qScopeGuard([&] { git_blob_free(object); });
  if (git_blob_rawsize(object) > 256 * 1024)
    return QObject::tr("Content preview is limited to 256 KiB per side. The saved entry can still be restored.");
  bytes = QByteArray(static_cast<const char *>(git_blob_rawcontent(object)), git_blob_rawsize(object));
  return {};
}
int hunk(const git_diff_delta *, const git_diff_hunk *hunk, void *payload) {
  *static_cast<QByteArray *>(payload) += QByteArray(hunk->header, hunk->header_len);
  return 0;
}
int line(const git_diff_delta *, const git_diff_hunk *, const git_diff_line *line, void *payload) {
  auto &text = *static_cast<QByteArray *>(payload);
  if (text.size() > 128 * 1024) return GIT_EUSER;
  if (line->origin == '+' || line->origin == '-' || line->origin == ' ') text += line->origin;
  text += QByteArray(line->content, line->content_len);
  return 0;
}
}

git::UndoIndexRecoveryResult git::UndoIndexRecovery::list(const QString &workdir) {
  UndoIndexRecoveryResult result;
  Context ctx;
  result.error = open(workdir, ctx);
  if (!result.ok()) return result;
  const QDir dir(ctx.gitdir);
  for (const auto &file : dir.entryInfoList({"undo-index-backup-*"}, QDir::Files | QDir::NoSymLinks, QDir::Time))
    result.backups << UndoIndexBackup{file.absoluteFilePath(), file.lastModified(), file.size()};
  return result;
}

git::UndoIndexRecoveryResult git::UndoIndexRecovery::inspect(const QString &workdir, const QString &backupPath) {
  UndoIndexRecoveryResult result;
  Context ctx;
  result.error = open(workdir, ctx);
  if (result.ok()) result.error = available(ctx);
  if (!result.ok()) return result;
  auto &s = result.snapshot;
  s.workdir = ctx.workdir; s.gitdir = ctx.gitdir; s.indexPath = ctx.indexPath;
  s.backupPath = QFileInfo(backupPath).absoluteFilePath(); s.headKey = ctx.headKey;
  QByteArray backup, bytes;
  result.error = backupBytes(ctx, backupPath, backup);
  if (!result.ok()) return result;
  s.backupHash = QCryptographicHash::hash(backup, QCryptographicHash::Sha256);
  PrivateIndex current, saved;
  result.error = saved.load(ctx, backup, false);
  if (result.ok()) result.error = currentBytes(ctx, bytes);
  if (result.ok()) result.error = current.load(ctx, bytes, true, QFileInfo::exists(ctx.indexPath));
  if (!result.ok()) return result;
  QSet<QString> paths;
  for (auto index : {current.index, saved.index})
    for (size_t i = 0; i < git_index_entrycount(index); ++i)
      paths.insert(QString::fromUtf8(git_index_get_byindex(index, i)->path));
  auto sorted = paths.values(); std::sort(sorted.begin(), sorted.end());
  for (const auto &path : sorted) {
    const auto before = git_index_get_bypath(current.index, path.toUtf8(), 0);
    const auto after = git_index_get_bypath(saved.index, path.toUtf8(), 0);
    if (same(before, after)) continue;
    UndoIndexRecoveryEntry row; row.path = path;
    describe(row, before, after);
    s.entries << row;
  }
  return result;
}

git::UndoIndexRecoveryResult git::UndoIndexRecovery::preview(const UndoIndexRecoverySnapshot &snapshot,
                                                           const QString &path) {
  UndoIndexRecoveryResult result;
  result.snapshot = snapshot;
  const auto row = std::find_if(snapshot.entries.cbegin(), snapshot.entries.cend(),
                                [&](const auto &entry) { return entry.path == path; });
  if (row == snapshot.entries.cend()) { result.error = QObject::tr("Select a differing index entry."); return result; }
  Context ctx; PrivateIndex current, saved;
  result.error = prepare(snapshot, ctx, current, saved);
  if (!result.ok()) return result;
  const auto before = git_index_get_bypath(current.index, path.toUtf8(), 0);
  const auto after = git_index_get_bypath(saved.index, path.toUtf8(), 0);
  if (!matches(*row, before)) { result.error = QObject::tr("This index entry changed. Reload before restoring."); return result; }
  result.preview = QObject::tr("Current Index → Saved Index: %1\nCurrent: %2, mode %3, flags %4/%5\nSaved: %6, mode %7, flags %8/%9\n\n")
      .arg(path, row->currentExists ? row->currentId : QObject::tr("absent"))
      .arg(row->currentMode, 0, 8).arg(row->currentFlags).arg(row->currentExtended)
      .arg(row->savedExists ? row->savedId : QObject::tr("absent"))
      .arg(row->savedMode, 0, 8).arg(row->savedFlags).arg(row->savedExtended);
  QByteArray oldBytes, newBytes;
  const auto oldMessage = blob(ctx.repo, before, oldBytes), newMessage = blob(ctx.repo, after, newBytes);
  if (!oldMessage.isEmpty() || !newMessage.isEmpty()) {
    result.preview += oldMessage + '\n' + newMessage; return result;
  }
  if (oldBytes.contains('\0') || newBytes.contains('\0')) {
    result.preview += QObject::tr("Binary content differs. Recovery copies the saved blob exactly."); return result;
  }
  QByteArray diff;
  git_diff_options options = GIT_DIFF_OPTIONS_INIT;
  const int code = git_diff_buffers(oldBytes.constData(), oldBytes.size(), "Current Index",
      newBytes.constData(), newBytes.size(), "Saved Index", &options, nullptr, nullptr, hunk, line, &diff);
  if (code && code != GIT_EUSER) result.error = nativeError();
  result.preview += QString::fromUtf8(diff);
  if (code == GIT_EUSER) result.preview += '\n' + QObject::tr("Preview truncated.");
  if (oldBytes == newBytes) result.preview += QObject::tr("Content is identical; mode or index flags differ.");
  return result;
}

git::UndoIndexRecoveryResult git::UndoIndexRecovery::restore(const UndoIndexRecoverySnapshot &snapshot,
                                                           const QStringList &paths) {
  UndoIndexRecoveryResult result;
  result.snapshot = snapshot;
  if (paths.isEmpty()) { result.error = QObject::tr("Choose the index entries to restore."); return result; }
  Context trusted;
  result.error = open(snapshot.workdir, trusted);
  if (!result.ok()) return result;
  if (trusted.indexPath != snapshot.indexPath || trusted.gitdir != snapshot.gitdir) {
    result.error = QObject::tr("The worktree index location changed. Reload before restoring."); return result;
  }
  QFile lock(trusted.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    result.error = QObject::tr("The index is locked by another Git operation. Try again after it finishes."); return result;
  }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  Context ctx; PrivateIndex current, saved;
  result.error = prepare(snapshot, ctx, current, saved);
  if (!result.ok()) return result;
  git_transaction *refs = nullptr;
  const auto releaseRefs = qScopeGuard([&] { git_transaction_free(refs); });
  if (git_transaction_new(&refs, ctx.repo) || git_transaction_lock_ref(refs, "HEAD") ||
      (!ctx.branch.isEmpty() && git_transaction_lock_ref(refs, ctx.branch.toUtf8()))) {
    result.error = nativeError(); return result;
  }
  result.error = readHead(ctx);
  if (!result.ok()) return result;
  if (ctx.headKey != snapshot.headKey) { result.error = QObject::tr("HEAD changed. Reload before restoring staging."); return result; }
  const QSet<QString> selected(paths.begin(), paths.end());
  for (const auto &path : selected) {
    const auto row = std::find_if(snapshot.entries.cbegin(), snapshot.entries.cend(),
                                  [&](const auto &entry) { return entry.path == path; });
    if (row == snapshot.entries.cend() || !matches(*row, git_index_get_bypath(current.index, path.toUtf8(), 0))) {
      result.error = QObject::tr("Selected staging changed. Reload before restoring; no entries were written."); return result;
    }
    const auto entry = git_index_get_bypath(saved.index, path.toUtf8(), 0);
    if (!entry) continue;
    if (entry->mode != GIT_FILEMODE_COMMIT && !(entry->flags_extended & GIT_INDEX_ENTRY_INTENT_TO_ADD)) {
      git_blob *object = nullptr;
      if (git_blob_lookup(&object, ctx.repo, &entry->id)) { result.error = nativeError(); return result; }
      git_blob_free(object);
    }
    for (size_t i = 0; i < git_index_entrycount(current.index); ++i) {
      const auto other = QString::fromUtf8(git_index_get_byindex(current.index, i)->path);
      if (!selected.contains(other) && (path.startsWith(other + '/') || other.startsWith(path + '/'))) {
        result.error = QObject::tr("Restoring '%1' would replace another index path '%2'. Select both paths or keep the current staging.").arg(path, other);
        return result;
      }
    }
  }
  for (const auto &path : selected) {
    const int code = git_index_remove_bypath(current.index, path.toUtf8());
    if (code && code != GIT_ENOTFOUND) { result.error = nativeError(); return result; }
  }
  for (const auto &path : selected) {
    const auto entry = git_index_get_bypath(saved.index, path.toUtf8(), 0);
    if (entry && git_index_add(current.index, entry)) { result.error = nativeError(); return result; }
  }
  if (git_index_write(current.index)) { result.error = nativeError(); return result; }
  QByteArray bytes, backup;
  result.error = read(current.file.fileName(), bytes);
  if (result.ok()) result.error = backupBytes(ctx, snapshot.backupPath, backup);
  if (!result.ok()) return result;
  if (QCryptographicHash::hash(backup, QCryptographicHash::Sha256) != snapshot.backupHash) {
    result.error = QObject::tr("The saved index changed before staging could be restored."); return result;
  }
  result.error = available(ctx);
  if (!result.ok()) return result;
  AtomicSaveFile output(ctx.indexPath);
  output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
    result.error = output.errorString(); return result;
  }
  result.changed = true;
  return result;
}
