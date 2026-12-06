// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "WorkingFileOperations.h"
#include "ApplicationOperation.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>
#include <memory>
#include <vector>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, const QString &index = {}, bool allowOne = false) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1"); env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(root);
  process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  process.write(input); process.closeWriteChannel();
  if (!process.waitForFinished(30000)) {
    process.kill(); process.waitForFinished(); return QObject::tr("The working-file operation timed out.");
  }
  out = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit &&
      (process.exitCode() == 0 || (allowOne && process.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("The working-file Git operation failed.") : error;
}
QString read(const QString &path, QByteArray &bytes, bool optional = false) {
  QFile file(path);
  if (optional && !file.exists()) { bytes.clear(); return {}; }
  if (!file.open(QIODevice::ReadOnly)) return file.errorString();
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
}
QString safePath(const QString &root, const QString &path) {
  if (path.isEmpty() || path.contains(QChar::Null) || QDir::isAbsolutePath(path) || QDir::cleanPath(path) != path ||
      path == "." || path == ".." || path.startsWith("../") || path.compare(".git", Qt::CaseInsensitive) == 0 ||
      path.startsWith(".git/", Qt::CaseInsensitive)) return QObject::tr("Choose a relative file path inside this working tree.");
  QString absolute = root;
  const auto parts = path.split('/');
  for (int i = 0; i < parts.size(); ++i) {
    absolute = QDir(absolute).filePath(parts[i]);
    const QFileInfo info(absolute);
    if (info.isSymLink()) return QObject::tr("Symbolic links and paths through symbolic links are not supported.");
    if (i + 1 < parts.size() && info.exists() && !info.isDir()) return QObject::tr("A parent path is a file rather than a directory.");
  }
  return {};
}
QString headKey(const QString &root, QByteArray &key) {
  QByteArray branch, oid;
  auto error = run(root, {"symbolic-ref", "-q", "HEAD"}, branch, {}, {}, true);
  if (error.isEmpty()) error = run(root, {"rev-parse", "--verify", "--quiet", "HEAD"}, oid, {}, {}, true);
  key = branch.trimmed() + '\0' + oid.trimmed();
  return error;
}
QString unchanged(const git::WorkingFileSnapshot &s) {
  const auto current = git::WorkingFileOperations::inspect(s.workdir, s.path);
  if (!current.ok()) return current.error;
  const auto &now = current.snapshot;
  if (now.headKey != s.headKey || now.indexPath != s.indexPath || now.indexRecord != s.indexRecord ||
      now.working != s.working || now.permissions != s.permissions || now.attributes != s.attributes)
    return QObject::tr("HEAD, this file's staging, working bytes or attributes changed. Review the file and try again.");
  return {};
}
QString targetAvailable(const git::WorkingFileSnapshot &s, const QString &target) {
  auto error = safePath(s.workdir, target);
  if (!error.isEmpty()) return error;
  if (target == s.path || QFileInfo::exists(QDir(s.workdir).filePath(target)))
    return QObject::tr("The destination already exists. Choose a different path; files are never overwritten.");
  QByteArray out;
  error = run(s.workdir, {"ls-files", "--stage", "-z", "--", target}, out);
  if (!error.isEmpty()) return error;
  if (!out.isEmpty()) return QObject::tr("The destination is already present in the index.");
  const auto head = s.headKey.mid(s.headKey.indexOf('\0') + 1);
  QString ancestor;
  const auto parts = target.split('/');
  for (int i = 0; i + 1 < parts.size(); ++i) {
    ancestor = ancestor.isEmpty() ? parts[i] : ancestor + '/' + parts[i];
    error = run(s.workdir, {"ls-files", "--stage", "-z", "--", ancestor}, out);
    if (!error.isEmpty()) return error;
    for (const auto &entry : out.split('\0'))
      if (!entry.isEmpty() && entry.mid(entry.indexOf('\t') + 1) == ancestor.toUtf8())
        return QObject::tr("A destination parent is already a file or submodule in the index.");
    if (!head.isEmpty()) {
      error = run(s.workdir, {"ls-tree", "-z", QString::fromLatin1(head), "--", ancestor}, out);
      if (!error.isEmpty()) return error;
      if (!out.isEmpty() && !out.startsWith("040000 tree "))
        return QObject::tr("A destination parent is a file or submodule in HEAD, including a staged deletion.");
    }
  }
  if (!head.isEmpty()) {
    error = run(s.workdir, {"ls-tree", "-z", QString::fromLatin1(head), "--", target}, out);
    if (error.isEmpty() && !out.isEmpty()) error = QObject::tr("The destination belongs to HEAD, including a staged deletion. Choose a new path.");
  }
  return error;
}
}

git::WorkingFileResult git::WorkingFileOperations::inspect(const QString &workdir, const QString &path) {
  WorkingFileResult result;
  auto &s = result.snapshot;
  auto &error = result.error;
  s.workdir = QFileInfo(workdir).canonicalFilePath(); s.path = path;
  if (s.workdir.isEmpty()) { error = QObject::tr("Select a working-tree repository."); return result; }
  error = safePath(s.workdir, path);
  if (!error.isEmpty()) return result;
  QByteArray out;
  error = run(s.workdir, {"rev-parse", "--show-toplevel"}, out);
  if (!error.isEmpty()) return result;
  if (QFileInfo(QString::fromUtf8(out).trimmed()).canonicalFilePath() != s.workdir) {
    error = QObject::tr("Use the working-tree root for file operations."); return result;
  }
  error = headKey(s.workdir, s.headKey);
  if (error.isEmpty()) error = run(s.workdir, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (!error.isEmpty()) return result;
  s.indexPath = QString::fromUtf8(out).trimmed();
  if (git::hasPendingApplicationOperation(QFileInfo(s.indexPath).absolutePath())) {
    error = QObject::tr("Finish or abort the pending history operation before moving or converting files."); return result;
  }
  error = run(s.workdir, {"ls-files", "--unmerged", "-z"}, out);
  if (!error.isEmpty()) return result;
  if (!out.isEmpty()) { error = QObject::tr("Resolve index conflicts before changing working files."); return result; }
  error = run(s.workdir, {"ls-files", "--stage", "-v", "-z", "--", path}, s.indexRecord);
  if (!error.isEmpty()) return result;
  if (!s.indexRecord.isEmpty()) {
    const auto records = s.indexRecord.split('\0');
    const auto fields = records.first().left(records.first().indexOf('\t')).split(' ');
    if (records.size() != 2 || fields.size() != 4 || fields[0] != "H" || fields[3] != "0" ||
        (fields[1] != "100644" && fields[1] != "100755")) {
      error = QObject::tr("Select ordinary files without conflicts, Assume Unchanged or Skip Worktree. Submodules and symbolic links are not supported."); return result;
    }
    s.tracked = true;
    error = run(s.workdir, {"ls-files", "--debug", "-z", "--", path}, out);
    if (!error.isEmpty()) return result;
    const auto metadata = QString::fromLatin1(out.mid(out.indexOf('\0') + 1));
    const auto flags = QRegularExpression("flags: ([0-9a-fA-F]+)").match(metadata).captured(1).toUInt(nullptr, 16);
    if (flags & 0x20000000u) { error = QObject::tr("Stage or unstage the intent-to-add entry before changing this file."); return result; }
  } else {
    const auto head = s.headKey.mid(s.headKey.indexOf('\0') + 1);
    if (!head.isEmpty()) {
      error = run(s.workdir, {"ls-tree", "-z", QString::fromLatin1(head), "--", path}, out);
      if (!error.isEmpty()) return result;
      if (!out.isEmpty()) { error = QObject::tr("This path is staged for deletion. Restore its index entry before changing the working file."); return result; }
    }
  }
  const QFileInfo info(QDir(s.workdir).filePath(path));
  if (!info.isFile()) { error = QObject::tr("Select an existing regular working file."); return result; }
  s.permissions = info.permissions();
  error = read(info.filePath(), s.working);
  if (error.isEmpty()) error = run(s.workdir, {"check-attr", "-z", "diff", "--", path}, s.attributes);
  if (!error.isEmpty()) return result;
  const auto attributes = s.attributes.split('\0');
  const auto diff = attributes.value(2);
  s.binaryAttribute = diff == "unset";
  if (!diff.isEmpty() && diff != "set" && diff != "unset" && diff != "unspecified") {
    error = run(s.workdir, {"config", "--bool", "--get", "diff." + QString::fromUtf8(diff) + ".binary"}, out, {}, {}, true);
    if (!error.isEmpty()) return result;
    s.attributes += out;
    s.binaryAttribute = out.trimmed() == "true";
  }
  QByteArray after;
  error = headKey(s.workdir, after);
  if (error.isEmpty() && after != s.headKey) error = QObject::tr("HEAD changed while reading this file. Try again.");
  return result;
}

git::WorkingFileResult git::WorkingFileOperations::move(const WorkingFileSnapshot &s, const QString &target) {
  WorkingFileResult result; result.snapshot = s;
  result.failedPath = s.path;
  auto &error = result.error;
  error = safePath(s.workdir, s.path);
  if (!error.isEmpty()) return result;
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    error = QObject::tr("The index is locked by another Git operation."); return result;
  }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  error = unchanged(s);
  if (error.isEmpty()) error = targetAvailable(s, target);
  if (!error.isEmpty()) return result;
  QByteArray original, next, out;
  error = read(s.indexPath, original, true);
  if (!error.isEmpty()) return result;
  std::unique_ptr<AtomicSaveFile> save;
  if (s.tracked) {
    QTemporaryFile alternate(QFileInfo(s.indexPath).dir().filePath("git-manager-move-index-XXXXXX"));
    if (!alternate.open() || alternate.write(original) != original.size()) { error = alternate.errorString(); return result; }
    const auto temporary = alternate.fileName(); alternate.close();
    const auto cleanup = qScopeGuard([&] { QFile::remove(temporary + ".lock"); });
    error = run(s.workdir, {"update-index", "--force-remove", "-z", "--stdin"}, out, s.path.toUtf8() + '\0', temporary);
    const auto fields = s.indexRecord.left(s.indexRecord.indexOf('\t')).split(' ');
    const auto record = fields[1] + ' ' + fields[2] + " 0\t" + target.toUtf8() + '\0';
    if (error.isEmpty()) error = run(s.workdir, {"update-index", "-z", "--index-info"}, out, record, temporary);
    if (error.isEmpty()) error = read(temporary, next);
    if (!error.isEmpty()) return result;
    save = std::make_unique<AtomicSaveFile>(s.indexPath);
    save->setDirectWriteFallback(false);
    if (!save->open(QIODevice::WriteOnly) || save->write(next) != next.size()) { error = save->errorString(); return result; }
  }
  QStringList madeDirectories;
  const auto cleanupDirectories = qScopeGuard([&] {
    for (auto it = madeDirectories.crbegin(); it != madeDirectories.crend(); ++it) QDir().rmdir(*it);
  });
  QString directory = s.workdir;
  const auto parts = target.split('/');
  for (int i = 0; i + 1 < parts.size(); ++i) {
    directory = QDir(directory).filePath(parts[i]);
    if (!QFileInfo::exists(directory)) {
      if (!QDir().mkdir(directory)) { error = QObject::tr("Could not create the destination directory."); return result; }
      madeDirectories << directory;
    }
  }
  error = unchanged(s);
  if (error.isEmpty()) error = targetAvailable(s, target);
  QByteArray actual;
  if (error.isEmpty()) error = read(s.indexPath, actual, true);
  if (error.isEmpty() && actual != original) error = QObject::tr("The index changed during the move. Try again.");
  if (!error.isEmpty()) return result;
  const auto sourcePath = QDir(s.workdir).filePath(s.path), targetPath = QDir(s.workdir).filePath(target);
  if (!QFile::rename(sourcePath, targetPath)) { error = QObject::tr("Could not move the file. The destination was not overwritten."); return result; }
  result.changedPaths = {s.path, target};
  if (save) {
    QByteArray head, actualIndex;
    error = headKey(s.workdir, head);
    if (error.isEmpty()) error = read(s.indexPath, actualIndex, true);
    if (error.isEmpty() && (head != s.headKey || actualIndex != original))
      error = QObject::tr("HEAD or the index changed before the move could be staged.");
    if (error.isEmpty() && !save->commit()) error = save->errorString();
  }
  if (!error.isEmpty()) {
    QByteArray moved;
    if (read(targetPath, moved).isEmpty() && moved == s.working && !QFileInfo::exists(sourcePath) && QFile::rename(targetPath, sourcePath))
      result.changedPaths.clear();
    else result.recoveryPath = target;
  }
  if (error.isEmpty()) result.failedPath.clear();
  return result;
}

bool git::WorkingFileOperations::convertedLineEndings(const WorkingFileSnapshot &s, LineEnding ending,
                                                       QByteArray &converted, QString &error) {
  error.clear(); converted.clear();
  if (s.binaryAttribute) { error = QObject::tr("Git attributes mark '%1' as binary.").arg(s.path); return false; }
  const auto &bytes = s.working;
  int unit = 1, offset = 0; bool little = true;
  if (bytes.startsWith(QByteArray::fromHex("fffe0000"))) { unit = 4; offset = 4; }
  else if (bytes.startsWith(QByteArray::fromHex("0000feff"))) { unit = 4; offset = 4; little = false; }
  else if (bytes.startsWith(QByteArray::fromHex("fffe"))) { unit = 2; offset = 2; }
  else if (bytes.startsWith(QByteArray::fromHex("feff"))) { unit = 2; offset = 2; little = false; }
  if ((bytes.size() - offset) % unit) { error = QObject::tr("The file has an incomplete encoded character."); return false; }
  auto value = [&](qsizetype position) {
    quint32 result = 0;
    for (int i = 0; i < unit; ++i) result |= quint32(uchar(bytes[position + i])) << (8 * (little ? i : unit - i - 1));
    return result;
  };
  auto append = [&](quint32 character) {
    for (int i = 0; i < unit; ++i) converted.append(char((character >> (8 * (little ? i : unit - i - 1))) & 0xff));
  };
  converted = bytes.left(offset);
  bool highSurrogate = false;
  for (qsizetype i = offset; i < bytes.size(); i += unit) {
    const auto character = value(i);
    const bool high = character >= 0xd800 && character <= 0xdbff, low = character >= 0xdc00 && character <= 0xdfff;
    if (!character || (unit == 4 && (character > 0x10ffff || high || low)) ||
        (unit == 2 && (highSurrogate ? !low : low))) {
      error = QObject::tr("'%1' is binary or has invalid encoded text.").arg(s.path); return false;
    }
    highSurrogate = unit == 2 && high;
    if (character == '\r' || character == '\n') {
      if (ending == CRLF) append('\r');
      append('\n');
      if (character == '\r' && i + unit < bytes.size() && value(i + unit) == '\n') i += unit;
    } else converted.append(bytes.constData() + i, unit);
  }
  if (highSurrogate) { error = QObject::tr("The file ends with an incomplete encoded character."); return false; }
  return true;
}

git::WorkingFileResult git::WorkingFileOperations::fixLineEndings(const QList<WorkingFileSnapshot> &snapshots, LineEnding ending) {
  WorkingFileResult result;
  if (snapshots.isEmpty()) { result.error = QObject::tr("Select text files to convert."); return result; }
  result.snapshot = snapshots.first();
  auto &error = result.error;
  const auto &first = snapshots.first();
  QFile lock(first.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { error = QObject::tr("The index is locked by another Git operation."); return result; }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  std::vector<std::unique_ptr<AtomicSaveFile>> writes;
  QByteArray originalIndex;
  error = read(first.indexPath, originalIndex, true);
  if (!error.isEmpty()) return result;
  for (const auto &s : snapshots) {
    result.failedPath = s.path;
    if (s.workdir != first.workdir || s.indexPath != first.indexPath) { error = QObject::tr("Select files from one working tree."); return result; }
    error = unchanged(s);
    QByteArray converted;
    if (!error.isEmpty() || !convertedLineEndings(s, ending, converted, error)) return result;
    if (converted == s.working) { writes.push_back(nullptr); continue; }
    auto file = std::make_unique<AtomicSaveFile>(QDir(s.workdir).filePath(s.path));
    file->setDirectWriteFallback(false);
    if (!file->open(QIODevice::WriteOnly) || !file->setPermissions(s.permissions) || file->write(converted) != converted.size()) {
      error = file->errorString(); return result;
    }
    writes.push_back(std::move(file));
  }
  for (qsizetype i = 0; i < snapshots.size(); ++i) {
    result.failedPath = snapshots[i].path;
    if (!writes[size_t(i)]) continue;
    error = unchanged(snapshots[i]);
    QByteArray actualIndex;
    if (error.isEmpty()) error = read(first.indexPath, actualIndex, true);
    if (error.isEmpty() && actualIndex != originalIndex) error = QObject::tr("The index changed. Remaining files were not converted.");
    if (!error.isEmpty()) return result;
    if (!writes[size_t(i)]->commit()) { error = writes[size_t(i)]->errorString(); return result; }
    result.changedPaths << snapshots[i].path;
  }
  result.failedPath.clear();
  return result;
}
