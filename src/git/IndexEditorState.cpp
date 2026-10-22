// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "IndexEditorState.h"
#include "Patch.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryFile>
#include "git2/filter.h"
#include "git2/repository.h"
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
    result << Block{header->old_start - (header->old_lines ? 1 : 0), header->old_lines,
                     header->new_start - (header->new_lines ? 1 : 0), header->new_lines};
  }
  return result;
}

bool git::IndexEditorState::cleanWorking(const QString &workdir, const QString &path,
                                         const QByteArray &bytes, QByteArray &cleaned, QString &error) {
  git_repository *repo = nullptr;
  git_filter_list *filters = nullptr;
  git_buf buffer = GIT_BUF_INIT;
  const auto cleanup = qScopeGuard([&] {
    git_buf_dispose(&buffer);
    git_filter_list_free(filters);
    git_repository_free(repo);
  });
  int code = git_repository_open_ext(&repo, workdir.toUtf8(), GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr);
  if (!code) code = git_filter_list_load(&filters, repo, nullptr, path.toUtf8(), GIT_FILTER_TO_ODB, GIT_FILTER_DEFAULT);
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
      if (!s.indexExists) s.mode = QString::fromLatin1(header[0]);
      error = run(s.workdir, {"cat-file", "blob", QString::fromLatin1(header[2])}, s.head);
      if (!error.isEmpty()) return result;
    }
  }
  error = readWorking(s, s.working, s.workingExists);
  if (!error.isEmpty()) return result;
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
  error = run(s.workdir, {"hash-object", "-w", "--stdin"}, out, bytes);
  if (!error.isEmpty()) return result;
  const auto record = s.mode.toLatin1() + ' ' + out.trimmed() + '\t' + s.path.toUtf8() + '\0';
  error = run(s.workdir, {"update-index", "-z", "--index-info"}, out, record, temporaryPath);
  if (!error.isEmpty()) return result;
  for (const auto &flag : {s.assumeUnchanged ? "--assume-unchanged" : "",
                            s.skipWorktree ? "--skip-worktree" : ""}) {
    if (flag[0]) error = run(s.workdir, {"update-index", flag, "-z", "--stdin"},
                              out, s.path.toUtf8() + '\0', temporaryPath);
    if (!error.isEmpty()) return result;
  }
  QFile changed(temporaryPath);
  if (!changed.open(QIODevice::ReadOnly)) { error = changed.errorString(); return result; }
  const auto index = changed.readAll();
  if (changed.error() != QFileDevice::NoError) { error = changed.errorString(); return result; }
  QSaveFile save(s.indexPath);
  save.setDirectWriteFallback(false);
  if (!save.open(QIODevice::WriteOnly) || save.write(index) != index.size()) {
    error = save.errorString();
    return result;
  }
  error = run(s.workdir, {"ls-files", "--stage", "-v", "-z", "--", s.path},
              result.snapshot.indexRecord, {}, temporaryPath);
  if (error.isEmpty()) error = checkHead(s);
  if (!error.isEmpty()) return result;
  if (!save.commit()) { error = save.errorString(); return result; }
  auto &updated = result.snapshot;
  updated.index = bytes;
  updated.indexExists = true;
  return result;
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
  QSaveFile save(QDir(s.workdir).filePath(s.path));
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
  return result;
}
