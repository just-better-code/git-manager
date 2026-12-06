//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "Index.h"
#include "Commit.h"
#include "Reference.h"
#include "Repository.h"
#include "Signature.h"
#include "Submodule.h"
#include "Tree.h"
#include "git2/commit.h"
#include "git2/ignore.h"
#include "git2/refs.h"
#include "git2/repository.h"
#include "git2/status.h"
#include "git2/tree.h"
#include "git2/attr.h"
#include "git2/sys/errors.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>

namespace git {

namespace {

void countDirectoryEntries(const QString &file, int &count) {
  QDir dir(file);
  auto filters = QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot;
  for (const QString &entry : dir.entryList(filters)) {
    QString file = dir.filePath(entry);
    const QFileInfo info(file);
    if (info.isDir() && !info.isSymLink()) {
      countDirectoryEntries(file, count);
    } else {
      // Cut off at 100 entries.
      count = (count == 100) ? -1 : count + 1;
    }

    if (count < 0)
      return;
  }
}

bool indexCommand(const QString &root, const QString &index, const QStringList &args) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_INDEX_FILE", index);
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  process.setProcessEnvironment(env);
  process.start("git", QStringList{"-C", root} + args);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished();
    git_error_set_str(GIT_ERROR_INDEX, "The index operation did not finish.");
    return false;
  }
  if (process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return true;
  const auto detail = process.readAllStandardError();
  git_error_set_str(GIT_ERROR_INDEX, detail.isEmpty() ? "Unable to prepare the index transaction." : detail.constData());
  return false;
}

QByteArray headIdentity(git::Repository repo) {
  const auto head = repo.head();
  QByteArray identity = (head.isValid() ? head.qualifiedName() : repo.unbornHeadName()).toUtf8();
  if (head.isValid()) identity += '\0' + head.target().id().toByteArray();
  return identity;
}

} // namespace

Index::Data::Data(git_index *index) : index(index) {}

Index::Data::~Data() { git_index_free(index); }

Index::Index() {}

Index::Index(git_index *index) : d(index ? new Data(index) : nullptr) {}

Index::operator git_index *() const { return isValid() ? d->index : nullptr; }

Index::Conflict Index::conflict(const QString &path) const {
  const git_index_entry *ancestor, *ours, *theirs;
  if (git_index_conflict_get(&ancestor, &ours, &theirs, d->index,
                             path.toUtf8()))
    return Conflict();

  Id ancestorId = ancestor ? ancestor->id : Id();
  Id oursId = ours ? ours->id : Id();
  Id theirsId = theirs ? theirs->id : Id();
  return {ancestorId, oursId, theirsId};
}

git_filemode_t Index::mode(const QString &path) const {
  const git_index_entry *entry = this->entry(path);
  if (!entry)
    return GIT_FILEMODE_UNREADABLE;

  return static_cast<git_filemode_t>(entry->mode);
}

bool Index::setMode(const QString &path, git_filemode_t mode) {
  return transact(path, [&](Index &index) { return index.setModePrivate(path, mode); });
}

bool Index::setModePrivate(const QString &path, git_filemode_t mode) {
  const git_index_entry *entry = this->entry(path);
  if (!entry) {
    git_error_set_str(GIT_ERROR_INDEX, "The file is not present in the index.");
    return stageError(path);
  }

  git_index_entry copy = *entry;
  copy.mode = mode;
  if (git_index_add(d->index, &copy) || git_index_write(d->index))
    return stageError(path);
  d->stagedCache.remove(path);
  Repository repo(git_index_owner(d->index));
  emit repo.notifier()->indexChanged({path});
  return true;
}

bool Index::isTracked(const QString &path) const { return entry(path); }

bool Index::assumeUnchanged(const QString &path) const {
  const auto item = entry(path);
  return item && (item->flags & GIT_INDEX_ENTRY_VALID);
}

bool Index::skipWorktree(const QString &path) const {
  const auto item = entry(path);
  return item && (item->flags_extended & GIT_INDEX_ENTRY_SKIP_WORKTREE);
}

Index::StagedState Index::isStaged(const QString &path) const {
  QMap<QString, StagedState>::const_iterator it = d->stagedCache.find(path);
  if (it != d->stagedCache.end())
    return it.value();

  Repository repo(git_index_owner(d->index));
  Submodule sm = repo.lookupSubmodule(path);

  // Handle untracked directories.
  QFileInfo info(repo.workdir().filePath(path));
  if (!sm.isValid() && !info.isSymLink() && info.isDir())
    return d->stagedCache.insert(path, Unstaged).value();

  uint32_t headMode = GIT_FILEMODE_UNREADABLE;
  uint32_t indexMode = GIT_FILEMODE_UNREADABLE;
  Id head = sm.isValid() ? sm.headId() : headId(path, &headMode);
  Id index = sm.isValid() ? sm.indexId() : indexId(path, &indexMode);

  // Handle untracked files.
  if (!head.isValid() && !index.isValid())
    return d->stagedCache.insert(path, Unstaged).value();

  if (assumeUnchanged(path) || skipWorktree(path))
    return d->stagedCache.insert(path, head == index && headMode == indexMode ? Unstaged : Staged).value();

  uint32_t workdirMode = GIT_FILEMODE_UNREADABLE;
  std::optional<Id> workdirOpt =
      sm.isValid() ? sm.workdirId() : workdirId(path, &workdirMode);

  // Handle filter callback error.
  if (!workdirOpt.has_value())
    return d->stagedCache.insert(path, Unstaged).value();

  Id workdir = workdirOpt.value();

  // Handle dirty submodules.
  if (sm.isValid() && head == workdir)
    return d->stagedCache.insert(path, Disabled).value();

  if (index == workdir && indexMode == workdirMode)
    return d->stagedCache.insert(path, Staged).value();

  if (head == index && headMode == indexMode)
    return d->stagedCache.insert(path, Unstaged).value();

  if (conflict(path).isValid())
    return d->stagedCache.insert(path, Conflicted).value();

  return d->stagedCache.insert(path, PartiallyStaged).value();
}

bool Index::setStaged(const QStringList &files, bool staged, bool yieldFocus) {
  if (files.isEmpty()) return true;
  Repository repo(git_index_owner(d->index));
  auto notifier = repo.notifier();
  const auto expectedHead = headIdentity(repo);
  QStringList approved;
  // Confirm costly work before acquiring Git's index lock. The transaction
  // subsequently reads the current index rather than this handle's old cache.
  for (const auto &file : files) {
    if (staged) {
      const QFileInfo info(repo.workdir().filePath(file));
      if (!info.isSymLink() && info.isDir()) {
        int count = 0;
        countDirectoryEntries(info.absoluteFilePath(), count);
        bool allow = true;
        emit notifier->directoryAboutToBeStaged(file, count, allow);
        if (!allow) continue;
      } else if (info.size() > 10000000 && !(repo.lfsIsInitialized() && repo.attributeValue("filter", file) == "lfs")) {
        bool allow = true;
        emit notifier->largeFileAboutToBeStaged(file, info.size(), allow);
        if (!allow) continue;
      }
    }
    approved.append(file);
  }
  if (approved.isEmpty()) return true;
  return transact(approved.first(), [&](Index &index) { return index.setStagedPrivate(approved, staged, yieldFocus); }, expectedHead);
}

bool Index::setStagedPrivate(const QStringList &files, bool staged, bool yieldFocus) {
  bool dirAdded = false;
  QStringList changedFiles;
  Repository repo(git_index_owner(d->index));
  RepositoryNotifier *notifier = repo.notifier();
  // A rename is one selection, but updating the index requires both entries.
  // Resolve this before the first write, including already staged renames whose
  // destination has acquired further working changes.
  QStringList selected = files;
  const auto status = repo.status(*this);
  const auto stagedChanges = repo.stagedDiff(*this);
  for (const auto &diff : {status, stagedChanges}) {
    if (!diff.isValid()) continue;
    for (int i = 0; i < diff.count(); ++i) {
      if (diff.status(i) != GIT_DELTA_RENAMED) continue;
      const auto paths = diff.paths(i);
      if (selected.contains(paths.first()) || selected.contains(paths.last()))
        selected.append(paths);
    }
  }
  selected.removeDuplicates();
  for (const QString &file : selected) {
    QByteArray path = file.toUtf8();
    const auto oldEntry = entry(file);
    const uint16_t oldValid = oldEntry ? oldEntry->flags & GIT_INDEX_ENTRY_VALID : 0;
    const uint16_t oldSkip = oldEntry ? oldEntry->flags_extended & GIT_INDEX_ENTRY_SKIP_WORKTREE : 0;
    if (staged && (oldValid || oldSkip)) continue;

    // Get the id and mode of the file in the HEAD commit.
    Id fileId;
    bool fileExists = false;
    uint32_t fileMode = GIT_FILEMODE_UNREADABLE;
    if (staged) {
      const QFileInfo info(repo.workdir().filePath(file));
      fileExists = info.exists() || info.isSymLink();
    } else {
      // Lookup HEAD commit.
      fileId = headId(file, &fileMode);
      fileExists = !fileId.isNull();
    }

    // submodule
    if (Submodule submodule = repo.lookupSubmodule(file)) {
      if (staged) {
        if (git_submodule_add_to_index(submodule, false))
          return stageError(file);
      } else {
        if (fileExists) {
          // Reset to HEAD id.
          Id headId = submodule.headId();

          git_index_entry entry;
          memset(&entry, 0, sizeof(git_index_entry));

          entry.path = path;
          entry.flags = oldValid;
          entry.flags_extended = oldSkip;
          entry.mode = fileMode;
          git_oid_cpy(&entry.id, headId);

          // Set timestamps.
          Repository smRepo = submodule.open();
          if (!smRepo.isValid())
            return stageError(file);

          Commit smHead = smRepo.lookupCommit(headId);
          if (!smHead.isValid())
            return stageError(file);

          git_time_t time = smHead.committer().date().toSecsSinceEpoch();
          entry.ctime.seconds = time;
          entry.ctime.nanoseconds = 0;
          entry.mtime.seconds = time;
          entry.mtime.nanoseconds = 0;

          if (git_index_add(d->index, &entry))
            return stageError(file);
        } else {
          // Remove from index.
          if (git_index_remove_bypath(d->index, path))
            return stageError(file);
        }
      }

      repo.invalidateSubmoduleCache();
      changedFiles.append(file);
      continue;
    }

    // regular file
    if (staged) {
      if (fileExists) {
        QDir dir = repo.workdir();
        QFileInfo info(dir.filePath(file));
        if (!info.isSymLink() && info.isDir()) {
          // FIXME: This is a workaround.
          QString current = QDir::currentPath();
          QDir::setCurrent(dir.path());

          int count = 0;
          bool allow = true;
          countDirectoryEntries(file, count);
          emit notifier->directoryAboutToBeStaged(file, count, allow);
          bool added = (allow && addDirectory(file));

          QDir::setCurrent(current);

          if (!allow)
            continue;
          if (!added)
            return stageError(file);

          dirAdded = true;

        } else {
          bool allow = false;
          if (repo.lfsIsInitialized()) {
            const auto value = repo.attributeValue("filter", file);
            if (value == "lfs") {
              allow = true;
            }
          }
          int size = QFileInfo(repo.workdir(), file).size();
          if (size <= 10000000) // 10MB
            allow = true;
          else if (!allow) {
            allow = true;
            emit notifier->largeFileAboutToBeStaged(file, size, allow);
          }

          if (!allow)
            continue;

          if (git_index_add_bypath(d->index, path)) {
            return stageError(file);
          }
        }

      } else {
        // Remove from index.
        if (git_index_remove_bypath(d->index, path)) {
          return stageError(file);
        }
      }

    } else {
      if (fileExists) {
        // Reset to HEAD tree entry.
        git_index_entry entry;
        memset(&entry, 0, sizeof(git_index_entry));

        entry.path = path;
        entry.flags = oldValid;
        entry.flags_extended = oldSkip;
        entry.mode = fileMode;
        git_oid_cpy(&entry.id, fileId);

        if (git_index_add(d->index, &entry)) {
          return stageError(file);
        }
      } else {
        // Remove from index.
        if (git_index_remove_bypath(d->index, path)) {
          return stageError(file);
        }
      }
    }

    changedFiles.append(file);
  }

  if (!changedFiles.isEmpty()) {
    if (git_index_write(d->index))
      return stageError(changedFiles.first());
    for (const QString &changedFile : changedFiles)
      d->stagedCache.remove(changedFile);
    emit notifier->indexChanged(changedFiles, yieldFocus);
  }

  if (dirAdded)
    emit notifier->directoryStaged();
  return true;
}

bool Index::add(const QString &path, const QByteArray &buffer) {
  return transact(path, [&](Index &index) { return index.addPrivate(path, buffer); });
}

bool Index::addPrivate(const QString &path, const QByteArray &buffer) {
  const git_index_entry *entry = this->entry(path);
  if (!entry) {
    if (git_index_add_bypath(d->index, path.toUtf8()))
      return stageError(path);
    entry = this->entry(path);
  }

  if (!entry)
    return stageError(path);

  if (git_index_add_from_buffer(d->index, entry, buffer, buffer.size()))
    return stageError(path);

  if (git_index_write(d->index))
    return stageError(path);
  d->stagedCache.remove(path);
  git::Repository repo(git_index_owner(d->index));
  emit repo.notifier()->indexChanged({path});
  return true;
}

bool Index::transact(const QString &path, const std::function<bool(Index &)> &mutation,
                     const QByteArray &expectedHead) {
  Repository repo(git_index_owner(d->index));
  const auto indexPath = QString::fromUtf8(git_index_path(d->index));
  QFile lock(indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    git_error_set_str(GIT_ERROR_INDEX, "The index is locked by another operation. Try again when it finishes.");
    return stageError(path);
  }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  const auto head = headIdentity(repo);
  if (!expectedHead.isEmpty() && head != expectedHead) {
    git_error_set_str(GIT_ERROR_INDEX, "HEAD changed while reviewing staging. Refresh and try again.");
    return stageError(path);
  }
  QFile original(indexPath);
  const bool existed = original.exists();
  QByteArray baseline;
  if (existed) {
    if (!original.open(QIODevice::ReadOnly)) {
      git_error_set_str(GIT_ERROR_INDEX, original.errorString().toUtf8().constData());
      return stageError(path);
    }
    baseline = original.readAll();
    if (original.error() != QFileDevice::NoError) {
      git_error_set_str(GIT_ERROR_INDEX, original.errorString().toUtf8().constData());
      return stageError(path);
    }
    original.close();
  }
  QTemporaryFile alternate(QFileInfo(indexPath).dir().filePath("git-manager-staging-XXXXXX"));
  if (!alternate.open() || alternate.write(baseline) != baseline.size()) {
    git_error_set_str(GIT_ERROR_INDEX, alternate.errorString().toUtf8().constData());
    return stageError(path);
  }
  const auto privatePath = alternate.fileName();
  alternate.close();
  const auto cleanup = qScopeGuard([&] { QFile::remove(privatePath + ".lock"); });
  if (!existed) {
    if (!QFile::remove(privatePath) || !indexCommand(repo.workdir().path(), privatePath, {"read-tree", "--empty"}))
      return stageError(path);
  }
  auto worker = Repository::open(repo.workdir().path());
  git_index *raw = nullptr;
  if (!worker.isValid()) return stageError(path);
  if (git_index_open(&raw, privatePath.toUtf8())) {
    // Native Git does not retain libgit2's optional NAME extension. Avoid any
    // native rewrite of ordinary indexes; expand only an actual split index.
    const auto detail = git_error_last();
    if (!detail || !QByteArray(detail->message).contains("unsupported mandatory extension: 'link'") ||
        !indexCommand(repo.workdir().path(), privatePath, {"update-index", "--no-split-index"}) ||
        git_index_open(&raw, privatePath.toUtf8())) return stageError(path);
  }
  Index index(raw);
  worker.setIndex(index);
  QStringList changed;
  bool yieldFocus = true, directory = false;
  QObject context;
  QObject::connect(worker.notifier(), &RepositoryNotifier::indexChanged, &context,
                   [&](const QStringList &paths, bool yield) { changed.append(paths); yieldFocus = yield; });
  QObject::connect(worker.notifier(), &RepositoryNotifier::directoryStaged, &context, [&] { directory = true; });
  if (!mutation(index)) return stageError(path);
  if (changed.isEmpty()) {
    // A skipped flag-protected entry leaves the real (possibly split) index
    // untouched. Refresh where supported; this is not a successful mutation.
    if (!reload()) return stageError(path);
    return true;
  }
  QFile result(privatePath);
  if (!result.open(QIODevice::ReadOnly)) {
    git_error_set_str(GIT_ERROR_INDEX, result.errorString().toUtf8().constData());
    return stageError(path);
  }
  const auto bytes = result.readAll();
  if (result.error() != QFileDevice::NoError) {
    git_error_set_str(GIT_ERROR_INDEX, result.errorString().toUtf8().constData());
    return stageError(path);
  }
  // The lock coordinates Git writers; also refuse an unexpected direct rewrite.
  QFile current(indexPath);
  const bool readable = !existed || current.open(QIODevice::ReadOnly);
  const auto currentBytes = existed && readable ? current.readAll() : QByteArray();
  if (!readable || current.error() != QFileDevice::NoError || current.exists() != existed ||
      (existed && currentBytes != baseline) || headIdentity(repo) != head) {
    git_error_set_str(GIT_ERROR_INDEX, "The index or HEAD changed during staging. Refresh and try again.");
    return stageError(path);
  }
  AtomicSaveFile output(indexPath);
  output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
    git_error_set_str(GIT_ERROR_INDEX, output.errorString().toUtf8().constData());
    return stageError(path);
  }
  if (!reload()) {
    git_error_set_str(GIT_ERROR_INDEX, "The index was saved, but its cached state could not be reloaded. Reopen the repository before continuing.");
    return stageError(path);
  }
  changed.removeDuplicates();
  emit repo.notifier()->indexChanged(changed, yieldFocus);
  if (directory) emit repo.notifier()->directoryStaged();
  return true;
}

bool Index::stageError(const QString &path) {
  const auto native = git_error_last();
  const int errorClass = native ? native->klass : GIT_ERROR_INDEX;
  auto detail = Repository::lastError(QStringLiteral("Unable to update the index."));
  // Failed writes leave libgit2's shared index modified in memory. Discard that
  // uncommitted state before notifying any model or error dialog.
  const bool restored = reload();
  d->stagedCache.clear();
  if (!restored)
    detail += QStringLiteral("\nUnable to reload the index from disk: ") + Repository::lastError();
  git_error_set_str(errorClass, detail.toUtf8().constData());
  Repository repo(git_index_owner(d->index));
  emit repo.notifier()->indexStageError(path);
  return false;
}

void Index::read() {
  git_index_read(d->index, false);
  d->stagedCache.clear();
}

bool Index::reload() {
  if (!isValid() || git_index_read(d->index, true))
    return false;
  d->stagedCache.clear();
  return true;
}

Tree Index::writeTree() const {
  // Write the index tree.
  git_oid id;
  if (git_index_write_tree(&id, d->index))
    return Tree();

  git_tree *tree = nullptr;
  git_repository *repo = git_index_owner(d->index);
  git_tree_lookup(&tree, repo, &id);
  return Tree(tree);
}

bool Index::hasConflicts() const { return git_index_has_conflicts(d->index); }

Index Index::create() {
  git_index *index = nullptr;
  git_index_new(&index);
  return Index(index);
}

const git_index_entry *Index::entry(const QString &path, int stage) const {
  return git_index_get_bypath(d->index, path.toUtf8(), stage);
}

bool Index::addDirectory(const QString &file) const {
  QDir dir(file);
  git_repository *repo = git_index_owner(d->index);
  auto filters = QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot;
  for (const QString &entry : dir.entryList(filters)) {
    QString file = dir.filePath(entry);
    const QFileInfo info(file);
    if (info.isDir() && !info.isSymLink()) {
      if (!addDirectory(file))
        return false;
      continue;
    }

    int ignored = 0;
    QByteArray path = file.toUtf8();
    if (git_ignore_path_is_ignored(&ignored, repo, path) || ignored)
      continue;

    if (git_index_add_bypath(d->index, path))
      return false;
  }

  return true;
}

Id Index::headId(const QString &path, uint32_t *mode) const {
  Repository repo(git_index_owner(d->index));
  Reference head = repo.head();
  if (!head.isValid())
    return Id();

  Commit commit = head.target();
  if (!head.isValid())
    return Id();

  git_tree_entry *entry = nullptr;
  const auto tree = commit.tree();
  if (!tree.isValid())
    return Id(); // broken repository?
  if (git_tree_entry_bypath(&entry, tree, path.toUtf8()))
    return Id();

  if (mode)
    *mode = git_tree_entry_filemode_raw(entry);

  Id id(git_tree_entry_id(entry));

  git_tree_entry_free(entry);

  return id;
}

Id Index::indexId(const QString &path, uint32_t *mode) const {
  const git_index_entry *entry = this->entry(path);
  if (!entry)
    return Id();

  if (mode)
    *mode = entry->mode;

  return entry->id;
}

std::optional<Id> Index::workdirId(const QString &path, uint32_t *mode) const {
  Repository repo(git_index_owner(d->index));

  git_oid id;
  if (int error = git_repository_hashfile(&id, repo, path.toUtf8(),
                                          GIT_OBJECT_BLOB, nullptr))
    return (error == GIT_EUSER) ? std::nullopt : std::optional<Id>(Id());

  if (mode) {
    *mode = GIT_FILEMODE_BLOB;
    QFileInfo info(repo.workdir().filePath(path));
#ifndef Q_OS_WIN
    if (info.isExecutable())
      *mode = GIT_FILEMODE_BLOB_EXECUTABLE;
#endif
    if (info.isSymLink())
      *mode = GIT_FILEMODE_LINK;
  }

  return id;
}

} // namespace git
