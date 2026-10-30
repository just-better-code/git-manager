// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef GIT_MANAGER_GITFLOW_H
#define GIT_MANAGER_GITFLOW_H

#include <QObject>
#include <QProcess>
#include <QLockFile>
#include <QJsonObject>
#include <memory>

namespace git {

// The git-flow-next engine owns merge sequencing and conflict recovery.
// Arguments are passed directly to QProcess; no shell evaluates branch names.
class GitFlow : public QObject {
  Q_OBJECT
public:
  struct Configuration {
    bool initialized = false;
    QString main = "main";
    QString develop = "develop";
    QStringList topics;
    QString error;
    QString featurePrefix = "feature/";
    QString releasePrefix = "release/";
    QString hotfixPrefix = "hotfix/";
    QString supportPrefix = "support/";
    QString tagPrefix;
    QString remote = "origin";
  };
  struct Options {
    enum Choice { Configured, Enabled, Disabled };
    enum Strategy { ConfiguredStrategy, MergeStrategy, RebaseStrategy, SquashStrategy };
    enum FastForward { ConfiguredFastForward, AllowFastForward, MergeCommit, FastForwardOnly };
    bool keep = true;
    bool squash = false;
    bool rebase = false;
    QString message;
    QString startPoint;
    Strategy strategy = ConfiguredStrategy;
    FastForward fastForward = ConfiguredFastForward;
    Choice tag = Configured, sign = Configured, preserveMerges = Configured;
    Choice startFetch = Configured;
    Choice updateFetch = Disabled, finishFetch = Disabled;
    Strategy updateStrategy = ConfiguredStrategy;
    bool deleteRemote = false;
    QString tagName, signingKey, tagMessage, squashMessage, mergeMessage, updateMessage;
    bool keepWorktree = false;
    bool skipHooks = false;
  };
  struct Recovery {
    bool active = false;
    QString action, topic, branch, name, parent, strategy, error;
    QString currentStep, source, target;
    QStringList completedBranches;
    Options options;
    bool savedOptions = false;
  };

  explicit GitFlow(const QString &workdir, QObject *parent = nullptr);
  ~GitFlow() override;
  static QString executable();
  static QString version();
  static QStringList initializeArguments(bool simplified, const QString &main,
                                         const QString &develop,
                                         const Configuration &naming,
                                         bool reconfigure = false);
  static QStringList operationArguments(const QString &topic,
                                        const QString &operation,
                                        const QString &name,
                                        const Options &options);
  static QString finishOptionsError(const Options &options);
  Configuration configuration() const;
  QStringList branches(const QString &topic) const;
  QStringList trackableBranches(const QString &topic) const;
  QString currentName(const QString &topic) const;
  QString currentBranch() const;
  QStringList remotes() const;
  QStringList startPoints() const;
  Recovery recovery() const;
  QStringList recoveryArguments(bool abort = false) const;
  bool isRunning() const;
  bool run(const QStringList &arguments, const QString &initialRemote = QString());

signals:
  void output(const QString &text);
  void finished(bool success);

private:
  QString readGit(const QStringList &arguments, bool *ok = nullptr) const;
  QString gitPath(const QString &path) const;
  QString topicPrefix(const QString &topic, bool *ok = nullptr) const;
  bool saveRecoveryOptions(const QStringList &arguments);
  bool writeRecoveryOptions(const QJsonObject &object);
  void startProcess(const QString &program, const QStringList &arguments);
  void startEngine();
  void startRemoteProbe();
  void startRemoteCleanup();
  void processFinished(bool success);
  bool prepareParentFetch();
  bool fastForwardFetchedParent();
  bool validateFetchedRebase();
  bool reconcileFetchedUpstream();
  void finishUpstreamMerge();
  void complete(bool success);
  QString mWorkdir;
  QProcess mProcess;
  std::unique_ptr<QLockFile> mLock;
  bool mRunning = false;
  QString mInitialRemote;
  enum Phase { Engine, Fetch, UpstreamMerge, RemoteProbe, RemoteCleanup } mPhase = Engine;
  QStringList mEngineArguments;
  QString mProcessOutput;
  QJsonObject mSavedOptions;
  bool mDeleteRemote = false, mAborting = false;
  QString mFetchParent, mFetchParentId, mFetchSource, mFetchHead;
  QString mFetchBranch, mFetchUpstream, mFetchBranchRemote, mFetchBranchMerge;
};
} // namespace git
#endif
