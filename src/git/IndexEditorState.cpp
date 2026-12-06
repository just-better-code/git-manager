// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "IndexEditorState.h"
#include "Patch.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>
#include "git2/filter.h"
#include "git2/index.h"
#include "git2/repository.h"
#include "git2/sys/repository.h"
#include "git2/sys/errors.h"
#include "git2/errors.h"

namespace {
QString run(const QString &workdir, const QStringList &args, QByteArray &out,
             const QByteArray &input = {}, const QString &alternateIndex = {},
             bool allowOne = false) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto &key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"})
    env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1");
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!alternateIndex.isEmpty()) env.insert("GIT_INDEX_FILE", alternateIndex);
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(workdir);
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill();
    process.waitForFinished();
    return QObject::tr("Index Editor Git operation timed out.");
  }
  out = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit &&
      (process.exitCode() == 0 || (allowOne && process.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Index Editor Git operation failed.") : error;
}
QString headKey(const QString &workdir, QByteArray &key) {
  QByteArray branch, commit;
  auto error = run(workdir, {"symbolic-ref", "-q", "HEAD"}, branch, {}, {}, true);
  if (!error.isEmpty()) return error;
  error = run(workdir, {"rev-parse", "--verify", "--quiet", "HEAD"}, commit, {}, {}, true);
  key = branch.trimmed() + '\0' + commit.trimmed();
  return error;
}
QString indexRecord(const git::IndexEditorSnapshot &snapshot, QByteArray &record) {
  return run(snapshot.workdir, {"ls-files", "--stage", "-v", "-z", "--", snapshot.path}, record);
}
QString validatePath(const git::IndexEditorSnapshot &snapshot) {
  const auto &path = snapshot.path;
  if (snapshot.workdir.isEmpty() || path.isEmpty() || path.contains(QChar::Null) || QDir::isAbsolutePath(path) ||
      QDir::cleanPath(path) != path || path == ".." || path.startsWith("../"))
    return QObject::tr("Select a file inside this repository.");
  auto current = snapshot.workdir;
  for (const auto &part : path.split('/')) {
    current = QDir(current).filePath(part);
    if (QFileInfo(current).isSymLink()) return QObject::tr("Index Editor does not edit symbolic links.");
  }
  return {};
}
QString readWorking(const git::IndexEditorSnapshot &snapshot, QByteArray &bytes, bool &exists) {
  const auto error = validatePath(snapshot);
  if (!error.isEmpty()) return error;
  QFile file(QDir(snapshot.workdir).filePath(snapshot.path));
  const QFileInfo info(file);
  exists = info.exists();
  bytes.clear();
  if (!exists) return {};
  if (!info.isFile()) return QObject::tr("Select a regular file for Index Editor.");
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString checkHead(const git::IndexEditorSnapshot &snapshot) {
  QByteArray current;
  auto error = headKey(snapshot.workdir, current);
  if (error.isEmpty() && current != snapshot.headKey)
    error = QObject::tr("HEAD changed outside Index Editor. Reload before saving; your draft is still open.");
  return error;
}
QString checkIndex(const git::IndexEditorSnapshot &snapshot) {
  QByteArray record;
  auto error = indexRecord(snapshot, record);
  if (error.isEmpty() && record != snapshot.indexRecord)
    error = QObject::tr("This file's index entry changed outside Index Editor. Reload before saving; your draft is still open.");
  return error;
}
QString checkWorking(const git::IndexEditorSnapshot &snapshot) {
  QByteArray bytes;
  bool exists = false;
  auto error = readWorking(snapshot, bytes, exists);
  if (error.isEmpty() && (bytes != snapshot.working || exists != snapshot.workingExists))
    error = QObject::tr("The working file changed. Refresh the comparison before staging this block.");
  QByteArray cleaned;
  if (error.isEmpty() && exists && !git::IndexEditorState::cleanWorking(snapshot.workdir, snapshot.path, bytes, cleaned, error))
    return error;
  if (error.isEmpty() && cleaned != snapshot.workingClean)
    error = QObject::tr("This file's Git clean filters changed. Refresh the comparison before staging this block.");
  return error;
}
QString checkTextDiff(const git::IndexEditorSnapshot &snapshot) {
  QByteArray out;
  auto error = run(snapshot.workdir, {"check-attr", "-z", "diff", "--", snapshot.path}, out);
  if (!error.isEmpty()) return error;
  const auto fields = out.split('\0');
  if (fields.size() != 4 || fields[1] != "diff")
    return QObject::tr("Unable to read this file's Git diff attributes.");
  const auto driver = fields[2];
  bool binary = driver == "unset";
  if (!binary && driver != "set" && driver != "unspecified") {
    error = run(snapshot.workdir, {"config", "--bool", "--get",
        "diff." + QString::fromUtf8(driver) + ".binary"}, out, {}, {}, true);
    if (!error.isEmpty()) return error;
    binary = out.trimmed() == "true";
  }
  return binary ? QObject::tr("Partial staging is unavailable for files Git marks as binary.") : QString();
}
QList<QByteArray> lines(const QByteArray &bytes) {
  QList<QByteArray> result;
  int start = 0;
  while (start < bytes.size()) {
    const int end = bytes.indexOf('\n', start);
    const int size = end < 0 ? bytes.size() - start : end + 1 - start;
    result << bytes.mid(start, size);
    start += size;
  }
  return result;
}
}

QList<git::IndexEditorState::Block> git::IndexEditorState::blocks(const QByteArray &index,
                                                                 const QByteArray &source) {
  const auto patch = Patch::fromBuffers(index, source);
  QList<Block> result;
  if (!patch.isValid() || patch.isBinary()) return result;
  for (int h = 0; h < patch.count(); ++h) {
    const auto header = patch.header_struct(h);
    int oldRow = header->old_start - (header->old_lines ? 1 : 0);
    int newRow = header->new_start - (header->new_lines ? 1 : 0);
    Block block{-1, 0, -1, 0};
    const auto flush = [&] {
      if (block.indexStart >= 0) result << block;
      block = {-1, 0, -1, 0};
    };
    for (int line = 0; line < patch.lineCount(h); ++line) {
      const auto origin = patch.lineOrigin(h, line);
      if (origin == '+' || origin == '-') {
        if (block.indexStart < 0) block = {oldRow, 0, newRow, 0};
        if (origin == '-') { ++oldRow; ++block.indexCount; }
        else { ++newRow; ++block.sourceCount; }
      } else if (origin == ' ') {
        flush();
        ++oldRow;
        ++newRow;
      }
    }
    flush();
  }
  return result;
}

bool git::IndexEditorState::cleanWorking(const QString &workdir, const QString &path,
                                         const QByteArray &bytes, QByteArray &cleaned, QString &error) {
  git_repository *repo = nullptr;
  git_filter_list *filters = nullptr;
  git_index *expandedIndex = nullptr;
  QTemporaryFile expanded;
  git_buf buffer = GIT_BUF_INIT;
  const auto cleanup = qScopeGuard([&] {
    git_buf_dispose(&buffer);
    git_filter_list_free(filters);
    git_index_free(expandedIndex);
    git_repository_free(repo);
    if (!expanded.fileName().isEmpty()) QFile::remove(expanded.fileName() + ".lock");
  });
  int code = git_repository_open_ext(&repo, workdir.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr);
  if (!code) code = git_filter_list_load(&filters, repo, nullptr, path.toUtf8(), GIT_FILTER_TO_ODB, GIT_FILTER_DEFAULT);
  const auto detail = code ? git_error_last() : nullptr;
  if (detail && detail->klass == GIT_ERROR_INDEX &&
      QByteArray(detail->message).contains("unsupported mandatory extension: 'link'")) {
    // libgit2's attribute lookup reads the index even when attributes are in
    // the worktree. Expand only a private copy for repositories using Git's
    // split-index extension; leave the real index and shared index untouched.
    QByteArray out;
    error = run(workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
    if (!error.isEmpty()) return false;
    QFile original(QString::fromUtf8(out).trimmed());
    if (!original.open(QIODevice::ReadOnly)) { error = original.errorString(); return false; }
    const auto indexBytes = original.readAll();
    if (original.error() != QFileDevice::NoError) { error = original.errorString(); return false; }
    expanded.setFileTemplate(QFileInfo(original).dir().filePath("git-manager-clean-index-XXXXXX"));
    if (!expanded.open() || expanded.write(indexBytes) != indexBytes.size()) {
      error = expanded.errorString();
      return false;
    }
    const auto alternate = expanded.fileName();
    expanded.close();
    error = run(workdir, {"update-index", "--no-split-index"}, out, {}, alternate);
    if (!error.isEmpty()) return false;
    git_filter_list_free(filters);
    filters = nullptr;
    git_error_clear();
    code = git_index_open(&expandedIndex, alternate.toUtf8());
    if (!code) code = git_repository_set_index(repo, expandedIndex);
    if (!code) code = git_filter_list_load(&filters, repo, nullptr, path.toUtf8(), GIT_FILTER_TO_ODB, GIT_FILTER_DEFAULT);
  }
  if (!code && filters) code = git_filter_list_apply_to_buffer(&buffer, filters, bytes.constData(), bytes.size());
  if (code) {
    const auto detail = git_error_last();
    error = detail ? QString::fromUtf8(detail->message) : QObject::tr("Unable to apply this file's Git clean filters.");
    return false;
  }
  cleaned = filters ? QByteArray(buffer.ptr, buffer.size) : bytes;
  error.clear();
  return true;
}

QByteArray git::IndexEditorState::takeBlock(const QByteArray &index, const QByteArray &source,
                                           const Block &block) {
  auto old = lines(index);
  const auto next = lines(source);
  if (block.indexStart < 0 || block.indexCount < 0 || block.sourceStart < 0 || block.sourceCount < 0 ||
      block.indexStart + block.indexCount > old.size() || block.sourceStart + block.sourceCount > next.size()) return index;
  QByteArray result;
  for (int i = 0; i < block.indexStart; ++i) result += old[i];
  for (int i = block.sourceStart; i < block.sourceStart + block.sourceCount; ++i) result += next[i];
  for (int i = block.indexStart + block.indexCount; i < old.size(); ++i) result += old[i];
  return result;
}

QByteArray git::IndexEditorState::takeLines(const QByteArray &index, const QByteArray &source,
                                           int first, int count) {
  if (first < 0 || count <= 0) return index;
  auto result = index;
  const auto differences = blocks(index, source);
  // Work backwards so the old-side positions remain valid after replacement.
  for (auto it = differences.crbegin(); it != differences.crend(); ++it) {
    const int begin = qMax(first, it->sourceStart);
    const int end = qMin(first + count, it->sourceStart + it->sourceCount);
    if (begin >= end) continue;
    auto part = *it;
    const int offset = begin - it->sourceStart;
    part.indexStart += qMin(offset, it->indexCount);
    part.indexCount = begin == it->sourceStart && end == it->sourceStart + it->sourceCount
        ? it->indexCount : qMin(end - begin, qMax(0, it->indexCount - offset));
    part.sourceStart = begin;
    part.sourceCount = end - begin;
    result = takeBlock(result, source, part);
  }
  return result;
}

git::IndexEditorResult git::IndexEditorState::load(const QString &workdir, const QString &path) {
  IndexEditorResult result;
  auto &s = result.snapshot;
  s.workdir = QFileInfo(workdir).canonicalFilePath();
  s.path = path;
  auto &error = result.error;
  error = validatePath(s);
  if (!error.isEmpty()) return result;
  QByteArray out;
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--show-toplevel"}, out);
  if (!error.isEmpty()) return result;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) {
    error = QObject::tr("Index Editor needs the repository's working-tree root.");
    return result;
  }
  error = headKey(s.workdir, s.headKey);
  if (!error.isEmpty()) return result;
  error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return result;
  s.indexPath = QString::fromUtf8(out).trimmed();
  error = indexRecord(s, s.indexRecord);
  if (!error.isEmpty()) return result;
  if (!s.indexRecord.isEmpty()) {
    const auto records = s.indexRecord.split('\0');
    const auto header = records.first().left(records.first().indexOf('\t')).split(' ');
    if (records.size() != 2 || header.size() != 4 || header[0].size() != 1 || header.last() != "0") {
      error = QObject::tr("Resolve this file's index conflicts before using Index Editor.");
      return result;
    }
    s.mode = QString::fromLatin1(header[1]);
    if (s.mode != "100644" && s.mode != "100755") {
      error = QObject::tr("Index Editor edits text files, not submodules or symbolic links.");
      return result;
    }
    s.indexExists = true;
    const char tag = header[0].at(0);
    s.assumeUnchanged = tag >= 'a' && tag <= 'z';
    s.skipWorktree = tag == 'S' || tag == 's';
    error = run(s.workdir, {"cat-file", "blob", QString::fromLatin1(header[2])}, s.index);
    if (!error.isEmpty()) return result;
  }
  const auto head = s.headKey.mid(s.headKey.indexOf('\0') + 1);
  if (!head.isEmpty()) {
    error = run(s.workdir, {"ls-tree", "-z", QString::fromLatin1(head), "--", path}, out);
    if (!error.isEmpty()) return result;
    if (!out.isEmpty()) {
      const auto header = out.left(out.indexOf('\t')).split(' ');
      if (header.size() != 3 || header[1] != "blob" ||
          (header[0] != "100644" && header[0] != "100755")) {
        error = QObject::tr("Index Editor edits regular text files.");
        return result;
      }
      s.headExists = true;
      s.headMode = QString::fromLatin1(header[0]);
      if (!s.indexExists) s.mode = s.headMode;
      error = run(s.workdir, {"cat-file", "blob", QString::fromLatin1(header[2])}, s.head);
      if (!error.isEmpty()) return result;
    }
  }
  error = readWorking(s, s.working, s.workingExists);
  if (!error.isEmpty()) return result;
  if (s.workingExists) cleanWorking(s.workdir, s.path, s.working, s.workingClean, s.workingCleanError);
  if (!s.headExists && !s.indexExists && !s.workingExists) {
    error = QObject::tr("This file no longer exists in HEAD, the index or the working tree.");
    return result;
  }
  if (!s.headExists && !s.indexExists && QFileInfo(QDir(s.workdir).filePath(path)).isExecutable())
    s.mode = "100755";
  error = checkHead(s);
  if (error.isEmpty()) error = checkIndex(s);
  return result;
}

git::IndexEditorResult git::IndexEditorState::saveIndex(const IndexEditorSnapshot &s,
                                                       const QByteArray &bytes) {
  return saveIndexEntry(s, bytes, true, false);
}

git::IndexEditorResult git::IndexEditorState::saveSelection(const IndexEditorSnapshot &s,
    const QByteArray &reviewedSelection, const QByteArray &selected, bool stage) {
  IndexEditorResult result{s, {}};
  blockPatch(s, stage ? StageBlock : UnstageBlock, &result.error);
  if (!result.ok()) return result;
  QByteArray bytes = selected;
  if (reviewedSelection != s.index) {
    // A HEAD/Working display cannot represent staged-only changes that Working
    // has undone. Apply only the user's selection delta to the reviewed Index.
    // Refuse overlaps instead of replacing those hidden staged bytes.
    QTemporaryFile ours, base, theirs;
    if (!ours.open() || !base.open() || !theirs.open() ||
        ours.write(s.index) != s.index.size() || base.write(reviewedSelection) != reviewedSelection.size() ||
        theirs.write(selected) != selected.size() || !ours.flush() || !base.flush() || !theirs.flush()) {
      result.error = QObject::tr("Unable to prepare the selected changes."); return result;
    }
    result.error = run(s.workdir, {"merge-file", "-p", ours.fileName(), base.fileName(), theirs.fileName()}, bytes);
    if (!result.ok()) {
      result.error = QObject::tr("The selected changes overlap staging that is not represented in this comparison. Refresh or use Index Editor to review both versions.");
      return result;
    }
  }
  const bool sourceExists = stage ? s.workingExists : s.headExists;
  return saveIndexEntry(s, bytes, sourceExists || !bytes.isEmpty(), stage);
}

git::IndexEditorResult git::IndexEditorState::removeIndex(const IndexEditorSnapshot &s) {
  return saveIndexEntry(s, {}, false, false);
}

git::IndexEditorResult git::IndexEditorState::saveIndexEntry(const IndexEditorSnapshot &s,
                                                            const QByteArray &bytes, bool entryExists,
                                                            bool guardWorking) {
  IndexEditorResult result{s, validatePath(s)};
  auto &error = result.error;
  if (!error.isEmpty()) return result;
  // Cooperate with Git's normal index transaction. Mutate a private copy while
  // holding index.lock; a failed operation never changes the real index.
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    error = QObject::tr("The index is locked by another operation. Try again when it finishes.");
    return result;
  }
  const auto unlock = qScopeGuard([&lock] { lock.close(); lock.remove(); });
  error = checkHead(s);
  if (error.isEmpty()) error = checkIndex(s);
  if (error.isEmpty() && guardWorking) error = checkWorking(s);
  if (!error.isEmpty()) return result;
  QTemporaryFile alternate(QFileInfo(s.indexPath).dir().filePath("git-manager-index-XXXXXX"));
  if (!alternate.open()) { error = alternate.errorString(); return result; }
  QFile original(s.indexPath);
  const bool exists = original.exists();
  if (exists) {
    if (!original.open(QIODevice::ReadOnly)) { error = original.errorString(); return result; }
    const auto index = original.readAll();
    if (original.error() != QFileDevice::NoError || alternate.write(index) != index.size()) {
      error = QObject::tr("Unable to copy the index for editing.");
      return result;
    }
  }
  const auto temporaryPath = alternate.fileName();
  alternate.close();
  QByteArray out;
  if (!exists) {
    QFile::remove(temporaryPath);
    error = run(s.workdir, {"read-tree", "--empty"}, out, {}, temporaryPath);
    if (!error.isEmpty()) return result;
  }
  error = run(s.workdir, {"update-index", "--no-split-index"}, out, {}, temporaryPath);
  if (!error.isEmpty()) return result;
  if (entryExists) {
    error = run(s.workdir, {"hash-object", "-w", "--stdin"}, out, bytes);
    if (!error.isEmpty()) return result;
    const auto record = s.mode.toLatin1() + ' ' + out.trimmed() + '\t' + s.path.toUtf8() + '\0';
    error = run(s.workdir, {"update-index", "-z", "--index-info"}, out, record, temporaryPath);
  } else {
    error = run(s.workdir, {"update-index", "--force-remove", "-z", "--stdin"},
                out, s.path.toUtf8() + '\0', temporaryPath);
  }
  if (!error.isEmpty()) return result;
  for (const auto &flag : {s.assumeUnchanged ? "--assume-unchanged" : "",
                            s.skipWorktree ? "--skip-worktree" : ""}) {
    if (entryExists && flag[0]) error = run(s.workdir, {"update-index", flag, "-z", "--stdin"},
                              out, s.path.toUtf8() + '\0', temporaryPath);
    if (!error.isEmpty()) return result;
  }
  QFile changed(temporaryPath);
  if (!changed.open(QIODevice::ReadOnly)) { error = changed.errorString(); return result; }
  const auto index = changed.readAll();
  if (changed.error() != QFileDevice::NoError) { error = changed.errorString(); return result; }
  AtomicSaveFile save(s.indexPath);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(index) != index.size()) {
    error = save.errorString();
    return result;
  }
  error = run(s.workdir, {"ls-files", "--stage", "-v", "-z", "--", s.path},
              result.snapshot.indexRecord, {}, temporaryPath);
  if (error.isEmpty()) error = checkHead(s);
  if (error.isEmpty() && guardWorking) error = checkWorking(s);
  if (!error.isEmpty()) return result;
  if (!save.commit()) { error = save.errorString(); return result; }
  auto &updated = result.snapshot;
  updated.index = entryExists ? bytes : QByteArray();
  updated.indexExists = entryExists;
  if (!entryExists) {
    updated.assumeUnchanged = updated.skipWorktree = false;
    updated.mode = s.headExists ? s.headMode
        : QFileInfo(QDir(s.workdir).filePath(s.path)).isExecutable() ? "100755" : "100644";
  }
  return result;
}

git::Patch git::IndexEditorState::blockPatch(const IndexEditorSnapshot &s, BlockAction action,
                                            QString *error) {
  if (error) error->clear();
  QString failure = validatePath(s);
  if (failure.isEmpty()) failure = checkTextDiff(s);
  QByteArray before = action == StageBlock ? s.index : s.head;
  QByteArray after = s.index;
  if (failure.isEmpty() && action == StageBlock) {
    failure = s.workingCleanError;
    after = s.workingClean;
  }
  if (failure.isEmpty() && (before.contains('\0') || after.contains('\0')))
    failure = QObject::tr("Partial staging is available for text files only.");
  Patch patch;
  if (failure.isEmpty()) {
    patch = Patch::fromBuffers(before, after, s.path, s.path, -1, false);
    if (!patch.isValid() || patch.isBinary())
      failure = QObject::tr("Unable to create a text comparison for partial staging.");
  }
  if (!failure.isEmpty()) {
    if (error) *error = failure;
    return {};
  }
  return patch;
}

git::IndexEditorResult git::IndexEditorState::applyBlock(const IndexEditorSnapshot &s,
                                                        BlockAction action, int block) {
  IndexEditorResult result{s, {}};
  blockPatch(s, action, &result.error);
  if (!result.ok()) return result;
  const QByteArray source = action == StageBlock ? s.workingClean : s.head;
  const auto changes = action == StageBlock ? blocks(s.index, source) : blocks(s.head, s.index);
  if (block < 0 || block >= changes.size()) {
    result.error = QObject::tr("This change block no longer exists. Refresh the comparison.");
    return result;
  }
  auto change = changes[block];
  if (action == UnstageBlock)
    change = {change.sourceStart, change.sourceCount, change.indexStart, change.indexCount};
  const auto bytes = takeBlock(s.index, source, change);
  const bool sourceExists = action == StageBlock ? s.workingExists : s.headExists;
  const bool exists = sourceExists || !bytes.isEmpty();
  return saveIndexEntry(s, bytes, exists, action == StageBlock);
}

git::IndexEditorResult git::IndexEditorState::saveWorking(const IndexEditorSnapshot &s,
                                                         const QByteArray &bytes) {
  IndexEditorResult result{s, checkHead(s)};
  auto &error = result.error;
  if (!error.isEmpty()) return result;
  QByteArray current;
  bool exists = false;
  error = readWorking(s, current, exists);
  if (!error.isEmpty()) return result;
  if (current != s.working || exists != s.workingExists) {
    error = QObject::tr("The working file changed outside Index Editor. Reload before saving; your draft is still open.");
    return result;
  }
  AtomicSaveFile save(QDir(s.workdir).filePath(s.path));
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(bytes) != bytes.size()) {
    error = save.errorString();
    return result;
  }
  error = checkHead(s);
  if (error.isEmpty()) error = readWorking(s, current, exists);
  if (!error.isEmpty()) return result;
  if (current != s.working || exists != s.workingExists) {
    error = QObject::tr("The working file changed while saving. Your draft is still open.");
    return result;
  }
  if (!save.commit()) { error = save.errorString(); return result; }
  result.snapshot.working = bytes;
  result.snapshot.workingExists = true;
  cleanWorking(s.workdir, s.path, bytes, result.snapshot.workingClean, result.snapshot.workingCleanError);
  return result;
}
