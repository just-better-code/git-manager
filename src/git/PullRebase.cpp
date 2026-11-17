// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "PullRebase.h"
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QUuid>

namespace {
QString run(const QString &root, const QStringList &args, QByteArray &out,
            int *exit = nullptr, const QByteArray &input = {}) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_TERMINAL_PROMPT", "0"); env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_NO_LAZY_FETCH", "1");
  process.setProcessEnvironment(env); process.setWorkingDirectory(root);
  process.start("git", QStringList{"--no-pager", "-c", "color.ui=false"} + args);
  if (!process.waitForStarted(10000)) return process.errorString();
  if (!input.isEmpty()) process.write(input);
  process.closeWriteChannel();
  if (!process.waitForFinished(30000)) { process.kill(); process.waitForFinished(); return QObject::tr("Git timed out while inspecting Pull history."); }
  out = process.readAllStandardOutput();
  if (exit) { *exit = process.exitCode(); return {}; }
  if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
    const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return error.isEmpty() ? QObject::tr("Git could not inspect Pull history.") : error;
  }
  return {};
}
QString patches(const QString &root, const QStringList &ids, QHash<QString, QString> &byId) {
  QHash<QString, QString> seen;
  for (const auto &id : ids) {
    QByteArray patch, out;
    auto error = run(root, {"show", "--format=", "--no-ext-diff", "--no-textconv", "--binary", "--no-renames", id, "--"}, patch);
    if (!error.isEmpty()) return error;
    error = run(root, {"patch-id", "--stable"}, out, nullptr, patch); if (!error.isEmpty()) return error;
    const auto hash = QString::fromLatin1(out.trimmed().split(' ').first());
    if (hash.isEmpty() || seen.contains(hash)) return QObject::tr("Empty or repeated patches make rewritten-history matching ambiguous. Review the histories manually.");
    seen.insert(hash, id); byId.insert(id, hash);
  }
  return {};
}
QStringList lines(const QByteArray &bytes) {
  return QString::fromLatin1(bytes).trimmed().split('\n', Qt::SkipEmptyParts);
}
}

git::PullRebasePlan git::PullRebase::inspect(const QString &root) {
  PullRebasePlan result; result.rebase.workdir = root;
  auto &plan = result.rebase;
  QByteArray out;
  auto query = [&](const QStringList &args) { result.error = run(root, args, out); return result.error.isEmpty(); };
  if (!query({"symbolic-ref", "-q", "HEAD"})) return result;
  plan.branch = QString::fromUtf8(out).trimmed();
  if (!query({"rev-parse", "HEAD"})) return result;
  plan.head = QString::fromLatin1(out).trimmed();
  if (!query({"rev-parse", "--symbolic-full-name", "@{upstream}"})) return result;
  plan.upstreamRef = QString::fromUtf8(out).trimmed();
  if (!query({"rev-parse", "@{upstream}"})) return result;
  plan.onto = QString::fromLatin1(out).trimmed();
  if (!query({"config", "--local", "--null", "--list"})) return result;
  result.config = out;
  int code = -1;
  result.error = run(root, {"merge-base", "--is-ancestor", plan.head, plan.onto}, out, &code);
  if (!result.error.isEmpty() || code == 0) return result;
  if (code != 1) { result.error = QObject::tr("Could not determine Pull ancestry."); return result; }
  result.error = run(root, {"merge-base", "--is-ancestor", plan.onto, plan.head}, out, &code);
  if (!result.error.isEmpty() || code == 0) return result;
  if (code != 1) { result.error = QObject::tr("Could not determine upstream ancestry."); return result; }
  result.diverged = true;
  if (!query({"rev-parse", "--is-shallow-repository"})) return result;
  if (out.trimmed() != "false") { result.fallback = QObject::tr("Shallow history cannot safely identify rewritten commits. Fetch full history before synchronizing."); return result; }
  if (!query({"merge-base", "--all", plan.head, plan.onto})) return result;
  const auto bases = lines(out);
  if (bases.size() != 1) { result.fallback = QObject::tr("No unique common ancestor. Review the histories manually."); return result; }
  const auto range = bases.first() + "..";
  if (!query({"rev-list", "--merges", range + plan.head, range + plan.onto})) return result;
  if (!out.trimmed().isEmpty()) { result.fallback = QObject::tr("Divergent history contains merges. Automatic rewritten-history synchronization is unavailable."); return result; }
  if (!query({"rev-list", "--reverse", range + plan.head})) return result;
  const auto local = lines(out);
  if (!query({"rev-list", "--reverse", range + plan.onto})) return result;
  const auto remote = lines(out);
  if (local.isEmpty() || remote.isEmpty() || local.size() > 500 || remote.size() > 500) {
    result.fallback = QObject::tr("The divergent range is empty or exceeds 500 commits. Review it manually."); return result;
  }
  QHash<QString, QString> localPatches, remotePatches;
  result.fallback = patches(root, local, localPatches); if (!result.fallback.isEmpty()) return result;
  result.fallback = patches(root, remote, remotePatches); if (!result.fallback.isEmpty()) return result;
  QHash<QString, int> remoteOrder;
  for (int index = 0; index < remote.size(); ++index) remoteOrder.insert(remotePatches.value(remote[index]), index);
  bool unique = false; int lastMatch = -1;
  for (const auto &id : local) {
    const auto match = remoteOrder.constFind(localPatches.value(id));
    if (match == remoteOrder.cend()) { unique = true; result.unique << id; continue; }
    if (unique || match.value() <= lastMatch) {
      result.fallback = QObject::tr("Equivalent patches are reordered or mixed with unique local commits. Review the histories manually."); return result;
    }
    lastMatch = match.value(); result.equivalent << id;
  }
  // Ordinary divergence has no rewrite evidence: preserve configured Pull behavior.
  if (result.equivalent.isEmpty()) return result;
  auto inspected = InteractiveRebase::inspect(root, local.first());
  if (!inspected.ok()) { result.error = inspected.error; return result; }
  const auto onto = plan.onto, upstream = plan.upstreamRef;
  if (inspected.plan.head != plan.head || inspected.plan.branch != plan.branch || inspected.plan.base != bases.first()) {
    result.error = QObject::tr("HEAD changed while inspecting Pull. Fetch and review again."); return result;
  }
  plan = inspected.plan; plan.onto = onto; plan.upstreamRef = upstream;
  plan.pullConfig = result.config;
  result.recoveryRef = "refs/git-manager/pull-recovery/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  return result;
}

QString git::PullRebase::validate(const PullRebasePlan &snapshot) {
  const auto &plan = snapshot.rebase;
  QByteArray out;
  for (const auto &check : QList<QPair<QStringList, QByteArray>>{
      {{"symbolic-ref", "-q", "HEAD"}, plan.branch.toUtf8()},
      {{"rev-parse", "HEAD"}, plan.head.toLatin1()},
      {{"rev-parse", "--symbolic-full-name", "@{upstream}"}, plan.upstreamRef.toUtf8()},
      {{"rev-parse", "@{upstream}"}, plan.onto.toLatin1()}}) {
    const auto error = run(plan.workdir, check.first, out);
    if (!error.isEmpty()) return error;
    if (out.trimmed() != check.second) return QObject::tr("HEAD or upstream changed. Fetch and review Pull again.");
  }
  const auto error = run(plan.workdir, {"config", "--local", "--null", "--list"}, out);
  if (!error.isEmpty()) return error;
  return out == snapshot.config ? QString() : QObject::tr("Repository configuration changed. Fetch and review Pull again.");
}

git::InteractiveRebaseResult git::PullRebase::start(const PullRebasePlan &snapshot) {
  InteractiveRebaseResult result;
  if (!snapshot.offered()) { result.error = QObject::tr("No reviewed rewritten-history Pull plan is available."); return result; }
  const auto fresh = inspect(snapshot.rebase.workdir);
  if (!fresh.offered() || fresh.rebase.head != snapshot.rebase.head || fresh.rebase.branch != snapshot.rebase.branch ||
      fresh.rebase.onto != snapshot.rebase.onto || fresh.rebase.upstreamRef != snapshot.rebase.upstreamRef ||
      fresh.config != snapshot.config || fresh.equivalent != snapshot.equivalent || fresh.unique != snapshot.unique) {
    result.error = fresh.error.isEmpty() ? QObject::tr("HEAD, upstream or repository configuration changed. Fetch and review Pull again.") : fresh.error;
    return result;
  }
  QByteArray out;
  result.error = run(snapshot.rebase.workdir, {"update-ref", snapshot.recoveryRef, snapshot.rebase.head, ""}, out);
  if (!result.ok()) return result;
  auto entries = snapshot.rebase.entries;
  for (auto &entry : entries) if (snapshot.equivalent.contains(entry.id)) entry.action = "drop";
  result = InteractiveRebase::start(snapshot.rebase, entries, false, true);
  result.output.prepend(QObject::tr("Original history retained at %1\n").arg(snapshot.recoveryRef));
  return result;
}
