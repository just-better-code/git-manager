// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "GitFlow.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QMap>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>

namespace git {
GitFlow::GitFlow(const QString &workdir, QObject *parent)
    : QObject(parent), mWorkdir(workdir) {
  mProcess.setWorkingDirectory(workdir);
  mProcess.setProcessChannelMode(QProcess::MergedChannels);
  connect(&mProcess, &QProcess::readyReadStandardOutput, this, [this] {
    emit output(QString::fromUtf8(mProcess.readAllStandardOutput()));
  });
  connect(&mProcess, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
      emit output(mProcess.errorString() + '\n');
      complete(false);
    }
  });
  connect(&mProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
          this, [this](int code, QProcess::ExitStatus status) {
    emit output(QString::fromUtf8(mProcess.readAllStandardOutput()));
    bool success = status == QProcess::NormalExit && code == 0;
    if (success && !mInitialRemote.isEmpty()) {
      QString result = readGit({"config", "--local", "gitflow.origin", mInitialRemote}, &success);
      if (!success) emit output(result + '\n');
    }
    mInitialRemote.clear();
    complete(success);
  });
}

GitFlow::~GitFlow() {
  // Normally the window cannot be closed while running. On application exit,
  // let the engine finish writing its recovery state before releasing the lock.
  if (isRunning()) {
    mProcess.terminate();
    if (!mProcess.waitForFinished(3000)) {
      mProcess.kill();
      mProcess.waitForFinished();
    }
  }
}

QString GitFlow::executable() {
  QString override = qEnvironmentVariable("GIT_MANAGER_GIT_FLOW");
  if (!override.isEmpty())
    return QFileInfo(override).isExecutable() ? override : QString();
  QDir app(QCoreApplication::applicationDirPath());
  for (const auto &relative : {"tools/git-flow", "../tools/git-flow",
                               "../libexec/git-manager/git-flow"}) {
    QString path = app.absoluteFilePath(relative);
    if (QFileInfo(path).isExecutable())
      return path;
  }
  return QStandardPaths::findExecutable("git-flow");
}

QString GitFlow::version() {
  if (executable().isEmpty())
    return QString();
  QProcess process;
  process.start(executable(), {"version"});
  process.closeWriteChannel();
  if (!process.waitForFinished(5000) || process.exitCode() != 0)
    return QString();
  QString result = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
  return result.contains("git-flow-next") ? result : QString();
}

QStringList GitFlow::initializeArguments(bool simplified, const QString &main,
                                       const QString &develop,
                                       const Configuration &naming,
                                       bool reconfigure) {
  QStringList args{"init", "--defaults", "--local",
                   "--preset=" + QString(simplified ? "github" : "classic"),
                   "--main=" + main, "--feature=" + naming.featurePrefix,
                   "--tag=" + naming.tagPrefix};
  if (!simplified)
    args << "--develop=" + develop << "--release=" + naming.releasePrefix
         << "--hotfix=" + naming.hotfixPrefix << "--support=" + naming.supportPrefix;
  if (reconfigure)
    args << "--force";
  return args;
}

QString GitFlow::finishOptionsError(const Options &options) {
  if (options.strategy < Options::ConfiguredStrategy || options.strategy > Options::SquashStrategy ||
      options.fastForward < Options::ConfiguredFastForward || options.fastForward > Options::FastForwardOnly ||
      options.tag < Options::Configured || options.tag > Options::Disabled ||
      options.sign < Options::Configured || options.sign > Options::Disabled ||
      options.preserveMerges < Options::Configured || options.preserveMerges > Options::Disabled)
    return tr("Choose valid Git Flow finish options.");
  const bool squash = options.strategy == Options::SquashStrategy ||
      (options.strategy == Options::ConfiguredStrategy && options.squash);
  const bool rebase = options.strategy == Options::RebaseStrategy ||
      (options.strategy == Options::ConfiguredStrategy && options.rebase);
  if (squash && rebase) return tr("Choose either squash or rebase for finishing.");
  if (squash && options.fastForward == Options::FastForwardOnly)
    return tr("Fast-forward only cannot be combined with squash.");
  if (options.preserveMerges == Options::Enabled &&
      (options.strategy == Options::MergeStrategy || squash))
    return tr("Preserve merges is available with the rebase strategy.");
  if (options.tag == Options::Disabled &&
      (!options.tagName.isEmpty() || options.sign == Options::Enabled))
    return tr("Enable tag creation before choosing a tag name or signing it.");
  if (options.sign == Options::Disabled && !options.signingKey.isEmpty())
    return tr("Enable tag signing before choosing a signing key.");
  if (options.tagName.startsWith('-') || options.signingKey.startsWith('-'))
    return tr("Tag names and signing keys must not start with a dash.");
  for (const auto &value : {options.message, options.tagName, options.signingKey,
                            options.tagMessage, options.squashMessage, options.mergeMessage,
                            options.updateMessage})
    if (value.contains(QChar::Null)) return tr("Finish options must not contain null characters.");
  return {};
}

QStringList GitFlow::operationArguments(const QString &topic,
                                      const QString &operation,
                                      const QString &name,
                                      const Options &options) {
  const QStringList topics{"feature", "release", "hotfix", "bugfix", "support"};
  const QStringList operations{"start", "finish", "update", "publish", "track",
                               "continue", "abort", "continueUpdate", "abortUpdate"};
  if (!topics.contains(topic) || !operations.contains(operation) ||
      name.startsWith('-') || name.contains(QChar::Null))
    return {};
  if (name.trimmed().isEmpty())
    return {};
  if (operation == "finish" && topic == "support") return {};
  if (operation == "abort") return {topic, "finish", "--abort", name};
  if (operation == "continueUpdate" || operation == "abortUpdate")
    return {topic, "update", operation == "continueUpdate" ? "--continue" : "--abort", name};
  QStringList args{topic, operation, name};
  if (operation == "continue") args = {topic, "finish", "--continue", name};
  if (operation == "start" && !options.startPoint.isEmpty()) {
    if (options.startPoint.startsWith('-') || options.startPoint.contains(QChar::Null)) return {};
    args << options.startPoint;
  }
  if (operation == "start") {
    if (options.startFetch < Options::Configured || options.startFetch > Options::Disabled) return {};
    if (options.startFetch != Options::Configured)
      args << (options.startFetch == Options::Enabled ? "--fetch" : "--no-fetch");
  }
  if (operation == "finish" || operation == "continue") {
    if (!finishOptionsError(options).isEmpty()) return {};
    // Finishing locally must not unexpectedly publish or remove remote refs.
    args << "--no-push" << "--no-pushtag" << "--keepremote" << "--no-fetch";
    args << (options.keep ? "--keeplocal" : "--no-keeplocal");
    switch (options.strategy) {
    case Options::ConfiguredStrategy:
      if (options.squash) args << "--squash";
      if (options.rebase) args << "--rebase";
      break;
    case Options::MergeStrategy: args << "--no-rebase" << "--no-squash"; break;
    case Options::RebaseStrategy: args << "--rebase" << "--no-squash"; break;
    case Options::SquashStrategy: args << "--squash" << "--no-rebase"; break;
    }
    switch (options.fastForward) {
    case Options::ConfiguredFastForward: break;
    case Options::AllowFastForward: args << "--ff"; break;
    case Options::MergeCommit: args << "--no-ff"; break;
    case Options::FastForwardOnly: args << "--ff-only"; break;
    }
    auto choice = [&](Options::Choice value, const QString &yes, const QString &no) {
      if (value != Options::Configured) args << (value == Options::Enabled ? yes : no);
    };
    choice(options.tag, "--tag", "--notag");
    choice(options.sign, "--sign", "--no-sign");
    choice(options.preserveMerges, "--preserve-merges", "--no-preserve-merges");
    auto text = [&](const QString &flag, const QString &value) { if (!value.isEmpty()) args << flag << value; };
    text("--tagname", options.tagName);
    text("--signingkey", options.signingKey);
    text("--message", options.tagMessage.isEmpty() ? options.message : options.tagMessage);
    text("--squash-message", options.squashMessage.isEmpty() ? options.message : options.squashMessage);
    text("--merge-message", options.mergeMessage);
    text("--update-message", options.updateMessage);
    if (options.keepWorktree) args << "--keep-worktree";
    if (options.skipHooks) args << "--no-verify";
  }
  if (operation == "update" && options.rebase) args << "--rebase";
  return args;
}

QString GitFlow::readGit(const QStringList &args, bool *ok) const {
  QProcess process;
  process.setWorkingDirectory(mWorkdir);
  process.start("git", args);
  process.closeWriteChannel();
  bool success = process.waitForFinished(5000) &&
                 process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
  if (ok)
    *ok = success;
  return QString::fromUtf8(success ? process.readAllStandardOutput()
                                 : process.readAllStandardError()).trimmed();
}

GitFlow::Configuration GitFlow::configuration() const {
  Configuration config;
  bool ok = false;
  QString output = readGit({"config", "--local", "--null", "--list"}, &ok);
  if (!ok) {
    config.error = output;
    return config;
  }
  QMap<QString, QString> values;
  for (const auto &entry : output.split(QChar::Null)) {
    int pos = entry.indexOf('\n');
    if (pos > 0)
      values.insert(entry.left(pos), entry.mid(pos + 1));
  }
  config.initialized = values.value("gitflow.initialized") == "true";
  config.featurePrefix = values.value("gitflow.branch.feature.prefix",
                                      values.value("gitflow.prefix.feature", "feature/"));
  config.releasePrefix = values.value("gitflow.branch.release.prefix",
                                      values.value("gitflow.prefix.release", "release/"));
  config.hotfixPrefix = values.value("gitflow.branch.hotfix.prefix",
                                     values.value("gitflow.prefix.hotfix", "hotfix/"));
  config.supportPrefix = values.value("gitflow.branch.support.prefix",
                                      values.value("gitflow.prefix.support", "support/"));
  config.tagPrefix = values.value("gitflow.tagprefix", values.value("gitflow.prefix.versiontag"));
  config.remote = values.value("gitflow.origin", "origin");
  for (auto it = values.cbegin(); it != values.cend(); ++it) {
    if (!it.key().startsWith("gitflow.branch.") || !it.key().endsWith(".type"))
      continue;
    QString name = it.key().mid(15);
    name.chop(5);
    if (it.value() == "topic")
      config.topics << name;
    else if (it.value() == "base") {
      if (values.contains("gitflow.branch." + name + ".parent"))
        config.develop = name;
      else
        config.main = name;
    }
  }
  // Legacy AVH repositories are imported by git-flow-next on the next command.
  if (!config.initialized && values.contains("gitflow.branch.master")) {
    config.initialized = true;
    config.main = values.value("gitflow.branch.master");
    config.develop = values.value("gitflow.branch.develop");
    config.topics = {"feature", "release", "hotfix"};
  }
  return config;
}

QStringList GitFlow::branches(const QString &topic) const {
  bool ok = false;
  QString prefix = topicPrefix(topic, &ok);
  if (!ok || prefix.isEmpty())
    return {};
  QStringList result;
  for (const QString &name : readGit({"for-each-ref", "--format=%(refname:short)",
                                     "refs/heads/"}).split('\n', Qt::SkipEmptyParts)) {
    if (name.startsWith(prefix))
      result << name.mid(prefix.size());
  }
  return result;
}

QStringList GitFlow::trackableBranches(const QString &topic) const {
  bool ok = false;
  const auto prefix = topicPrefix(topic, &ok);
  if (!ok || prefix.isEmpty()) return {};
  const auto remote = configuration().remote;
  if (remote.isEmpty()) return {};
  const auto localRefs = readGit({"for-each-ref", "--format=%(refname)", "refs/heads/"}, &ok);
  if (!ok) return {};
  const auto localList = localRefs.split('\n', Qt::SkipEmptyParts);
  const QSet<QString> local(localList.begin(), localList.end());
  const auto remoteRoot = "refs/remotes/" + remote + '/';
  const auto refs = readGit({"for-each-ref", "--format=%(refname)%00%(symref)", remoteRoot}, &ok);
  if (!ok) return {};
  QStringList names;
  for (const auto &record : refs.split('\n', Qt::SkipEmptyParts)) {
    const auto fields = record.split(QChar::Null);
    if (fields.size() != 2 || !fields[1].isEmpty()) continue;
    const auto full = fields[0];
    const auto stem = remoteRoot + prefix;
    if (!full.startsWith(stem)) continue;
    const auto name = full.mid(stem.size());
    if (!name.isEmpty() && !local.contains("refs/heads/" + prefix + name)) names << name;
  }
  return names;
}

QString GitFlow::currentBranch() const {
  bool ok = false;
  QString branch = readGit({"symbolic-ref", "--quiet", "--short", "HEAD"}, &ok);
  return ok ? branch : QString();
}

QString GitFlow::currentName(const QString &topic) const {
  bool ok = false;
  auto prefix = topicPrefix(topic, &ok);
  auto branch = currentBranch();
  return ok && branch.startsWith(prefix) ? branch.mid(prefix.size()) : QString();
}

QStringList GitFlow::remotes() const {
  return readGit({"remote"}).split('\n', Qt::SkipEmptyParts);
}

QStringList GitFlow::startPoints() const {
  return readGit({"for-each-ref", "--format=%(refname)", "refs/heads/", "refs/tags/"})
      .split('\n', Qt::SkipEmptyParts);
}

QString GitFlow::topicPrefix(const QString &topic, bool *ok) const {
  bool found = false;
  auto prefix = readGit({"config", "--get", "gitflow.branch." + topic + ".prefix"}, &found);
  if (!found) prefix = readGit({"config", "--get", "gitflow.prefix." + topic}, &found);
  if (ok) *ok = found;
  return prefix;
}

QString GitFlow::gitPath(const QString &path) const {
  bool ok = false;
  auto value = readGit({"rev-parse", "--git-path", path}, &ok);
  return ok ? QDir(mWorkdir).absoluteFilePath(value) : QString();
}

GitFlow::Recovery GitFlow::recovery() const {
  Recovery state;
  auto path = gitPath("gitflow/state/merge.json");
  if (path.isEmpty()) return state;
  QFile file(path);
  if (!file.exists()) return state;
  if (!file.open(QIODevice::ReadOnly)) {
    state.error = tr("Cannot read pending Git Flow operation: %1").arg(file.errorString());
    return state;
  }
  QJsonParseError error;
  auto document = QJsonDocument::fromJson(file.readAll(), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    state.error = tr("Cannot read the Git Flow recovery journal: %1").arg(error.errorString());
    return state;
  }
  auto object = document.object();
  state.action = object.value("action").toString();
  state.topic = object.value("branchType").toString();
  state.parent = object.value("parentBranch").toString();
  state.strategy = object.value("mergeStrategy").toString();
  state.currentStep = object.value("currentStep").toString();
  if ((state.action != "finish" && state.action != "update") ||
      !QStringList{"feature", "release", "hotfix", "bugfix", "support"}.contains(state.topic)) {
    state.error = tr("The pending Git Flow operation is not supported by this version.");
    return state;
  }
  bool ok = false;
  auto prefix = topicPrefix(state.topic, &ok);
  state.branch = object.value("fullBranchName").toString();
  if (state.branch.isEmpty()) {
    state.branch = object.value("branchName").toString();
    if (!state.branch.startsWith(prefix)) state.branch.prepend(prefix);
  }
  if (!ok || !state.branch.startsWith(prefix) || state.branch.size() <= prefix.size() ||
      state.branch.contains(QChar::Null) || state.branch.mid(prefix.size()).startsWith('-')) {
    state.error = tr("The pending branch does not match the repository's Git Flow configuration.");
    return state;
  }
  state.name = state.branch.mid(prefix.size());
  state.source = state.action == "update" ? state.parent : state.branch;
  state.target = state.action == "update" ? state.branch : state.parent;
  if (state.action == "finish" && state.currentStep == "update_children") {
    state.source = state.parent;
    state.target = object.value("currentChildBranch").toString();
    if (state.target.isEmpty()) {
      state.error = tr("The pending Git Flow base-branch update has no target branch in its journal.");
      return state;
    }
    state.strategy = object.value("childStrategies").toObject().value(state.target).toString(state.strategy);
    state.completedBranches << state.parent;
    for (const auto &branch : object.value("updatedBranches").toArray()) {
      const auto name = branch.toString();
      if (!name.isEmpty() && !state.completedBranches.contains(name)) state.completedBranches << name;
    }
  }
  state.active = true;
  QFile saved(gitPath("git-manager/flow-recovery.json"));
  if (saved.open(QIODevice::ReadOnly)) {
    auto options = QJsonDocument::fromJson(saved.readAll()).object();
    if (options.value("action").toString() == state.action &&
        options.value("topic").toString() == state.topic &&
        options.value("branch").toString() == state.branch) {
      state.options.keep = options.value("keep").toBool(true);
      state.options.squash = options.value("squash").toBool(false);
      state.options.rebase = options.value("rebase").toBool(false);
      state.options.message = options.value("message").toString();
      state.options.strategy = static_cast<Options::Strategy>(options.value("strategy").toInt());
      state.options.fastForward = static_cast<Options::FastForward>(options.value("fastForward").toInt());
      state.options.tag = static_cast<Options::Choice>(options.value("tag").toInt());
      state.options.sign = static_cast<Options::Choice>(options.value("sign").toInt());
      state.options.preserveMerges = static_cast<Options::Choice>(options.value("preserveMerges").toInt());
      state.options.tagName = options.value("tagName").toString();
      state.options.signingKey = options.value("signingKey").toString();
      state.options.tagMessage = options.value("tagMessage").toString();
      state.options.squashMessage = options.value("squashMessage").toString();
      state.options.mergeMessage = options.value("mergeMessage").toString();
      state.options.updateMessage = options.value("updateMessage").toString();
      state.options.keepWorktree = options.value("keepWorktree").toBool(false);
      state.options.skipHooks = options.value("skipHooks").toBool(false);
      if (state.action == "finish") state.error = finishOptionsError(state.options);
      state.savedOptions = true;
    }
  }
  return state;
}

QStringList GitFlow::recoveryArguments(bool abort) const {
  auto state = recovery();
  if (!state.active || !state.error.isEmpty()) return {};
  QString operation = state.action == "update" ? (abort ? "abortUpdate" : "continueUpdate")
                                               : (abort ? "abort" : "continue");
  return operationArguments(state.topic, operation, state.name, state.options);
}

bool GitFlow::saveRecoveryOptions(const QStringList &args) {
  if (args.size() < 3 || (args[1] != "finish" && args[1] != "update")) return true;
  auto path = gitPath("git-manager/flow-recovery.json");
  if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) {
    emit output(tr("Cannot create the Git Manager recovery directory.\n"));
    return false;
  }
  auto prefix = topicPrefix(args[0]);
  auto name = args[2];
  auto branch = name.startsWith(prefix) ? name : prefix + name;
  auto text = [&](const QString &flag) {
    const auto index = args.indexOf(flag);
    return index >= 0 && index + 1 < args.size() ? args[index + 1] : QString();
  };
  auto choice = [&](const QString &yes, const QString &no) {
    return args.contains(yes) ? Options::Enabled : args.contains(no) ? Options::Disabled : Options::Configured;
  };
  const auto strategy = args.contains("--squash") ? Options::SquashStrategy
      : args.contains("--rebase") ? Options::RebaseStrategy
      : args.contains("--no-rebase") && args.contains("--no-squash") ? Options::MergeStrategy
      : Options::ConfiguredStrategy;
  const auto ff = args.contains("--ff-only") ? Options::FastForwardOnly
      : args.contains("--no-ff") ? Options::MergeCommit
      : args.contains("--ff") ? Options::AllowFastForward : Options::ConfiguredFastForward;
  const auto tagMessage = text("--message"), squashMessage = text("--squash-message");
  QJsonObject object{{"action", args[1]}, {"topic", args[0]}, {"branch", branch},
      {"keep", !args.contains("--no-keeplocal")}, {"squash", args.contains("--squash")},
      {"rebase", args.contains("--rebase")},
      {"message", tagMessage == squashMessage ? tagMessage : QString()},
      {"strategy", int(strategy)}, {"fastForward", int(ff)},
      {"tag", int(choice("--tag", "--notag"))}, {"sign", int(choice("--sign", "--no-sign"))},
      {"preserveMerges", int(choice("--preserve-merges", "--no-preserve-merges"))},
      {"tagName", text("--tagname")}, {"signingKey", text("--signingkey")},
      {"tagMessage", tagMessage}, {"squashMessage", squashMessage},
      {"mergeMessage", text("--merge-message")}, {"updateMessage", text("--update-message")},
      {"keepWorktree", args.contains("--keep-worktree")}, {"skipHooks", args.contains("--no-verify")}};
  QSaveFile file(path);
  auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
    emit output(tr("Cannot save Git Flow completion options: %1\n").arg(file.errorString()));
    return false;
  }
  return true;
}

bool GitFlow::isRunning() const { return mRunning; }

bool GitFlow::run(const QStringList &arguments, const QString &initialRemote) {
  if (mRunning || arguments.isEmpty())
    return false;
  if (version().isEmpty()) {
    emit output(tr("git-flow-next is unavailable. Run scripts/setup-git-flow.sh "
                   "or set GIT_MANAGER_GIT_FLOW to its executable.\n"));
    return false;
  }
  bool ok = false;
  QString common = readGit({"rev-parse", "--git-common-dir"}, &ok);
  if (!ok) {
    emit output(common + '\n');
    return false;
  }
  mLock = std::make_unique<QLockFile>(
      QDir(QDir(mWorkdir).absoluteFilePath(common)).filePath("git-manager-flow.lock"));
  if (!mLock->tryLock()) {
    emit output(tr("Another Git Manager window is running Git Flow for this repository.\n"));
    mLock.reset();
    return false;
  }
  QStringList effective = arguments;
  auto state = recovery();
  if (!state.error.isEmpty()) {
    emit output(state.error + '\n');
    mLock.reset();
    return false;
  }
  if (state.active) {
    bool abort = arguments.contains("--abort");
    if (arguments.size() < 4 || arguments[0] != state.topic || arguments[1] != state.action ||
        (!abort && !arguments.contains("--continue")) ||
        (!arguments.mid(2).contains(state.name) && !arguments.mid(2).contains(state.branch))) {
      emit output(tr("Continue or abort the pending %1 of %2 before starting another Git Flow operation.\n")
                      .arg(state.action, state.branch));
      mLock.reset();
      return false;
    }
    effective = recoveryArguments(abort);
  } else if (!saveRecoveryOptions(arguments)) {
    mLock.reset();
    return false;
  }
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("GIT_TERMINAL_PROMPT", "0");
  env.insert("GIT_EDITOR", "true");
  env.insert("GIT_MERGE_AUTOEDIT", "no");
  mProcess.setProcessEnvironment(env);
  mInitialRemote = arguments.first() == "init" ? initialRemote : QString();
  emit output("$ git flow " + effective.join(' ') + '\n');
  mRunning = true;
  mProcess.start(executable(), effective);
  mProcess.closeWriteChannel();
  return true;
}

void GitFlow::complete(bool success) {
  if (!mRunning)
    return;
  mRunning = false;
  auto state = recovery();
  if (!state.active && state.error.isEmpty()) QFile::remove(gitPath("git-manager/flow-recovery.json"));
  mLock.reset();
  emit finished(success);
}
} // namespace git
