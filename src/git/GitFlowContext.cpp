// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "GitFlowContext.h"
#include <QDir>
#include <QProcess>
#include <QMap>

namespace {
QString readGit(const QString &workdir, const QStringList &arguments, QByteArray &output) {
  QProcess process;
  auto env = QProcessEnvironment::systemEnvironment();
  for (auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"})
    env.remove(key);
  env.insert("GIT_OPTIONAL_LOCKS", "0");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(workdir);
  process.start("git", arguments);
  process.closeWriteChannel();
  if (!process.waitForFinished(10000)) {
    process.kill(); process.waitForFinished();
    return QObject::tr("Could not read the Git Flow branch context.");
  }
  output = process.readAllStandardOutput();
  if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) return {};
  const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return error.isEmpty() ? QObject::tr("Could not read the Git Flow branch context.") : error;
}
}

git::GitFlowContext git::GitFlowContext::read(const QString &workdir) {
  GitFlowContext context;
  context.workdir = workdir;
  GitFlow flow(workdir);
  context.available = !GitFlow::version().isEmpty();
  context.configuration = flow.configuration();
  context.remoteAvailable = flow.remotes().contains(context.configuration.remote);
  context.recovery = flow.recovery();
  context.branch = flow.currentBranch();
  if (context.recovery.active || !context.recovery.error.isEmpty()) {
    context.primary = Recover;
    context.topic = context.recovery.topic;
    context.name = context.recovery.name;
    context.parent = context.recovery.parent;
    context.error = context.recovery.error;
    return context;
  }
  context.error = context.configuration.error;
  if (!context.error.isEmpty() || !context.configuration.initialized) return context;
  if (context.branch.isEmpty()) {
    context.error = QObject::tr("Check out a local branch to use Git Flow.");
    return context;
  }
  QByteArray output;
  context.error = readGit(workdir, {"config", "--local", "--null", "--list"}, output);
  if (!context.error.isEmpty()) return context;
  QMap<QString, QString> values;
  for (const auto &entry : QString::fromUtf8(output).split(QChar::Null)) {
    const auto split = entry.indexOf('\n');
    if (split > 0) values[entry.left(split)] = entry.mid(split + 1);
  }
  const auto &config = context.configuration;
  QMap<QString, QString> defaults{{"feature", config.featurePrefix}, {"release", config.releasePrefix},
                                 {"hotfix", config.hotfixPrefix}, {"support", config.supportPrefix}};
  int matched = 0;
  bool ambiguous = false;
  for (const auto &topic : config.topics) {
    const auto prefix = values.value("gitflow.branch." + topic + ".prefix",
                                     values.value("gitflow.prefix." + topic, defaults.value(topic)));
    if (prefix.isEmpty() || !context.branch.startsWith(prefix) || context.branch.size() <= prefix.size())
      continue;
    if (prefix.size() == matched) { ambiguous = true; continue; }
    if (prefix.size() < matched) continue;
    matched = prefix.size();
    ambiguous = false;
    context.topic = topic;
    context.name = context.branch.mid(prefix.size());
    const auto fallback = topic == "hotfix" || topic == "support" || !config.topics.contains("release")
        ? config.main : config.develop;
    context.parent = values.value("gitflow.branch." + topic + ".parent", fallback);
  }
  context.primary = Start;
  if (ambiguous) {
    context.error = QObject::tr("This branch matches more than one Git Flow topic prefix.");
    return context;
  }
  if (context.topic.isEmpty()) return context;
  if (context.parent.isEmpty()) {
    context.error = QObject::tr("The current Git Flow topic has no configured parent branch.");
    return context;
  }
  context.error = readGit(workdir,
      {"rev-list", "--count", "refs/heads/" + context.branch + "..refs/heads/" + context.parent}, output);
  if (!context.error.isEmpty()) return context;
  bool ok = false;
  context.parentAhead = output.trimmed().toInt(&ok);
  if (!ok) {
    context.error = QObject::tr("Could not compare the Git Flow parent branch."); return context;
  }
  context.canIntegrate = true;
  context.canFinish = context.topic != "support";
  context.primary = context.parentAhead > 0 ? Integrate
      : context.canFinish ? Finish : Start;
  return context;
}
