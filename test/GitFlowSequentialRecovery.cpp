// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/GitFlow.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimer>

class TestGitFlowSequentialRecovery : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.setWorkingDirectory(path);
    process.start("git", QStringList{"-c", "user.name=Sequential Recovery Test", "-c",
        "user.email=sequential@example.invalid", "-c", "commit.gpgsign=false"} + args);
    process.closeWriteChannel();
    if (!process.waitForFinished(10000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(QDir(path).filePath("file.txt"));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static bool run(git::GitFlow &flow, const QStringList &args) {
    QSignalSpy finished(&flow, &git::GitFlow::finished);
    QString output;
    const auto connection = connect(&flow, &git::GitFlow::output, &flow,
        [&output](const QString &text) { output += text; });
    const bool ok = flow.run(args) && finished.wait(30000) && finished.first().first().toBool();
    disconnect(connection);
    if (!ok) qInfo().noquote() << output;
    return ok;
  }
  static QString gitPath(const QString &root, const QString &name) {
    return QDir(root).absoluteFilePath(QString::fromUtf8(git(root, {"rev-parse", "--git-path", name})));
  }
  static void checkOptions(const git::GitFlow::Recovery &pending, const git::GitFlow::Options &options) {
    QVERIFY(pending.active && pending.savedOptions);
    QCOMPARE(pending.options.keep, options.keep);
    QCOMPARE(pending.options.strategy, options.strategy);
    QCOMPARE(pending.options.fastForward, options.fastForward);
    QCOMPARE(pending.options.tag, options.tag);
    QCOMPARE(pending.options.sign, options.sign);
    QCOMPARE(pending.options.tagName, options.tagName);
    QCOMPARE(pending.options.tagMessage, options.tagMessage);
    QCOMPARE(pending.options.mergeMessage, options.mergeMessage);
    QCOMPARE(pending.options.updateMessage, options.updateMessage);
    QCOMPARE(pending.options.keepWorktree, options.keepWorktree);
    QCOMPARE(pending.options.skipHooks, options.skipHooks);
  }
private slots:
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
    if (git::GitFlow::version().isEmpty()) QSKIP("The pinned git-flow-next engine is required.");
  }
  void twoConflictsKeepOptionsAndOnlyAbortTheUnfinishedStep_data() {
    QTest::addColumn<QString>("topic");
    QTest::addColumn<bool>("abortSecond");
    for (const auto topic : {"release", "hotfix"}) {
      QTest::newRow((QByteArray(topic) + " continue").constData()) << QString(topic) << false;
      QTest::newRow((QByteArray(topic) + " abort second").constData()) << QString(topic) << true;
    }
  }
  void twoConflictsKeepOptionsAndOnlyAbortTheUnfinishedStep() {
    QFETCH(QString, topic);
    QFETCH(bool, abortSecond);
    QTemporaryDir directory, remote;
    const auto root = directory.path();
    git(root, {"init", "-b", "trunk"});
    git(root, {"config", "user.name", "Sequential Recovery Test"});
    git(root, {"config", "user.email", "sequential@example.invalid"});
    git(root, {"config", "commit.gpgsign", "false"});
    write(root, "base\n");
    git(root, {"add", "file.txt"});
    git(root, {"commit", "-m", "Base"});
    git::GitFlow::Configuration naming;
    naming.releasePrefix = "releases-";
    naming.hotfixPrefix = "patches-";
    naming.tagPrefix = "version-";
    QString branch;
    QByteArray topicBefore, productionBefore, developmentBefore, savedOptions;
    git::GitFlow::Options options;
    options.keep = false;
    options.strategy = git::GitFlow::Options::MergeStrategy;
    options.fastForward = git::GitFlow::Options::MergeCommit;
    options.tag = git::GitFlow::Options::Enabled;
    options.sign = git::GitFlow::Options::Disabled;
    options.tagName = "rc-candidate";
    options.tagMessage = "Sequential " + topic + " completed";
    options.mergeMessage = "finish %b into %p";
    options.updateMessage = "update %b from %p";
    options.keepWorktree = true;
    options.skipHooks = true;
    {
      git::GitFlow flow(root);
      QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "trunk", "integration", naming)));
      QVERIFY(run(flow, git::GitFlow::operationArguments(topic, "start", "candidate", {})));
      branch = flow.currentBranch();
      QCOMPARE(branch, (topic == "release" ? naming.releasePrefix : naming.hotfixPrefix) + "candidate");
      write(root, "topic\n");
      git(root, {"commit", "-am", "Topic"});
      topicBefore = git(root, {"rev-parse", branch});
      git(root, {"checkout", "trunk"});
      write(root, "production\n");
      git(root, {"commit", "-am", "Production"});
      productionBefore = git(root, {"rev-parse", "trunk"});
      git(root, {"checkout", "integration"});
      write(root, "development\n");
      git(root, {"commit", "-am", "Development"});
      developmentBefore = git(root, {"rev-parse", "integration"});
      git(remote.path(), {"init", "--bare", "-b", "trunk"});
      git(root, {"remote", "add", "origin", remote.path()});
      git(root, {"push", "origin", "trunk", "integration", branch});
      for (const auto option : {"push", "pushtag", "fetch"})
        git(root, {"config", "gitflow." + topic + ".finish." + option, "true"});
      git(root, {"checkout", branch});
      QVERIFY(!run(flow, git::GitFlow::operationArguments(topic, "finish", "candidate", options)));
      const auto pending = flow.recovery();
      checkOptions(pending, options);
      QCOMPARE(pending.currentStep, QString("merge"));
      QCOMPARE(pending.source, branch);
      QCOMPARE(pending.target, QString("trunk"));
      QVERIFY(pending.completedBranches.isEmpty());
      QCOMPARE(git(root, {"rev-parse", "trunk"}), productionBefore);
      QCOMPARE(git(root, {"rev-parse", "integration"}), developmentBefore);
      QVERIFY(!git(root, {"ls-files", "-u"}).isEmpty());
      savedOptions = read(gitPath(root, "git-manager/flow-recovery.json"));
    }
    const auto remoteBefore = git(remote.path(), {"show-ref"});
    const auto cachedRemoteBefore = git(root, {"for-each-ref", "--format=%(refname) %(objectname)", "refs/remotes/"});
    {
      git::GitFlow reopened(root);
      checkOptions(reopened.recovery(), options);
      write(root, "production resolved\n");
      git(root, {"add", "file.txt"});
      QVERIFY(!run(reopened, reopened.recoveryArguments()));
      const auto second = reopened.recovery();
      checkOptions(second, options);
      QCOMPARE(second.currentStep, QString("update_children"));
      QCOMPARE(second.source, QString("trunk"));
      QCOMPARE(second.target, QString("integration"));
      QCOMPARE(second.completedBranches, QStringList{"trunk"});
      QCOMPARE(reopened.currentBranch(), QString("integration"));
      QCOMPARE(read(gitPath(root, "git-manager/flow-recovery.json")), savedOptions);
      QVERIFY(!git(root, {"ls-files", "-u"}).isEmpty());
    }
    const auto completedProduction = git(root, {"rev-parse", "trunk"});
    const auto completedTag = git(root, {"rev-parse", "refs/tags/" + options.tagName});
    QVERIFY(completedProduction != productionBefore);
    QCOMPARE(git(root, {"show", "trunk:file.txt"}), QByteArray("production resolved"));
    QCOMPARE(git(root, {"rev-parse", options.tagName + "^{}"}), completedProduction);
    QCOMPARE(git(root, {"for-each-ref", "--format=%(contents:subject)", "refs/tags/" + options.tagName}), options.tagMessage.toUtf8());
    QCOMPARE(git(root, {"rev-parse", "integration"}), developmentBefore);
    QCOMPARE(git(root, {"rev-parse", branch}), topicBefore);
    {
      auto repo = git::Repository::open(root);
      QVERIFY(repo.isValid());
      repo.appConfig().setValue("autofetch.enable", false);
      QPointer<MainWindow> window = new MainWindow(repo);
      window->show();
      QVERIFY(QTest::qWaitForWindowExposed(window));
      QPointer<GitFlowDialog> dialog = new GitFlowDialog(window->currentView());
      dialog->show();
      QVERIFY(QTest::qWaitForWindowExposed(dialog));
      QVERIFY(dialog->findChild<QLabel *>("FlowRecoveryStatus")->text().contains("trunk → integration"));
      QVERIFY(dialog->findChild<QLabel *>("FlowRecoveryStatus")->text().contains("completed merges and any tags are kept"));
      dialog->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      dialog = new GitFlowDialog(window->currentView());
      dialog->show();
      QVERIFY(QTest::qWaitForWindowExposed(dialog));
      QString question;
      QTimer::singleShot(0, dialog, [&question, dialog] {
        const auto message = dialog->findChild<QMessageBox *>();
        if (!message) return;
        question = message->text();
        QTest::mouseClick(message->button(QMessageBox::No), Qt::LeftButton);
      });
      QTest::mouseClick(dialog->findChild<QPushButton *>("AbortGitFlow"), Qt::LeftButton);
      QVERIFY(question.contains("Only the current unfinished step"));
      QVERIFY(question.contains("completed merges and any tags are kept"));
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QVERIFY(QDir().mkpath(shots));
        QVERIFY(dialog->grab().save(QDir(shots).filePath("flow-second-conflict-" + topic + ".png")));
      }
      dialog->close();
      window->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    git::GitFlow reopenedAgain(root);
    checkOptions(reopenedAgain.recovery(), options);
    if (abortSecond) {
      QVERIFY(run(reopenedAgain, reopenedAgain.recoveryArguments(true)));
      QCOMPARE(git(root, {"rev-parse", "trunk"}), completedProduction);
      QCOMPARE(git(root, {"rev-parse", "integration"}), developmentBefore);
      QCOMPARE(git(root, {"rev-parse", branch}), topicBefore);
      QCOMPARE(reopenedAgain.currentBranch(), branch);
      QCOMPARE(git(root, {"show", "HEAD:file.txt"}), QByteArray("topic"));
    } else {
      write(root, "development resolved\n");
      git(root, {"add", "file.txt"});
      QVERIFY(run(reopenedAgain, reopenedAgain.recoveryArguments()));
      QCOMPARE(git(root, {"show", "integration:file.txt"}), QByteArray("development resolved"));
      QVERIFY(git(root, {"rev-parse", "integration"}) != developmentBefore);
      QVERIFY(!reopenedAgain.branches(topic).contains("candidate"));
    }
    QCOMPARE(git(root, {"rev-parse", "trunk"}), completedProduction);
    QCOMPARE(git(root, {"rev-parse", "refs/tags/" + options.tagName}), completedTag);
    QVERIFY(git(root, {"ls-files", "-u"}).isEmpty());
    QVERIFY(git(root, {"status", "--porcelain"}).isEmpty());
    QVERIFY(!reopenedAgain.recovery().active);
    QVERIFY(reopenedAgain.recovery().error.isEmpty());
    QVERIFY(!QFileInfo::exists(gitPath(root, "gitflow/state/merge.json")));
    QVERIFY(!QFileInfo::exists(gitPath(root, "git-manager/flow-recovery.json")));
    QCOMPARE(git(remote.path(), {"show-ref"}), remoteBefore);
    QCOMPARE(git(root, {"for-each-ref", "--format=%(refname) %(objectname)", "refs/remotes/"}), cachedRemoteBefore);
  }
};
TEST_MAIN(TestGitFlowSequentialRecovery)
#include "GitFlowSequentialRecovery.moc"
