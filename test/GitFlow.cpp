// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/GitFlow.h"
#include <QFile>
#include <QProcess>
#include <QSignalSpy>

class TestGitFlow : public QObject {
  Q_OBJECT
private:
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(path);
    process.start("git", args);
    process.closeWriteChannel();
    if (!process.waitForFinished(10000) || process.exitCode())
      qFatal("git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void init(const QString &path) {
    git(path, {"init", "-b", "main"});
    git(path, {"config", "user.name", "Git Manager Test"});
    git(path, {"config", "user.email", "test@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"});
    write(path, "file.txt", "initial\n");
    git(path, {"add", "file.txt"});
    git(path, {"commit", "-m", "Initial"});
  }
  static void write(const QString &path, const QString &name, const QByteArray &contents) {
    QFile file(QDir(path).filePath(name));
    if (!file.open(QIODevice::WriteOnly)) qFatal("Cannot write fixture");
    file.write(contents);
  }
  static bool run(git::GitFlow &flow, const QStringList &args, const QString &remote = QString()) {
    QSignalSpy finished(&flow, &git::GitFlow::finished);
    QString output;
    auto connection = connect(&flow, &git::GitFlow::output, &flow,
                               [&output](const QString &text) { output += text; });
    bool success = flow.run(args, remote) && finished.wait(30000) &&
                   finished.first().first().toBool();
    disconnect(connection);
    if (!success) qInfo().noquote() << output;
    return success;
  }
private slots:
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      QString path = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(path).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", path.toUtf8());
    }
  }
  void rejectsOptionInjection() {
    git::GitFlow::Options options;
    QVERIFY(git::GitFlow::operationArguments("feature", "start", "--force", options).isEmpty());
    QVERIFY(git::GitFlow::operationArguments("unexpected", "finish", "name", options).isEmpty());
    options.startPoint = "--force";
    QVERIFY(git::GitFlow::operationArguments("support", "start", "1.x", options).isEmpty());
  }
  void explicitFetchMergeAndRemoteCleanup_data() { featureRoundTrip_data(); }
  void fetchedFeatureConflictResumesParentAfterReopen_data() {
    QTest::addColumn<bool>("abort");
    QTest::newRow("continue") << false; QTest::newRow("abort") << true;
  }
  void fetchedRebaseRefusesPublishedRewriteBeforeLocalRefChanges() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir local, remote, peer; init(local.path());
    git(remote.path(), {"init", "--bare", "-b", "main"}); git(local.path(), {"remote", "add", "team", remote.path()});
    git::GitFlow flow(local.path()); QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", "main", {}), "team"));
    git(local.path(), {"push", "team", "--all"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "published", {})));
    write(local.path(), "feature.txt", "published\n"); git(local.path(), {"add", "."}); git(local.path(), {"commit", "-m", "Published feature"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "publish", "published", {})));
    git(peer.path(), {"clone", remote.path(), "."});
    write(peer.path(), "parent.txt", "remote parent\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "user.name=Remote", "-c", "user.email=remote@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "Parent"}); git(peer.path(), {"push"});
    const auto refs = git(local.path(), {"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads"});
    const auto index = git(local.path(), {"ls-files", "--stage"});
    git::GitFlow::Options options; options.updateFetch = git::GitFlow::Options::Enabled; options.updateStrategy = git::GitFlow::Options::RebaseStrategy;
    QString output; connect(&flow, &git::GitFlow::output, &flow, [&output](const QString &text) { output += text; });
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "published", options)));
    QVERIFY(output.contains("Select 'Merge the parent branch'"));
    QCOMPARE(git(local.path(), {"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads"}), refs);
    QCOMPARE(git(local.path(), {"ls-files", "--stage"}), index);
    QCOMPARE(git(local.path(), {"status", "--porcelain"}), QByteArray());
    QVERIFY(!flow.recovery().active);
  }
  void fetchedFeatureConflictResumesParentAfterReopen() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, abort); QTemporaryDir local, remote, peer;
    init(local.path()); git(remote.path(), {"init", "--bare", "-b", "main"});
    git(local.path(), {"remote", "add", "team", remote.path()});
    git::GitFlow flow(local.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", "main", {}), "team"));
    git(local.path(), {"push", "team", "--all"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "recovery", {})));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "publish", "recovery", {})));
    git(peer.path(), {"clone", "--branch", "feature/recovery", remote.path(), "."});
    git(peer.path(), {"config", "user.name", "Remote Test"}); git(peer.path(), {"config", "user.email", "remote@example.invalid"});
    write(peer.path(), "file.txt", "remote\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "commit.gpgsign=false", "commit", "-m", "Remote"}); git(peer.path(), {"push"});
    const auto upstream = git(peer.path(), {"rev-parse", "HEAD"});
    git(peer.path(), {"checkout", "main"}); write(peer.path(), "parent.txt", "parent\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "commit.gpgsign=false", "commit", "-m", "Parent"}); git(peer.path(), {"push"});
    const auto parent = git(peer.path(), {"rev-parse", "HEAD"});
    write(local.path(), "file.txt", "local\n"); git(local.path(), {"add", "."}); git(local.path(), {"commit", "-m", "Local"});
    const auto before = git(local.path(), {"rev-parse", "HEAD"});
    git::GitFlow::Options options; options.updateFetch = git::GitFlow::Options::Enabled;
    options.updateStrategy = git::GitFlow::Options::MergeStrategy;
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "recovery", options)));
    QCOMPARE(flow.recovery().currentStep, QString("upstream_merge"));
    git::GitFlow reopened(local.path()); QVERIFY(reopened.recovery().active);
    if (!abort) { write(local.path(), "file.txt", "resolved\n"); git(local.path(), {"add", "file.txt"}); }
    QVERIFY(run(reopened, reopened.recoveryArguments(abort)));
    QVERIFY(!reopened.recovery().active);
    if (abort) QCOMPARE(git(local.path(), {"rev-parse", "HEAD"}), before);
    else {
      git(local.path(), {"merge-base", "--is-ancestor", QString::fromLatin1(upstream), "HEAD"});
      git(local.path(), {"merge-base", "--is-ancestor", QString::fromLatin1(parent), "HEAD"});
      QCOMPARE(git(local.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent"));
      QCOMPARE(git(local.path(), {"show", "HEAD:file.txt"}), QByteArray("resolved"));
      git(local.path(), {"push"});
    }
  }
  void explicitFetchMergeAndRemoteCleanup() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, light); QTemporaryDir directory, remote, peer;
    init(directory.path()); git(remote.path(), {"init", "--bare", "-b", "main"});
    git(directory.path(), {"remote", "add", "team", remote.path()});
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "main", "develop", {}), "team"));
    const auto parent = light ? QString("main") : QString("develop");
    git(directory.path(), {"push", "team", "--all"});
    const auto base = git(directory.path(), {"rev-parse", parent});
    git::GitFlow::Options options; options.startPoint = QString::fromLatin1(base); options.startFetch = git::GitFlow::Options::Disabled;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "review", options)));
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), base);
    write(directory.path(), "feature.txt", "feature\n"); git(directory.path(), {"add", "."}); git(directory.path(), {"commit", "-m", "Feature"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "publish", "review", {})));
    git(directory.path(), {"checkout", parent}); write(directory.path(), "parent.txt", "parent\n");
    git(directory.path(), {"add", "."}); git(directory.path(), {"commit", "-m", "Parent"});
    const auto parentId = git(directory.path(), {"rev-parse", "HEAD"});
    git(directory.path(), {"push", "team", parent});
    git(peer.path(), {"clone", "--branch", parent, remote.path(), "."});
    git(peer.path(), {"config", "user.name", "Remote Parent"}); git(peer.path(), {"config", "user.email", "remote@example.invalid"});
    write(peer.path(), "remote-parent.txt", "fetched remote parent\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "commit.gpgsign=false", "commit", "-m", "Remote parent advance"}); git(peer.path(), {"push"});
    const auto remoteAdvance = git(peer.path(), {"rev-parse", "HEAD"});
    git(peer.path(), {"checkout", "feature/review"});
    write(peer.path(), "remote-feature.txt", "remote feature\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"commit", "-m", "Remote feature advance"}); git(peer.path(), {"push"});
    const auto remoteFeature = git(peer.path(), {"rev-parse", "HEAD"});
    git(remote.path(), {"update-ref", "refs/heads/fetch-proof", QString::fromLatin1(base)});
    git(directory.path(), {"checkout", "feature/review"});
    write(directory.path(), "local-feature.txt", "local feature\n"); git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Local feature divergence"});
    git(directory.path(), {"config", "gitflow.branch.feature.downstreamstrategy", "rebase"});
    options.updateFetch = git::GitFlow::Options::Enabled; options.updateStrategy = git::GitFlow::Options::MergeStrategy;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "update", "review", options)));
    QCOMPARE(git(directory.path(), {"rev-list", "--parents", "-n1", "HEAD"}).split(' ').size(), 3);
    QCOMPARE(git(directory.path(), {"rev-parse", "refs/remotes/team/fetch-proof"}), base);
    QCOMPARE(git(directory.path(), {"config", "gitflow.branch.feature.downstreamstrategy"}), QByteArray("rebase"));
    QCOMPARE(git(directory.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent"));
    QCOMPARE(git(directory.path(), {"show", "HEAD:remote-parent.txt"}), QByteArray("fetched remote parent"));
    QCOMPARE(git(directory.path(), {"show", "HEAD:remote-feature.txt"}), QByteArray("remote feature"));
    git(directory.path(), {"merge-base", "--is-ancestor", QString::fromLatin1(remoteFeature), "HEAD"});
    QCOMPARE(git(directory.path(), {"rev-parse", parent}), remoteAdvance);
    const auto remoteParent = git(remote.path(), {"rev-parse", parent});
    options.keep = false; options.finishFetch = git::GitFlow::Options::Enabled; options.deleteRemote = true;
    options.strategy = git::GitFlow::Options::MergeStrategy;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "finish", "review", options)));
    QVERIFY(git(remote.path(), {"for-each-ref", "refs/heads/feature/review"}).isEmpty());
    QCOMPARE(git(remote.path(), {"rev-parse", parent}), remoteParent);
    git(directory.path(), {"merge-base", "--is-ancestor", QString::fromLatin1(parentId), parent});
    QCOMPARE(git(directory.path(), {"show", parent + ":feature.txt"}), QByteArray("feature"));
    QVERIFY(!flow.recovery().active);
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "offline", {})));
    const auto before = git(directory.path(), {"rev-parse", "HEAD"});
    git(directory.path(), {"push", "team", parent}); git(peer.path(), {"checkout", parent}); git(peer.path(), {"pull", "--ff-only"});
    write(peer.path(), "remote-parent.txt", "second remote parent\n"); git(peer.path(), {"-c", "commit.gpgsign=false", "commit", "-am", "Remote advances again"}); git(peer.path(), {"push"});
    QTemporaryDir linked; const auto linkedPath = linked.filePath("parent");
    git(directory.path(), {"worktree", "add", linkedPath, parent});
    const auto parentBeforeRefusal = git(directory.path(), {"rev-parse", parent});
    const auto indexBeforeRefusal = git(directory.path(), {"ls-files", "--stage"});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "offline", options)));
    QCOMPARE(git(directory.path(), {"rev-parse", parent}), parentBeforeRefusal);
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), before); QCOMPARE(git(directory.path(), {"ls-files", "--stage"}), indexBeforeRefusal);
    write(linkedPath, "local-only.txt", "local divergence\n"); git(linkedPath, {"add", "."}); git(linkedPath, {"commit", "-m", "Local divergence"});
    const auto diverged = git(directory.path(), {"rev-parse", parent});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "offline", options)));
    QCOMPARE(git(directory.path(), {"rev-parse", parent}), diverged); QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), before);
    QCOMPARE(git(directory.path(), {"ls-files", "--stage"}), indexBeforeRefusal);
    git(directory.path(), {"remote", "set-url", "team", remote.filePath("missing.git")});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "offline", options)));
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), before);
    QCOMPARE(flow.currentBranch(), QString("feature/offline")); QVERIFY(!flow.recovery().active);
  }
  void remoteCleanupSurvivesConflictWithoutDeletingChangedRemote_data() {
    QTest::addColumn<bool>("abort"); QTest::addColumn<bool>("changedRemote");
    QTest::newRow("continue removes original remote") << false << false;
    QTest::newRow("continue with changed remote") << false << true;
    QTest::newRow("abort keeps remote") << true << false;
  }
  void remoteCleanupSurvivesConflictWithoutDeletingChangedRemote() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, abort); QFETCH(bool, changedRemote); QTemporaryDir directory, remote;
    init(directory.path()); git(remote.path(), {"init", "--bare", "-b", "main"});
    git(directory.path(), {"remote", "add", "team", remote.path()}); git(directory.path(), {"push", "team", "main"});
    git::GitFlow flow(directory.path()); QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", "", {}), "team"));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "conflict", {})));
    write(directory.path(), "file.txt", "feature\n"); git(directory.path(), {"commit", "-am", "Feature"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "publish", "conflict", {})));
    const auto remoteBefore = git(remote.path(), {"rev-parse", "feature/conflict"});
    git(directory.path(), {"checkout", "main"}); write(directory.path(), "file.txt", "parent\n"); git(directory.path(), {"commit", "-am", "Parent"});
    const auto parentId = git(directory.path(), {"rev-parse", "HEAD"}); git(directory.path(), {"checkout", "feature/conflict"});
    git::GitFlow::Options options; options.keep = false; options.deleteRemote = true;
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "finish", "conflict", options)));
    QCOMPARE(git(remote.path(), {"rev-parse", "feature/conflict"}), remoteBefore);
    git::GitFlow reopened(directory.path()); QVERIFY(reopened.recovery().options.deleteRemote);
    const auto args = reopened.recoveryArguments(abort);
    if (!abort) for (const auto &flag : {"--no-push", "--no-pushtag", "--keepremote", "--no-fetch"}) QVERIFY(args.contains(flag));
    if (abort) {
      QVERIFY(run(reopened, args)); QCOMPARE(git(remote.path(), {"rev-parse", "feature/conflict"}), remoteBefore);
    } else if (changedRemote) {
      git(directory.path(), {"push", "team", QString::fromLatin1(parentId) + ":refs/heads/lease-proof"});
      git(remote.path(), {"update-ref", "refs/heads/feature/conflict", QString::fromLatin1(parentId)});
      write(directory.path(), "file.txt", "resolved\n"); git(directory.path(), {"add", "file.txt"});
      QVERIFY(!run(reopened, args));
      QCOMPARE(reopened.recovery().currentStep, QString("remote_cleanup"));
      QCOMPARE(git(remote.path(), {"rev-parse", "feature/conflict"}), parentId);
      QCOMPARE(git(directory.path(), {"show", "main:file.txt"}), QByteArray("resolved"));
      QVERIFY(run(reopened, reopened.recoveryArguments(true)));
      QCOMPARE(git(remote.path(), {"rev-parse", "feature/conflict"}), parentId); QVERIFY(!reopened.recovery().active);
    } else {
      write(directory.path(), "file.txt", "resolved\n"); git(directory.path(), {"add", "file.txt"});
      QVERIFY(run(reopened, args));
      QVERIFY(git(remote.path(), {"for-each-ref", "refs/heads/feature/conflict"}).isEmpty());
      QCOMPARE(git(directory.path(), {"show", "main:file.txt"}), QByteArray("resolved")); QVERIFY(!reopened.recovery().active);
    }
  }
  void featureRoundTrip_data() {
    QTest::addColumn<bool>("light");
    QTest::newRow("full") << false;
    QTest::newRow("light") << true;
  }
  void featureRoundTrip() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, light);
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    git::GitFlow::Configuration naming;
    naming.featurePrefix = "personal/";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "main", "develop", naming)));
    auto configuration = flow.configuration();
    QVERIFY(configuration.initialized);
    QCOMPARE(configuration.featurePrefix, "personal/");
    QCOMPARE(configuration.topics.contains("release"), !light);
    git::GitFlow::Options options;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "example", options)));
    QCOMPARE(flow.currentBranch(), "personal/example");
    QCOMPARE(flow.branches("feature"), QStringList{"example"});
    write(directory.path(), "feature.txt", "feature content\n");
    git(directory.path(), {"add", "feature.txt"});
    git(directory.path(), {"commit", "-m", "Feature"});
    options.keep = false;
    options.message = "Feature completed";
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "finish", "example", options)));
    QString parent = light ? "main" : "develop";
    QCOMPARE(git(directory.path(), {"show", parent + ":feature.txt"}), QByteArray("feature content"));
    QVERIFY(!flow.branches("feature").contains("example"));
  }
  void releaseAndHotfix() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    git::GitFlow::Configuration naming;
    naming.tagPrefix = "v";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    git::GitFlow::Options options;
    options.message = "Release version";
    for (const auto &type : {"release", "hotfix"}) {
      QString version = QString(type) == "release" ? "1.0.0" : "1.0.1";
      QVERIFY(run(flow, git::GitFlow::operationArguments(type, "start", version, options)));
      write(directory.path(), QString(type) + ".txt", version.toUtf8());
      git(directory.path(), {"add", "."});
      git(directory.path(), {"commit", "-m", version});
      QVERIFY(run(flow, git::GitFlow::operationArguments(type, "finish", version, options)));
      QCOMPARE(git(directory.path(), {"show", "main:" + QString(type) + ".txt"}), version.toUtf8());
      QCOMPARE(git(directory.path(), {"show", "develop:" + QString(type) + ".txt"}), version.toUtf8());
      QVERIFY(git(directory.path(), {"tag", "--list", "v" + version}).contains(version.toUtf8()));
    }
  }
  void dirtyWorktreeIsPreserved() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", {})));
    write(directory.path(), "file.txt", "uncommitted work\n");
    git::GitFlow::Options options;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "dirty", options)));
    QCOMPARE(flow.currentBranch(), "feature/dirty");
    QFile file(QDir(directory.path()).filePath("file.txt"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("uncommitted work\n"));
  }
  void conflictRecovery_data() {
    QTest::addColumn<bool>("abort");
    QTest::newRow("abort") << true;
    QTest::newRow("continue") << false;
  }
  void conflictRecovery() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, abort);
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", {})));
    git::GitFlow::Options options;
    options.keep = false;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "conflict", options)));
    write(directory.path(), "file.txt", "feature\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Feature change"});
    git(directory.path(), {"checkout", "develop"});
    write(directory.path(), "file.txt", "develop\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Develop change"});
    git(directory.path(), {"checkout", "feature/conflict"});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "finish", "conflict", options)));
    auto pending = flow.recovery();
    QVERIFY(pending.active && pending.savedOptions);
    QCOMPARE(pending.action, QString("finish"));
    QCOMPARE(pending.name, QString("conflict"));
    QVERIFY(!pending.options.keep);
    QVERIFY(!git(directory.path(), {"diff", "--name-only", "--diff-filter=U"}).isEmpty());
    if (abort) {
      QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "abort", "conflict", options)));
      QCOMPARE(flow.currentBranch(), "feature/conflict");
      QCOMPARE(git(directory.path(), {"show", "HEAD:file.txt"}), QByteArray("feature"));
    } else {
      write(directory.path(), "file.txt", "resolved\n");
      git(directory.path(), {"add", "file.txt"});
      QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "continue", "conflict", options)));
      QCOMPARE(git(directory.path(), {"show", "develop:file.txt"}), QByteArray("resolved"));
      QVERIFY(!flow.branches("feature").contains("conflict"));
    }
    QVERIFY(git(directory.path(), {"status", "--porcelain"}).isEmpty());
    QVERIFY(!flow.recovery().active);
  }
  void publishAndTrackLocalRemote() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory, remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    init(directory.path());
    git(directory.path(), {"remote", "add", "team", remote.path()});
    git(directory.path(), {"push", "-u", "team", "main"});
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "main", "", {}), "team"));
    QCOMPARE(flow.configuration().remote, "team");
    git::GitFlow::Options options;
    git(directory.path(), {"config", "branch.autoSetupMerge", "inherit"});
    git(directory.path(), {"config", "branch.autoSetupRebase", "always"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "shared", options)));
    QVERIFY(git(directory.path(), {"for-each-ref", "--format=%(upstream)", "refs/heads/feature/shared"}).isEmpty());
    QCOMPARE(git(directory.path(), {"config", "branch.autoSetupMerge"}), QByteArray("inherit"));
    QCOMPARE(git(directory.path(), {"config", "branch.autoSetupRebase"}), QByteArray("always"));
    write(directory.path(), "shared.txt", "shared content\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Shared feature"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "publish", "shared", options)));
    QCOMPARE(git(directory.path(), {"rev-parse", "--abbrev-ref", "@{upstream}"}), QByteArray("team/feature/shared"));
    git(peer.path(), {"clone", "--branch", "main", remote.path(), "."});
    git(peer.path(), {"config", "user.name", "Peer"});
    git(peer.path(), {"config", "user.email", "peer@example.invalid"});
    git::GitFlow peerFlow(peer.path());
    QVERIFY(run(peerFlow, git::GitFlow::initializeArguments(true, "main", "", {})));
    QVERIFY(run(peerFlow, git::GitFlow::operationArguments("feature", "track", "shared", options)));
    QCOMPARE(peerFlow.currentBranch(), "feature/shared");
    QCOMPARE(git(peer.path(), {"rev-parse", "--abbrev-ref", "@{upstream}"}), QByteArray("origin/feature/shared"));
    QCOMPARE(git(peer.path(), {"show", "HEAD:shared.txt"}), QByteArray("shared content"));
  }
  void integrateParent_data() { featureRoundTrip_data(); }
  void integrateParent() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, light);
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "main", "develop", {})));
    git::GitFlow::Options options;
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "integrate", options)));
    write(directory.path(), "feature.txt", "feature\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Feature"});
    QString parent = light ? "main" : "develop";
    git(directory.path(), {"checkout", parent});
    write(directory.path(), "parent.txt", "parent\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Parent advanced"});
    git(directory.path(), {"checkout", "feature/integrate"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "update", "integrate", options)));
    QCOMPARE(flow.currentBranch(), "feature/integrate");
    QCOMPARE(git(directory.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent"));
    QCOMPARE(git(directory.path(), {"show", "HEAD:feature.txt"}), QByteArray("feature"));
    git(directory.path(), {"merge-base", "--is-ancestor", parent, "HEAD"});
  }
  void updateConflictRecovery_data() {
    QTest::addColumn<bool>("light");
    QTest::addColumn<bool>("rebase");
    QTest::addColumn<bool>("abort");
    for (bool light : {false, true}) for (bool rebase : {false, true}) for (bool abort : {false, true})
      QTest::newRow(qPrintable(QString("%1-%2-%3").arg(light ? "light" : "full")
          .arg(rebase ? "rebase" : "merge").arg(abort ? "abort" : "continue"))) << light << rebase << abort;
  }
  void updateConflictRecovery() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QFETCH(bool, light);
    QFETCH(bool, rebase);
    QFETCH(bool, abort);
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    git::GitFlow::Configuration naming;
    naming.featurePrefix = "topics/";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "main", "develop", naming)));
    git(directory.path(), {"config", "gitflow.branch.feature.downstreamstrategy", "merge"});
    git::GitFlow::Options options;
    options.rebase = rebase;
    QString name = "team/recover", branch = "topics/" + name, parent = light ? "main" : "develop";
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", name, options)));
    write(directory.path(), "file.txt", "topic\n");
    git(directory.path(), {"commit", "-am", "Topic"});
    auto topicBefore = git(directory.path(), {"rev-parse", "HEAD"});
    git(directory.path(), {"checkout", parent});
    write(directory.path(), "file.txt", "parent\n");
    git(directory.path(), {"commit", "-am", "Parent"});
    auto parentBefore = git(directory.path(), {"rev-parse", "HEAD"});
    git(directory.path(), {"checkout", branch});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", name, options)));
    git::GitFlow reopened(directory.path());
    auto pending = reopened.recovery();
    QVERIFY(pending.active && pending.savedOptions);
    QCOMPARE(pending.action, QString("update"));
    QCOMPARE(pending.name, name);
    QCOMPARE(pending.branch, branch);
    QCOMPARE(pending.parent, parent);
    QCOMPARE(pending.strategy, QString(rebase ? "rebase" : "merge"));
    if (rebase) QVERIFY(reopened.currentBranch().isEmpty());
    auto head = git(directory.path(), {"rev-parse", "HEAD"});
    QVERIFY(!run(reopened, git::GitFlow::operationArguments("feature", "start", "another", {})));
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), head);
    if (abort) {
      QVERIFY(run(reopened, reopened.recoveryArguments(true)));
      QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), topicBefore);
      QCOMPARE(git(directory.path(), {"show", "HEAD:file.txt"}), QByteArray("topic"));
    } else {
      write(directory.path(), "file.txt", "resolved\n");
      git(directory.path(), {"add", "file.txt"});
      QVERIFY(run(reopened, reopened.recoveryArguments()));
      QCOMPARE(git(directory.path(), {"show", "HEAD:file.txt"}), QByteArray("resolved"));
      git(directory.path(), {"merge-base", "--is-ancestor", QString::fromLatin1(parentBefore), "HEAD"});
    }
    QCOMPARE(reopened.currentBranch(), branch);
    QCOMPARE(git(directory.path(), {"rev-parse", parent}), parentBefore);
    QVERIFY(git(directory.path(), {"status", "--porcelain"}).isEmpty());
    QVERIFY(!reopened.recovery().active);
    QVERIFY(reopened.recoveryArguments().isEmpty());
  }
  void supportBranchUsesSelectedRelease() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory, remote, peer;
    init(directory.path());
    auto release = git(directory.path(), {"rev-parse", "HEAD"});
    git(directory.path(), {"tag", "v1.0"});
    write(directory.path(), "later.txt", "later main\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Later main"});
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(directory.path(), {"remote", "add", "origin", remote.path()});
    git::GitFlow flow(directory.path());
    git::GitFlow::Configuration naming;
    naming.supportPrefix = "maintenance/";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    auto main = git(directory.path(), {"rev-parse", "main"});
    git(directory.path(), {"push", "-u", "origin", "main", "develop"});
    git::GitFlow::Options options;
    options.startPoint = "refs/tags/v1.0";
    QVERIFY(flow.startPoints().contains(options.startPoint));
    QVERIFY(run(flow, git::GitFlow::operationArguments("support", "start", "1.x", options)));
    QCOMPARE(flow.currentBranch(), "maintenance/1.x");
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), release);
    QVERIFY(!git(directory.path(), {"ls-tree", "--name-only", "HEAD"}).contains("later.txt"));
    write(directory.path(), "support.txt", "maintenance patch\n");
    git(directory.path(), {"add", "."});
    git(directory.path(), {"commit", "-m", "Support patch"});
    QVERIFY(git::GitFlow::operationArguments("support", "finish", "1.x", {}).isEmpty());
    QVERIFY(run(flow, git::GitFlow::operationArguments("support", "publish", "1.x", {})));
    QCOMPARE(git(directory.path(), {"rev-parse", "main"}), main);
    QCOMPARE(git(directory.path(), {"rev-parse", "develop"}), main);
    git(peer.path(), {"clone", "--branch", "main", remote.path(), "."});
    git::GitFlow peerFlow(peer.path());
    QVERIFY(run(peerFlow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    QVERIFY(run(peerFlow, git::GitFlow::operationArguments("support", "track", "1.x", {})));
    QCOMPARE(peerFlow.currentBranch(), "maintenance/1.x");
    QCOMPARE(git(peer.path(), {"show", "HEAD:support.txt"}), QByteArray("maintenance patch"));
  }
  void resumedReleaseRetainsOptionsAndStaysLocal() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory, remote;
    init(directory.path());
    git::GitFlow flow(directory.path());
    git::GitFlow::Configuration naming;
    naming.tagPrefix = "v";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(directory.path(), {"remote", "add", "origin", remote.path()});
    git::GitFlow::Options options;
    options.keep = false;
    options.message = "Release completed after conflict";
    options.strategy = git::GitFlow::Options::MergeStrategy;
    options.fastForward = git::GitFlow::Options::MergeCommit;
    options.tag = git::GitFlow::Options::Enabled;
    options.sign = git::GitFlow::Options::Disabled;
    options.tagName = "candidate-1.0";
    options.mergeMessage = "release: %b into %p";
    options.updateMessage = "sync: %b from %p";
    options.keepWorktree = true;
    QVERIFY(run(flow, git::GitFlow::operationArguments("release", "start", "1.0", options)));
    write(directory.path(), "file.txt", "release\n");
    git(directory.path(), {"commit", "-am", "Release change"});
    git(directory.path(), {"checkout", "main"});
    write(directory.path(), "file.txt", "production\n");
    git(directory.path(), {"commit", "-am", "Production change"});
    git(directory.path(), {"push", "origin", "main", "develop", "release/1.0"});
    auto remoteBefore = git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"});
    for (auto option : {"push", "pushtag", "fetch"})
      git(directory.path(), {"config", "gitflow.release.finish." + QString(option), "true"});
    git(directory.path(), {"checkout", "release/1.0"});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("release", "finish", "1.0", options)));
    git::GitFlow reopened(directory.path());
    auto pending = reopened.recovery();
    QVERIFY(pending.active && pending.savedOptions);
    QCOMPARE(pending.options.message, options.message);
    QCOMPARE(pending.options.strategy, options.strategy);
    QCOMPARE(pending.options.fastForward, options.fastForward);
    QCOMPARE(pending.options.tagName, options.tagName);
    QCOMPARE(pending.options.sign, options.sign);
    QCOMPARE(pending.options.mergeMessage, options.mergeMessage);
    QCOMPARE(pending.options.updateMessage, options.updateMessage);
    QVERIFY(pending.options.keepWorktree);
    QVERIFY(!pending.options.keep);
    write(directory.path(), "file.txt", "resolved release\n");
    git(directory.path(), {"add", "file.txt"});
    QVERIFY(run(reopened, reopened.recoveryArguments()));
    QCOMPARE(git(directory.path(), {"show", "main:file.txt"}), QByteArray("resolved release"));
    QCOMPARE(git(directory.path(), {"show", "develop:file.txt"}), QByteArray("resolved release"));
    QCOMPARE(git(directory.path(), {"for-each-ref", "--format=%(contents:subject)", "refs/tags/candidate-1.0"}),
             options.message.toUtf8());
    QCOMPARE(git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"}), remoteBefore);
    QVERIFY(!reopened.branches("release").contains("1.0"));
    QVERIFY(!reopened.recovery().active);
    QString saved = QString::fromUtf8(git(directory.path(), {"rev-parse", "--git-path", "git-manager/flow-recovery.json"}));
    QVERIFY(!QFileInfo::exists(QDir(directory.path()).absoluteFilePath(saved)));
  }
  void malformedRecoveryJournalBlocksUnrelatedOperations() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory;
    init(directory.path());
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", {})));
    QVERIFY(QDir(directory.path()).mkpath(".git/gitflow/state"));
    write(directory.path(), ".git/gitflow/state/merge.json", "{broken");
    QVERIFY(!flow.recovery().error.isEmpty());
    auto before = git(directory.path(), {"rev-parse", "HEAD"});
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "start", "blocked", {})));
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), before);
    QVERIFY(flow.branches("feature").isEmpty());
  }
  void recoveryFromLinkedWorktree() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    QTemporaryDir directory, linked;
    init(directory.path());
    git::GitFlow flow(directory.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "main", "develop", {})));
    git(directory.path(), {"worktree", "add", "--detach", linked.path(), "main"});
    git::GitFlow linkedFlow(linked.path());
    QVERIFY(run(linkedFlow, git::GitFlow::operationArguments("feature", "start", "linked", {})));
    write(linked.path(), "file.txt", "linked\n");
    git(linked.path(), {"commit", "-am", "Linked topic"});
    write(directory.path(), "file.txt", "parent\n");
    git(directory.path(), {"commit", "-am", "Parent"});
    git::GitFlow::Options options;
    options.rebase = true;
    QVERIFY(!run(linkedFlow, git::GitFlow::operationArguments("feature", "update", "linked", options)));
    QVERIFY(linkedFlow.recovery().active);
    QVERIFY(!flow.recovery().active);
    QVERIFY(run(linkedFlow, linkedFlow.recoveryArguments(true)));
    QCOMPARE(linkedFlow.currentBranch(), "feature/linked");
    QVERIFY(git(linked.path(), {"status", "--porcelain"}).isEmpty());
  }
};

TEST_MAIN(TestGitFlow)
#include "GitFlow.moc"
