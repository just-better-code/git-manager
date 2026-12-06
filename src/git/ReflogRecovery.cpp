// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ReflogRecovery.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>
#include <algorithm>

namespace {
QString run(const QString &directory, const QStringList &args, QByteArray &out, const QByteArray &input = {}) {
  QProcess process; auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("LC_ALL", "C"); env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_NO_LAZY_FETCH", "1");
  env.insert("GIT_NO_REPLACE_OBJECTS", "1");
  process.setWorkingDirectory(directory); process.setProcessEnvironment(env); process.start("git", args);
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  QElapsedTimer timer; timer.start(); QByteArray diagnostics;
  while (process.state() != QProcess::NotRunning) {
    process.waitForReadyRead(50); out += process.readAllStandardOutput(); diagnostics += process.readAllStandardError();
    if (out.size() > 8 * 1024 * 1024 || diagnostics.size() > 1024 * 1024 || timer.elapsed() > 30000) {
      process.kill(); process.waitForFinished(); return QObject::tr("Git exceeded its size or time limit. Refresh branches and recovery entries to inspect the result before retrying.");
    }
  }
  out += process.readAllStandardOutput(); diagnostics += process.readAllStandardError();
  if (process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return {};
  const auto error = QString::fromUtf8(diagnostics).trimmed();
  return error.isEmpty() ? QObject::tr("Git could not inspect or recover this commit.") : error;
}
bool validOid(const QString &oid) {
  static const QRegularExpression pattern("\\A[0-9a-f]{40}(?:[0-9a-f]{24})?\\z");
  return pattern.match(oid).hasMatch();
}
bool zero(const QString &oid) { return oid == QString(oid.size(), '0'); }
QByteArray fingerprint(const QByteArray &record) { return QCryptographicHash::hash(record, QCryptographicHash::Sha256); }
struct Log { QString path, name; };
}

git::ReflogSnapshot git::ReflogRecovery::inspect(const QString &directory, int perLogLimit) {
  ReflogSnapshot result; QByteArray out;
  perLogLimit = qBound(1, perLogLimit, 32000);
  result.error = run(directory, {"rev-parse", "--path-format=absolute", "--git-common-dir"}, out);
  if (!result.error.isEmpty()) return result;
  const QDir common(QString::fromUtf8(out).trimmed());
  QList<Log> logs{{common.filePath("logs/HEAD"), QObject::tr("Main worktree HEAD")}};
  // Native Git resolves the common directory and branch/private refs. Read the
  // actual reflog records too: Git's revision walker cannot list pruned OIDs.
  QDirIterator references(common.filePath("logs/refs"), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
  while (references.hasNext()) {
    const auto path = references.next();
    if (!QFileInfo(path).isSymLink()) logs << Log{path, "refs/" + QDir(common.filePath("logs/refs")).relativeFilePath(path)};
  }
  for (const auto &dir : QDir(common.filePath("worktrees")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (dir.isSymLink()) continue;
    QFile pointer(QDir(dir.absoluteFilePath()).filePath("gitdir")); QString name = dir.fileName();
    if (pointer.open(QIODevice::ReadOnly)) name = QFileInfo(QString::fromUtf8(pointer.readAll()).trimmed()).absolutePath();
    logs << Log{QDir(dir.absoluteFilePath()).filePath("logs/HEAD"), QObject::tr("Worktree HEAD: %1").arg(name)};
  }
  static const QRegularExpression recordPattern(
      "\\A([0-9a-f]{40}(?:[0-9a-f]{24})?) ([0-9a-f]{40}(?:[0-9a-f]{24})?) (.*) ([0-9]+) ([+-][0-9]{4})\\t(.*)\\z");
  for (const auto &log : logs) {
    QFile file(log.path); if (!file.exists()) continue;
    if (QFileInfo(log.path).isSymLink() || !file.open(QIODevice::ReadOnly)) { result.warning = QObject::tr("Some reflogs could not be read. Available entries are shown."); continue; }
    const qint64 maxBytes = qMin<qint64>(64 * 1024 * 1024, qint64(perLogLimit) * 4096);
    if (file.size() > maxBytes) { file.seek(file.size() - maxBytes); file.readLine(); result.truncated = true; }
    const auto lines = file.readAll().split('\n'); int count = 0;
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
      if (it->isEmpty()) continue;
      if (++count > perLogLimit || result.entries.size() >= 20000) { result.truncated = true; break; }
      const auto match = recordPattern.match(QString::fromUtf8(*it));
      if (!match.hasMatch()) { result.warning = QObject::tr("Some reflog records are malformed. Available records are shown."); continue; }
      for (int field : {2, 1}) {
        const auto oid = match.captured(field); if (zero(oid)) continue;
        ReflogEntry entry; entry.oid = oid; entry.source = log.name; entry.sourcePath = log.path;
        entry.actor = match.captured(3); entry.action = (field == 1 ? QObject::tr("Before: %1") : QString("%1")).arg(match.captured(6));
        entry.time = QDateTime::fromSecsSinceEpoch(match.captured(4).toLongLong(), QTimeZone::utc()); entry.record = fingerprint(*it);
        result.entries << entry;
      }
    }
  }
  out.clear(); result.error = run(directory, {"for-each-ref", "--format=%(refname)%00%(objectname)", "refs/git-manager/"}, out);
  if (!result.error.isEmpty()) return result;
  for (const auto &line : out.split('\n')) {
    const auto fields = line.split('\0'); if (fields.size() != 2) continue;
    ReflogEntry entry; entry.privateRef = QString::fromUtf8(fields[0]); entry.source = entry.privateRef;
    entry.oid = QString::fromLatin1(fields[1]); entry.action = QObject::tr("Private recovery anchor");
    if (validOid(entry.oid)) result.entries << entry;
  }
  QSet<QString> unique; QByteArray input;
  for (const auto &entry : result.entries) if (!unique.contains(entry.oid)) { unique.insert(entry.oid); input += entry.oid.toLatin1() + '\n'; }
  if (!input.isEmpty()) {
    out.clear(); result.error = run(directory, {"cat-file", "--batch-check=%(objectname) %(objecttype)"}, out, input);
    if (!result.error.isEmpty()) return result;
    QSet<QString> available;
    for (const auto &line : out.split('\n')) { const auto fields = line.split(' '); if (fields.size() == 2 && fields[1] == "commit") available.insert(QString::fromLatin1(fields[0])); }
    for (auto &entry : result.entries) entry.available = available.contains(entry.oid);
  }
  std::stable_sort(result.entries.begin(), result.entries.end(), [](const auto &a, const auto &b) {
    if (a.time.isValid() != b.time.isValid()) return !a.time.isValid();
    return a.time > b.time;
  });
  return result;
}

QString git::ReflogRecovery::details(const QString &directory, const QString &oid, QString &error) {
  if (!validOid(oid)) { error = QObject::tr("Select an exact commit OID."); return {}; }
  QByteArray out;
  error = run(directory, {"show", "--no-patch", "--format=fuller", "--no-color", "--no-notes", "--no-show-signature", oid, "--"}, out);
  return QString::fromUtf8(out);
}

git::ReflogResult git::ReflogRecovery::recover(const QString &directory, const ReflogEntry &reviewed, const QString &branch) {
  ReflogResult result;
  if (!reviewed.available || !validOid(reviewed.oid)) { result.error = QObject::tr("This commit is unavailable or was pruned. Refresh recovery entries; no branch was created."); return result; }
  QByteArray out;
  if (!reviewed.privateRef.isEmpty()) {
    if (!reviewed.privateRef.startsWith("refs/git-manager/")) { result.error = QObject::tr("The recovery anchor is invalid."); return result; }
    result.error = run(directory, {"rev-parse", "--verify", "--end-of-options", reviewed.privateRef}, out);
    if (!result.error.isEmpty()) return result;
    if (QString::fromLatin1(out).trimmed() != reviewed.oid) { result.error = QObject::tr("The recovery anchor changed. Refresh and review the commit again."); return result; }
  } else {
    QFile file(reviewed.sourcePath); bool found = false;
    if (!QFileInfo(reviewed.sourcePath).isSymLink() && file.open(QIODevice::ReadOnly)) while (!file.atEnd()) {
      auto line = file.readLine(); if (line.endsWith('\n')) line.chop(1);
      if (fingerprint(line) != reviewed.record) continue;
      const auto ids = line.split(' ');
      if (ids.value(0) == reviewed.oid.toLatin1() || ids.value(1) == reviewed.oid.toLatin1()) { found = true; break; }
    }
    if (!found) { result.error = QObject::tr("The reviewed reflog record is no longer present. Refresh recovery entries before creating a branch."); return result; }
  }
  out.clear(); result.error = run(directory, {"check-ref-format", "--branch", branch}, out);
  if (!result.error.isEmpty()) return result;
  out.clear(); result.error = run(directory, {"cat-file", "-t", reviewed.oid}, out);
  if (!result.error.isEmpty()) return result;
  if (out.trimmed() != "commit") { result.error = QObject::tr("The selected object is not a commit. No branch was created."); return result; }
  // No force/reset/checkout: native branch creation refuses an existing name.
  out.clear(); result.error = run(directory, {"branch", "--no-track", "--", branch, reviewed.oid}, out);
  result.created = result.error.isEmpty(); return result;
}
