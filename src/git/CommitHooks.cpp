// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "CommitHooks.h"
#include "Repository.h"
#include "Signature.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryFile>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

git::CommitHookResult git::CommitHooks::run(const Repository &repo, const QString &hook,
    const QStringList &args, const QString &indexPath, const QByteArray &input, const QProcessEnvironment &identity) {
  CommitHookResult result;
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  env.insert("GIT_EDITOR", ":");
  env.insert("GIT_TERMINAL_PROMPT", "0");
  if (!indexPath.isEmpty()) env.insert("GIT_INDEX_FILE", indexPath);
  for (const auto &key : identity.keys()) env.insert(key, identity.value(key));
  QProcess process;
  process.setProcessEnvironment(env);
  process.setWorkingDirectory(repo.workdir().path());
  process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
  process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
  QStringList command{"hook", "run", "--ignore-missing", hook};
  QTemporaryFile stdinFile(repo.dir().filePath("git-manager-commit-hook-input-XXXXXX"));
  if (!input.isEmpty()) {
    if (!stdinFile.open() || stdinFile.write(input) != input.size() || !stdinFile.flush()) {
      result.error = QObject::tr("Could not prepare input for Git hook '%1'.").arg(hook); return result;
    }
    command.insert(3, "--to-stdin=" + stdinFile.fileName());
    stdinFile.close();
  }
  if (!args.isEmpty()) command << "--" << args;
  process.start("git", command);
  if (!process.waitForStarted(10000)) {
    result.error = QObject::tr("Could not start Git hook '%1': %2").arg(hook, process.errorString());
    return result;
  }
  process.closeWriteChannel();
  const auto childPid = process.processId();
  if (!process.waitForFinished(30000)) {
#ifdef Q_OS_UNIX
    if (childPid > 0) ::kill(-pid_t(childPid), SIGKILL);
#endif
    process.kill(); process.waitForFinished();
    result.error = QObject::tr("Git hook '%1' timed out. Review its output and working-file changes before retrying.").arg(hook);
  } else if (process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
    result.error = QObject::tr("Git hook '%1' failed. Review its output and working-file edits before retrying.").arg(hook);
  }
  result.output = QString::fromUtf8(process.readAll()).trimmed();
  if (!result.error.isEmpty() && !result.output.isEmpty()) result.error += '\n' + result.output;
  return result;
}

git::CommitHookResult git::CommitHooks::prepare(const Repository &repo, const QString &message,
    const QString &indexPath, const QString &source, const QString &sourceCommit, bool preCommit, const QProcessEnvironment &identity) {
  CommitHookResult result;
  result.message = message;
  QTemporaryFile file(repo.dir().filePath("git-manager-commit-message-XXXXXX"));
  if (!file.open() || file.write(message.toUtf8()) != message.toUtf8().size() || !file.flush()) {
    result.error = QObject::tr("Could not prepare the commit message for Git hooks: %1").arg(file.errorString());
    return result;
  }
  const auto path = file.fileName(); file.close();
  auto invoke = [&](const QString &name, const QStringList &args) {
    const auto hook = run(repo, name, args, indexPath, {}, identity);
    if (!hook.output.isEmpty()) result.output += (result.output.isEmpty() ? QString() : QString("\n")) + hook.output;
    result.error = hook.error;
  };
  if (preCommit) invoke("pre-commit", {});
  QStringList prepareArgs{path};
  if (!source.isEmpty()) prepareArgs << source;
  if (!sourceCommit.isEmpty()) prepareArgs << sourceCommit;
  if (result.error.isEmpty()) invoke("prepare-commit-msg", prepareArgs);
  if (result.error.isEmpty()) invoke("commit-msg", {path});
  QFile edited(path);
  if (edited.open(QIODevice::ReadOnly)) result.message = QString::fromUtf8(edited.readAll());
  else if (result.error.isEmpty()) result.error = QObject::tr("A Git hook removed or made the commit message unreadable.");
  if (result.error.isEmpty() && result.message.trimmed().isEmpty()) result.error = QObject::tr("A Git hook left an empty commit message. Review the message before retrying.");
  if (!result.error.isEmpty()) {
    if (QFileInfo::exists(path)) {
      file.setAutoRemove(false);
      result.messagePath = path;
      result.error += QObject::tr("\nThe hook message is saved at '%1'.").arg(path);
    }
    result.error += QObject::tr("\nWorking-file edits made by hooks are kept; they are not rolled back.");
  }
  return result;
}

QProcessEnvironment git::CommitHooks::identity(const Signature &author, const Signature &committer) {
  QProcessEnvironment env;
  for (const auto &pair : {qMakePair(QString("AUTHOR"), author), qMakePair(QString("COMMITTER"), committer)}) {
    env.insert("GIT_" + pair.first + "_NAME", pair.second.name());
    env.insert("GIT_" + pair.first + "_EMAIL", pair.second.email());
    env.insert("GIT_" + pair.first + "_DATE", pair.second.date().toString(Qt::ISODate));
  }
  return env;
}

QString git::CommitHooks::standaloneIndex(const Repository &repo, const QString &indexPath) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  if (!indexPath.isEmpty()) env.insert("GIT_INDEX_FILE", indexPath);
  QProcess process; process.setWorkingDirectory(repo.workdir().path()); process.setProcessEnvironment(env);
  process.start("git", {"-c", "core.splitIndex=false", "update-index", "--no-split-index"});
  if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit || process.exitCode())
    return QObject::tr("Could not prepare a standalone hook index: %1").arg(QString::fromUtf8(process.readAllStandardError()));
  return {};
}

bool git::CommitHooks::readIndexSnapshot(const QString &indexPath, QByteArray &bytes) {
  QFile file(indexPath);
  if (!file.open(QIODevice::ReadOnly)) return false;
  bytes = file.readAll();
  return file.error() == QFileDevice::NoError;
}

QString git::CommitHooks::rewriteNotes(const Repository &repo, const QByteArray &mapping, const QString &indexPath) {
  auto env = QProcessEnvironment::systemEnvironment();
  for (const auto key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX"}) env.remove(key);
  if (!indexPath.isEmpty()) env.insert("GIT_INDEX_FILE", indexPath);
  QProcess process; process.setWorkingDirectory(repo.workdir().path()); process.setProcessEnvironment(env);
  process.start("git", {"notes", "copy", "--for-rewrite=amend"});
  if (!process.waitForStarted(10000)) return process.errorString();
  process.write(mapping); process.closeWriteChannel();
  if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit || process.exitCode())
    return QObject::tr("The commit was amended, but configured notes could not be copied: %1").arg(QString::fromUtf8(process.readAllStandardError()));
  return {};
}
