// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "HistoricalChanges.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include "util/AtomicSaveFile.h"
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QUuid>
#ifdef Q_OS_UNIX
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
const QString markerName = QStringLiteral("git-manager-historical-changes.json");
QProcessEnvironment environment(const QString &index = {}) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_LITERAL_PATHSPECS", "1"); env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!index.isEmpty()) env.insert("GIT_INDEX_FILE", index);
  return env;
}
QString run(const QString &root, const QStringList &args, QByteArray &out,
            const QByteArray &input = {}, const QString &index = {}, bool allowOne = false, int *exit = nullptr) {
  QProcess p; p.setWorkingDirectory(root); p.setProcessEnvironment(environment(index)); p.start("git", args);
  if (!p.waitForStarted(10000)) return p.errorString();
  p.write(input); p.closeWriteChannel();
  if (!p.waitForFinished(30000)) {
    p.kill(); p.waitForFinished(); return QObject::tr("Applying historical changes timed out. Inspect recovery before retrying.");
  }
  out = p.readAllStandardOutput();
  if (exit) *exit = p.exitCode();
  if (p.exitStatus() == QProcess::NormalExit && (p.exitCode() == 0 || (allowOne && p.exitCode() == 1))) return {};
  const auto error = QString::fromUtf8(p.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("The historical-changes Git operation failed.") : error;
}
QString read(const QString &path, QByteArray &bytes) {
  QFile f(path); if (!f.open(QIODevice::ReadOnly)) return f.errorString();
  bytes = f.readAll(); return f.error() == QFileDevice::NoError ? QString() : f.errorString();
}
QString gitdir(const QString &root, QString &dir) {
  QByteArray out; auto error = run(root, {"rev-parse", "--absolute-git-dir"}, out);
  if (error.isEmpty()) dir = QString::fromUtf8(out).trimmed();
  return error;
}
QString head(const QString &root, QByteArray &key, QString *branch = nullptr, QString *oid = nullptr) {
  QByteArray name, id;
  auto error = run(root, {"symbolic-ref", "-q", "HEAD"}, name, {}, {}, true);
  if (error.isEmpty()) error = run(root, {"rev-parse", "--verify", "HEAD^{commit}"}, id);
  key = name.trimmed() + '\0' + id.trimmed();
  if (branch) *branch = QString::fromUtf8(name).trimmed();
  if (oid) *oid = QString::fromLatin1(id).trimmed();
  return error;
}
bool validPath(const QString &path) {
  return !path.isEmpty() && !path.contains(QChar::Null) && !QDir::isAbsolutePath(path) &&
      QDir::cleanPath(path) == path && path != "." && path != ".." && !path.startsWith("../") &&
      path.compare(".git", Qt::CaseInsensitive) != 0 && !path.startsWith(".git/", Qt::CaseInsensitive);
}
QString parentsSafe(const QString &root, const QString &path) {
  if (!validPath(path)) return QObject::tr("Select literal paths inside the repository.");
  auto parent = root; const auto parts = path.split('/');
  for (int i = 0; i + 1 < parts.size(); ++i) {
    parent = QDir(parent).filePath(parts[i]); const QFileInfo info(parent);
    if (info.isSymLink() || (info.exists() && !info.isDir()))
      return QObject::tr("A selected path has a symbolic-link or non-directory parent: %1").arg(path);
    if (QFileInfo::exists(QDir(parent).filePath(".git")))
      return QObject::tr("Apply changes inside the nested repository separately: %1").arg(path);
  }
  return {};
}
QString capture(const QString &root, const QString &path, git::HistoricalPathState &state, bool conflicts = false) {
  state.path = path;
  auto error = parentsSafe(root, path); if (!error.isEmpty()) return error;
  error = run(root, {"ls-files", "--stage", "-v", "-z", "--", path}, state.indexRecords);
  if (!error.isEmpty()) return error;
  for (const auto &record : state.indexRecords.split('\0')) {
    if (record.isEmpty()) continue;
    const auto tab = record.indexOf('\t'); const auto fields = record.left(tab).split(' ');
    if (tab < 0 || fields.size() != 4 || record.mid(tab + 1) != path.toUtf8() ||
        (fields[0] != "H" && !(conflicts && fields[0] == "M")) ||
        (fields[1] != "100644" && fields[1] != "100755" && fields[1] != "120000") ||
        (!conflicts && fields[3] != "0"))
      return QObject::tr("Selected paths must be ordinary files or links without submodules, index flags or unresolved conflicts: %1").arg(path);
  }
  const auto absolute = QDir(root).filePath(path);
#ifdef Q_OS_UNIX
  const auto native = QFile::encodeName(absolute); struct stat st;
  if (::lstat(native.constData(), &st)) return errno == ENOENT ? QString() : QString::fromLocal8Bit(std::strerror(errno));
  state.exists = true; state.mode = st.st_mode & 07777; state.symbolicLink = S_ISLNK(st.st_mode);
  if (state.symbolicLink) {
    QByteArray target(qMax<qint64>(256, st.st_size + 1), Qt::Uninitialized);
    while (true) {
      const auto n = ::readlink(native.constData(), target.data(), size_t(target.size()));
      if (n < 0) return QString::fromLocal8Bit(std::strerror(errno));
      if (n < target.size()) { target.resize(n); state.bytes = target; return {}; }
      target.resize(target.size() * 2);
    }
  }
  if (!S_ISREG(st.st_mode)) return QObject::tr("A selected file collides with a directory or special file: %1").arg(path);
  const int fd = ::open(native.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return QString::fromLocal8Bit(std::strerror(errno));
  struct stat opened;
  if (::fstat(fd, &opened) || !S_ISREG(opened.st_mode)) {
    ::close(fd); return QObject::tr("A selected working file changed type. Review again.");
  }
  QFile file;
  if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) { ::close(fd); return file.errorString(); }
  state.mode = opened.st_mode & 07777; state.bytes = file.readAll();
  return file.error() == QFileDevice::NoError ? QString() : file.errorString();
#else
  const QFileInfo info(absolute);
  if (info.isSymLink()) return QObject::tr("Native symbolic-link recovery is unavailable on this platform.");
  state.exists = info.exists();
  if (!state.exists) return {};
  if (!info.isFile()) return QObject::tr("Select files rather than directories or submodules.");
  state.mode = quint32(info.permissions()); return read(absolute, state.bytes);
#endif
}
QString captureAll(const QString &root, const QStringList &paths, QList<git::HistoricalPathState> &files, bool conflicts = false) {
  for (const auto &path : paths) {
    git::HistoricalPathState file; auto error = capture(root, path, file, conflicts);
    if (!error.isEmpty()) return error;
    files << file;
  }
  return {};
}
QString idle(const QString &root, const QString &dir, bool own = false) {
  for (const auto marker : {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer",
      "BISECT_START", "git-manager-native-replay.json", "git-manager-subtree-pending.json", "git-manager/pull-stash.json", "git-manager/reword-changes.json"})
    if (QFileInfo::exists(QDir(dir).filePath(marker)))
      return QObject::tr("Finish or abort the pending Git operation before applying historical file changes.");
  const QFileInfo ownMarker(QDir(dir).filePath(markerName));
  if (!own && (ownMarker.exists() || ownMarker.isSymLink()))
    return QObject::tr("A historical file-change operation needs recovery. Open its recovery dialog first.");
  QByteArray out;
  auto error = run(root, {"rev-parse", "--path-format=absolute", "--git-path", "gitflow/state/merge.json"}, out);
  if (!error.isEmpty()) return error;
  if (QFileInfo::exists(QString::fromUtf8(out).trimmed())) return QObject::tr("Finish or abort the pending Git Flow operation first.");
  if (!own) {
    error = run(root, {"ls-files", "--unmerged", "-z"}, out);
    if (error.isEmpty() && !out.isEmpty()) error = QObject::tr("Resolve index conflicts before applying historical changes.");
  }
  return error;
}
QJsonArray statesJson(const QList<git::HistoricalPathState> &states) {
  QJsonArray array;
  for (const auto &s : states) array.append(QJsonObject{{"path", s.path}, {"indexRecords", QString::fromLatin1(s.indexRecords.toBase64())},
      {"bytes", QString::fromLatin1(s.bytes.toBase64())}, {"mode", int(s.mode)}, {"exists", s.exists}, {"symbolicLink", s.symbolicLink}});
  return array;
}
QString decodeStates(const QJsonValue &value, const QStringList &paths, QList<git::HistoricalPathState> &states) {
  if (!value.isArray() || value.toArray().size() != paths.size()) return QObject::tr("The historical-changes recovery backup is incomplete.");
  for (const auto &item : value.toArray()) {
    const auto o = item.toObject(); git::HistoricalPathState s;
    s.path = o.value("path").toString(); s.indexRecords = QByteArray::fromBase64(o.value("indexRecords").toString().toLatin1());
    s.bytes = QByteArray::fromBase64(o.value("bytes").toString().toLatin1()); s.mode = o.value("mode").toInt();
    s.exists = o.value("exists").toBool(); s.symbolicLink = o.value("symbolicLink").toBool();
    if (!validPath(s.path) || states.size() >= paths.size() || s.path != paths[states.size()] || !o.contains("bytes") || !o.contains("indexRecords"))
      return QObject::tr("The historical-changes recovery backup is invalid.");
    states << s;
  }
  return {};
}
QString writeJson(const QString &path, const QJsonObject &object) {
  AtomicSaveFile file(path); file.setDirectWriteFallback(false);
  const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) return file.errorString();
  return {};
}
QString readJson(const QString &path, QJsonObject &object) {
  QByteArray bytes; auto error = read(path, bytes); if (!error.isEmpty()) return error;
  QJsonParseError parse; const auto doc = QJsonDocument::fromJson(bytes, &parse);
  if (parse.error != QJsonParseError::NoError || !doc.isObject() || doc.object().value("version").toInt() != 1)
    return QObject::tr("The historical-changes recovery marker is invalid. Keep its backup and inspect the repository before continuing.");
  object = doc.object(); return {};
}
QString indexPath(const QString &root, QString &path) {
  QByteArray out; auto error = run(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"}, out);
  if (error.isEmpty()) path = QString::fromUtf8(out).trimmed();
  return error;
}
QString copyIndex(const QString &root, const QString &source, QTemporaryFile &copy, QByteArray &baseline) {
  auto error = read(source, baseline); if (!error.isEmpty()) return error;
  if (!copy.open() || copy.write(baseline) != baseline.size() || !copy.flush()) return copy.errorString();
  copy.close(); QByteArray out;
  return run(root, {"update-index", "--no-split-index"}, out, {}, copy.fileName());
}
QString publishIndex(const QString &path, const QString &copy, const QByteArray &baseline) {
  QByteArray current, bytes; auto error = read(path, current);
  if (error.isEmpty() && current != baseline) error = QObject::tr("The index changed during application. The recovery backup was kept.");
  if (error.isEmpty()) error = read(copy, bytes);
  if (!error.isEmpty()) return error;
  AtomicSaveFile output(path); output.setDirectWriteFallback(false);
  if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) return output.errorString();
  return {};
}
class HeadGuard {
public:
  QProcess process;
  ~HeadGuard() {
    if (process.state() != QProcess::NotRunning) {
      process.write("abort\n"); process.closeWriteChannel();
      if (!process.waitForFinished(1000)) { process.kill(); process.waitForFinished(); }
    }
  }
  QString command(const QByteArray &instruction, const QByteArray &reply) {
    process.write(instruction + '\n'); if (!process.waitForBytesWritten(10000)) return process.errorString();
    QByteArray response;
    while (!response.contains('\n')) if (!process.waitForReadyRead(10000)) return QObject::tr("Could not lock the current branch for historical changes.");
      else response += process.readAllStandardOutput();
    return response.trimmed() == reply ? QString() : QObject::tr("Git did not confirm the current branch guard.");
  }
  QString acquire(const QString &root, const QByteArray &expected) {
    const auto parts = expected.split('\0');
    if (parts.size() != 2 || !parts[0].startsWith("refs/heads/") || parts[1].isEmpty())
      return QObject::tr("Checkout a local branch before applying historical changes.");
    process.setProcessEnvironment(environment()); process.setWorkingDirectory(root);
    process.start("git", {"update-ref", "--no-deref", "--stdin"});
    if (!process.waitForStarted(10000)) return process.errorString();
    auto error = command("start", "start: ok"); if (!error.isEmpty()) return error;
    process.write("update " + parts[0] + ' ' + parts[1] + ' ' + parts[1] + '\n');
    error = command("prepare", "prepare: ok"); if (!error.isEmpty()) return error;
    QByteArray current; error = head(root, current);
    if (error.isEmpty() && current != expected) error = QObject::tr("HEAD changed after review. Review the selected changes again.");
    return error;
  }
};
QString anchor(const QString &session, const QString &kind) { return "refs/git-manager/historical-changes/" + session + '/' + kind; }
QString cleanup(const git::HistoricalChangesPending &p) {
  QByteArray out;
  QString error;
  for (const auto &entry : {qMakePair(QString("source"), p.source), qMakePair(QString("target"), p.targetHead)}) {
    const auto ref = anchor(p.session, entry.first);
    error = run(p.workdir, {"rev-parse", "--verify", "--quiet", ref}, out, {}, {}, true);
    if (!error.isEmpty()) return error;
    if (out.trimmed().isEmpty()) continue;
    if (out.trimmed() != entry.second.toLatin1()) return QObject::tr("A recovery anchor changed externally. Its marker was kept for inspection.");
    error = run(p.workdir, {"update-ref", "-d", ref, entry.second}, out);
    if (!error.isEmpty()) return error;
  }
  if (error.isEmpty() && !QFile::remove(p.markerPath)) error = QObject::tr("The changes are ready, but the recovery marker could not be removed. Close and reopen recovery.");
  return error;
}
QString restoreWorking(const QString &root, const git::HistoricalPathState &original) {
  auto error = parentsSafe(root, original.path); if (!error.isEmpty()) return error;
#ifdef Q_OS_UNIX
  int directory = ::open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
  if (directory < 0) return QString::fromLocal8Bit(std::strerror(errno));
  const auto closeDirectory = qScopeGuard([&] { ::close(directory); });
  const auto parts = original.path.split('/');
  for (int i = 0; i + 1 < parts.size(); ++i) {
    const auto name = QFile::encodeName(parts[i]);
    int next = ::openat(directory, name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (next < 0 && errno == ENOENT && original.exists) {
      if (::mkdirat(directory, name.constData(), 0777) && errno != EEXIST) return QString::fromLocal8Bit(std::strerror(errno));
      next = ::openat(directory, name.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    }
    if (next < 0) {
      if (errno == ENOENT && !original.exists) return {};
      return QObject::tr("Recovery will not traverse a replaced or symbolic-link parent: %1").arg(original.path);
    }
    ::close(directory); directory = next;
  }
  const auto leaf = QFile::encodeName(parts.last()); struct stat current;
  if (::fstatat(directory, leaf.constData(), &current, AT_SYMLINK_NOFOLLOW) == 0) {
    if (!S_ISREG(current.st_mode) && !S_ISLNK(current.st_mode)) return QObject::tr("Recovery will not overwrite a directory or special file: %1").arg(original.path);
  } else if (errno != ENOENT) return QString::fromLocal8Bit(std::strerror(errno));
  if (!original.exists) {
    if (::unlinkat(directory, leaf.constData(), 0) && errno != ENOENT) return QString::fromLocal8Bit(std::strerror(errno));
    return {};
  }
  const auto temporary = (".git-manager-restore-" + QUuid::createUuid().toString(QUuid::WithoutBraces)).toUtf8();
  const auto removeTemporary = qScopeGuard([&] { ::unlinkat(directory, temporary.constData(), 0); });
  if (original.symbolicLink) {
    if (::symlinkat(original.bytes.constData(), directory, temporary.constData())) return QString::fromLocal8Bit(std::strerror(errno));
  } else {
    const int fd = ::openat(directory, temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return QString::fromLocal8Bit(std::strerror(errno));
    const auto closeFile = qScopeGuard([&] { ::close(fd); });
    qsizetype offset = 0;
    while (offset < original.bytes.size()) {
      const auto count = ::write(fd, original.bytes.constData() + offset, size_t(original.bytes.size() - offset));
      if (count < 0 && errno == EINTR) continue;
      if (count <= 0) return QObject::tr("Could not write the original selected file: %1").arg(original.path);
      offset += count;
    }
    if (::fchmod(fd, mode_t(original.mode)) || ::fsync(fd)) return QString::fromLocal8Bit(std::strerror(errno));
  }
  if (::renameat(directory, temporary.constData(), directory, leaf.constData())) return QString::fromLocal8Bit(std::strerror(errno));
  return {};
#else
  const auto absolute = QDir(root).filePath(original.path);
  const QFileInfo now(absolute);
  if (now.exists() && !now.isFile() && !now.isSymLink()) return QObject::tr("Recovery will not overwrite a directory: %1").arg(original.path);
  if (!original.exists) {
    if ((now.exists() || now.isSymLink()) && !QFile::remove(absolute)) return QObject::tr("Could not remove the owned file: %1").arg(original.path);
    return {};
  }
  if (!QDir().mkpath(QFileInfo(absolute).absolutePath())) return QObject::tr("Could not restore the parent directory: %1").arg(original.path);
  error = parentsSafe(root, original.path); if (!error.isEmpty()) return error;
  QTemporaryFile temporary(QFileInfo(absolute).dir().filePath(".git-manager-restore-XXXXXX"));
  if (!temporary.open()) return temporary.errorString();
  const auto temp = temporary.fileName();
  if (temporary.write(original.bytes) != original.bytes.size() || !temporary.flush() ||
      !temporary.setPermissions(QFile::Permissions(original.mode))) return temporary.errorString();
  temporary.close();
  if ((now.exists() && !QFile::remove(absolute)) || !QFile::rename(temp, absolute)) return QObject::tr("Could not restore the original file: %1").arg(original.path);
  return {};
#endif
}
}

git::HistoricalChangesReview git::HistoricalChanges::inspect(const QString &workdir, const QString &source,
    const QStringList &paths, int mainline) {
  HistoricalChangesReview s; s.workdir = QFileInfo(workdir).canonicalFilePath(); s.mainline = mainline;
  auto &error = s.error; QByteArray out;
  if (s.workdir.isEmpty() || paths.isEmpty()) { error = QObject::tr("Select historical files to apply."); return s; }
  for (const auto &path : paths) if (!validPath(path)) { error = QObject::tr("Select literal paths inside the repository."); return s; }
  error = gitdir(s.workdir, s.gitdir); if (!error.isEmpty()) return s;
  error = idle(s.workdir, s.gitdir); if (!error.isEmpty()) return s;
  error = head(s.workdir, s.headKey, &s.targetBranch, &s.targetHead); if (!error.isEmpty()) return s;
  if (!s.targetBranch.startsWith("refs/heads/")) { error = QObject::tr("Checkout a local branch before applying historical changes."); return s; }
  error = indexPath(s.workdir, s.indexPath); if (!error.isEmpty()) return s;
  error = run(s.workdir, {"rev-parse", "--verify", source + "^{commit}"}, out); if (!error.isEmpty()) return s;
  s.source = QString::fromLatin1(out).trimmed();
  error = run(s.workdir, {"cat-file", "commit", s.source}, out); if (!error.isEmpty()) return s;
  for (const auto &line : out.split('\n')) { if (line.isEmpty()) break; if (line.startsWith("parent ")) s.parents << QString::fromLatin1(line.mid(7)); }
  if (s.parents.size() > 1 && (mainline < 1 || mainline > s.parents.size())) {
    error = QObject::tr("Choose the merge mainline parent whose changes should be applied."); return s;
  }
  if (s.parents.isEmpty()) {
    error = run(s.workdir, {"hash-object", "-w", "-t", "tree", "--stdin"}, out);
    s.base = QString::fromLatin1(out).trimmed();
  } else s.base = s.parents[s.parents.size() > 1 ? mainline - 1 : 0];
  if (!error.isEmpty()) return s;
  error = run(s.workdir, {"diff", "--name-status", "-z", "--find-renames", s.base, s.source}, out);
  if (!error.isEmpty()) return s;
  const auto records = out.split('\0');
  for (int i = 0; i < records.size();) {
    const auto status = records[i++]; if (status.isEmpty()) continue;
    const int count = status.startsWith('R') || status.startsWith('C') ? 2 : 1;
    QStringList pair;
    for (int n = 0; n < count; ++n) {
      if (i >= records.size()) { error = QObject::tr("Git returned incomplete historical path information."); return s; }
      const auto raw = records[i++]; const auto path = QString::fromUtf8(raw);
      if (!validPath(path) || path.toUtf8() != raw) { error = QObject::tr("A historical filename cannot be represented safely."); return s; }
      pair << path;
    }
    bool selected = false;
    for (const auto &path : pair) for (const auto &requested : paths)
      if (path == requested || path.startsWith(requested + '/')) selected = true;
    if (selected) s.paths << pair;
  }
  s.paths.removeDuplicates(); s.paths.sort();
  if (s.paths.isEmpty()) return s;
  for (int i = 0; i + 1 < s.paths.size(); ++i) if (s.paths[i + 1].startsWith(s.paths[i] + '/')) {
    error = QObject::tr("Selected changes replace a file with a directory or the reverse. Apply those changes separately with Git; this recovery owns leaf files only."); return s;
  }
  for (const auto &tree : {s.base, s.source}) {
    error = run(s.workdir, QStringList{"ls-tree", "-r", "-z", tree, "--"} + s.paths, out);
    if (!error.isEmpty()) return s;
    for (const auto &record : out.split('\0')) if (record.startsWith("160000 ")) {
      error = QObject::tr("Apply submodule changes inside their repository separately. This operation does not transfer nested repository state."); return s;
    }
  }
  error = run(s.workdir, QStringList{"diff", "--binary", "--full-index", "--no-ext-diff", "--no-textconv", "--find-renames", s.base, s.source, "--"} + s.paths, s.patch);
  if (!error.isEmpty()) return s;
  error = captureAll(s.workdir, s.paths, s.files); if (!error.isEmpty()) return s;
  for (const auto &file : s.files) if (file.exists && file.indexRecords.isEmpty()) {
    error = QObject::tr("An untracked or ignored file occupies a selected target: %1. Move or save it before applying these changes.").arg(file.path); return s;
  }
  int code = 0;
  error = run(s.workdir, QStringList{"diff", "--cached", "--quiet", "--no-ext-diff", "--no-textconv", "--no-renames", "HEAD", "--"} + s.paths, out, {}, {}, true, &code);
  if (error.isEmpty() && code == 1) error = QObject::tr("Selected target files have staged changes. Commit or stash those files before applying historical changes.");
  if (error.isEmpty()) {
    error = run(s.workdir, QStringList{"diff", "--quiet", "--no-ext-diff", "--no-textconv", "--no-renames", "--"} + s.paths, out, {}, {}, true, &code);
    if (error.isEmpty() && code == 1) error = QObject::tr("Selected target files have working changes. Commit or stash those files before applying historical changes.");
  }
  if (!error.isEmpty()) return s;
  QByteArray key; QList<HistoricalPathState> current;
  error = head(s.workdir, key); if (error.isEmpty()) error = captureAll(s.workdir, s.paths, current);
  if (error.isEmpty() && (key != s.headKey || current != s.files)) error = QObject::tr("The target changed during preview. Review again.");
  return s;
}

git::HistoricalChangesPending git::HistoricalChanges::pending(const QString &workdir) {
  HistoricalChangesPending p; p.workdir = QFileInfo(workdir).canonicalFilePath(); QString dir;
  p.error = gitdir(p.workdir, dir); if (!p.ok()) return p;
  p.markerPath = QDir(dir).filePath(markerName);
  const QFileInfo marker(p.markerPath); p.active = marker.exists() || marker.isSymLink();
  if (!p.active) return p;
  if (marker.isSymLink()) { p.error = QObject::tr("The historical-changes recovery marker is a symbolic link. Its target was not read or changed; inspect the marker before continuing."); return p; }
  QJsonObject o; p.error = readJson(p.markerPath, o); if (!p.ok()) return p;
  p.session = o.value("session").toString(); p.phase = o.value("phase").toString(); p.source = o.value("source").toString(); p.base = o.value("base").toString();
  p.targetBranch = o.value("targetBranch").toString(); p.targetHead = o.value("targetHead").toString();
  p.headKey = QByteArray::fromBase64(o.value("headKey").toString().toLatin1());
  for (const auto &path : o.value("paths").toArray()) p.paths << path.toString();
  if (p.session.isEmpty() || p.session.contains('/') || p.paths.isEmpty() || p.targetHead.isEmpty() || p.source.isEmpty()) {
    p.error = QObject::tr("The historical-changes recovery marker is incomplete."); return p;
  }
  p.error = decodeStates(o.value("original"), p.paths, p.original); if (!p.ok()) return p;
  p.error = captureAll(p.workdir, p.paths, p.current, true); if (!p.ok()) return p;
  for (const auto &file : p.current) for (const auto &record : file.indexRecords.split('\0')) {
    const auto fields = record.left(record.indexOf('\t')).split(' ');
    if (fields.size() == 4 && fields[3] != "0") p.hasConflicts = true;
  }
  return p;
}

git::HistoricalChangesResult git::HistoricalChanges::apply(const HistoricalChangesReview &s) {
  HistoricalChangesResult result; result.paths = s.paths;
  if (!s.ok()) { result.error = s.error; return result; }
  if (s.patch.isEmpty()) { result.status = HistoricalChangesResult::NoChanges; return result; }
  QFile markerLock(QDir(s.gitdir).filePath(markerName + ".lock"));
  if (!markerLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { result.error = QObject::tr("Another historical-changes operation is active."); return result; }
  const auto unlockMarker = qScopeGuard([&] { markerLock.close(); markerLock.remove(); });
  QFile lock(s.indexPath + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { result.error = QObject::tr("The index is locked by another Git operation."); return result; }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  HeadGuard guard; result.error = guard.acquire(s.workdir, s.headKey); if (!result.ok()) return result;
  const auto current = inspect(s.workdir, s.source, s.paths, s.mainline);
  if (!current.ok()) { result.error = current.error; return result; }
  if (current.headKey != s.headKey || current.paths != s.paths || current.files != s.files || current.patch != s.patch || current.base != s.base) {
    result.error = QObject::tr("The source, target, staging or working files changed after preview. Review again."); return result;
  }
  QTemporaryFile alternate(QDir(s.gitdir).filePath("git-manager-historical-index-XXXXXX")); QByteArray baseline;
  result.error = copyIndex(s.workdir, s.indexPath, alternate, baseline); if (!result.ok()) return result;
  const auto privateIndex = alternate.fileName();
  const auto removeLock = qScopeGuard([&] { QFile::remove(privateIndex + ".lock"); });
  QJsonArray paths; for (const auto &path : s.paths) paths.append(path);
  const auto session = QUuid::createUuid().toString(QUuid::WithoutBraces);
  QJsonObject manifest{{"version", 1}, {"session", session}, {"phase", "prepared"}, {"source", s.source}, {"base", s.base},
      {"targetHead", s.targetHead}, {"targetBranch", s.targetBranch}, {"headKey", QString::fromLatin1(s.headKey.toBase64())},
      {"mainline", s.mainline}, {"paths", paths}, {"original", statesJson(s.files)}};
  const auto marker = QDir(s.gitdir).filePath(markerName); QByteArray out;
  bool markerWritten = false;
  const auto removeUnusedAnchors = qScopeGuard([&] {
    if (markerWritten) return;
    QByteArray ignored;
    run(s.workdir, {"update-ref", "-d", anchor(session, "source"), s.source}, ignored);
    run(s.workdir, {"update-ref", "-d", anchor(session, "target"), s.targetHead}, ignored);
  });
  result.error = run(s.workdir, {"update-ref", anchor(session, "source"), s.source}, out);
  if (result.ok()) result.error = run(s.workdir, {"update-ref", anchor(session, "target"), s.targetHead}, out);
  if (result.ok()) result.error = writeJson(marker, manifest);
  if (!result.ok()) return result;
  markerWritten = true;
  const auto applyError = run(s.workdir, {"-c", "core.splitIndex=false", "apply", "--3way", "--index", "--binary", "--whitespace=nowarn", "-"}, out, s.patch, privateIndex);
  // Working writes happen before index publication. From here every failure
  // retains the durable original backup, even when Git reported an error.
  result.changed = true;
  QByteArray conflicts;
  result.error = run(s.workdir, QStringList{"ls-files", "--unmerged", "-z", "--"} + s.paths, conflicts, {}, privateIndex);
  if (result.ok()) result.error = publishIndex(s.indexPath, privateIndex, baseline);
  manifest["phase"] = !result.ok() || (!applyError.isEmpty() && conflicts.isEmpty()) ? "partial" : conflicts.isEmpty() ? "applied" : "conflicted";
  const auto markerError = writeJson(marker, manifest);
  if (!markerError.isEmpty()) result.error += (result.error.isEmpty() ? QString() : "\n") + markerError;
  result.recovery = pending(s.workdir);
  if (!result.ok()) { result.status = HistoricalChangesResult::Partial; return result; }
  if (!conflicts.isEmpty()) { result.status = HistoricalChangesResult::Conflicted; return result; }
  if (!applyError.isEmpty()) {
    if (result.recovery.ok() && result.recovery.current == s.files) {
      result.status = HistoricalChangesResult::Refused; result.changed = false;
      result.error = applyError;
    } else { result.status = HistoricalChangesResult::Partial; result.error = applyError; }
    return result;
  }
  result.status = result.recovery.ok() && result.recovery.current == s.files ? HistoricalChangesResult::NoChanges : HistoricalChangesResult::Applied;
  if (result.status == HistoricalChangesResult::NoChanges) {
    result.changed = false;
    result.error = cleanup(result.recovery);
    result.recovery = pending(s.workdir);
  }
  return result;
}

namespace {
git::HistoricalChangesResult finishRecovery(const git::HistoricalChangesPending &review, bool abort) {
  using Result = git::HistoricalChangesResult;
  Result result; result.paths = review.paths;
  if (!review.active || !review.ok()) { result.error = review.error.isEmpty() ? QObject::tr("No historical-changes recovery is active.") : review.error; return result; }
  QFile markerLock(review.markerPath + ".lock");
  if (!markerLock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { result.error = QObject::tr("Historical-changes recovery is busy."); return result; }
  const auto unlockMarker = qScopeGuard([&] { markerLock.close(); markerLock.remove(); });
  QString index; result.error = indexPath(review.workdir, index); if (!result.ok()) return result;
  QFile lock(index + ".lock");
  if (!lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)) { result.error = QObject::tr("The index is locked by another Git operation."); return result; }
  const auto unlock = qScopeGuard([&] { lock.close(); lock.remove(); });
  HeadGuard guard; result.error = guard.acquire(review.workdir, review.headKey); if (!result.ok()) return result;
  const auto now = git::HistoricalChanges::pending(review.workdir);
  result.recovery = now;
  if (!now.ok() || !now.active || now.session != review.session || now.current != review.current || now.original != review.original) {
    result.error = now.error.isEmpty() ? QObject::tr("The owned files or recovery changed after review. Review the current state before continuing.") : now.error; return result;
  }
  QString dir; result.error = gitdir(review.workdir, dir);
  if (result.ok()) result.error = idle(review.workdir, dir, true);
  if (!result.ok()) return result;
  if (!abort) {
    if (now.hasConflicts) { result.error = QObject::tr("Resolve and stage all selected conflicts before completing."); return result; }
    for (const auto &file : now.current) if (file.exists && file.indexRecords.isEmpty()) {
      result.error = QObject::tr("Stage or remove the selected untracked file before completing: %1").arg(file.path); return result;
    }
    QByteArray out; int code = 0;
    result.error = run(review.workdir, QStringList{"diff", "--quiet", "--no-ext-diff", "--no-textconv", "--"} + review.paths, out, {}, {}, true, &code);
    if (result.ok() && code == 1) result.error = QObject::tr("Stage the selected working result before completing. Unrelated changes can remain untouched.");
    if (!result.ok()) return result;
    result.error = cleanup(now); result.status = result.ok() ? Result::Completed : Result::Partial;
    result.recovery = git::HistoricalChanges::pending(review.workdir); return result;
  }
  QTemporaryFile alternate(QFileInfo(index).dir().filePath("git-manager-historical-abort-XXXXXX")); QByteArray baseline;
  result.error = copyIndex(review.workdir, index, alternate, baseline); if (!result.ok()) return result;
  const auto privateIndex = alternate.fileName(); const auto removeLock = qScopeGuard([&] { QFile::remove(privateIndex + ".lock"); });
  QByteArray input, records, out;
  for (const auto &file : review.original) {
    input += file.path.toUtf8() + '\0';
    for (const auto &record : file.indexRecords.split('\0')) if (!record.isEmpty()) records += record.mid(2) + '\0';
  }
  result.error = run(review.workdir, {"update-index", "--force-remove", "-z", "--stdin"}, out, input, privateIndex);
  if (result.ok()) result.error = run(review.workdir, {"update-index", "-z", "--index-info"}, out, records, privateIndex);
  if (!result.ok()) return result;
  for (int i = 0; i < review.original.size(); ++i) {
    git::HistoricalPathState current; result.error = capture(review.workdir, review.paths[i], current, true);
    if (result.ok() && !(current == review.current[i])) result.error = QObject::tr("A selected file changed during Abort. Its newer content was kept; recovery remains available.");
    if (!result.ok()) break;
    result.error = restoreWorking(review.workdir, review.original[i]);
    if (!result.ok()) break;
    result.changed = true;
  }
  if (result.ok()) result.error = publishIndex(index, privateIndex, baseline);
  if (result.ok()) result.error = cleanup(now);
  result.status = result.ok() ? Result::Aborted : Result::Partial;
  result.recovery = git::HistoricalChanges::pending(review.workdir);
  return result;
}
}
git::HistoricalChangesResult git::HistoricalChanges::abort(const HistoricalChangesPending &review) { return finishRecovery(review, true); }
git::HistoricalChangesResult git::HistoricalChanges::complete(const HistoricalChangesPending &review) { return finishRecovery(review, false); }
