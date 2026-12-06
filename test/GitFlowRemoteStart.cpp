// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/GitFlow.h"
#include "git/Config.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QToolButton>

class TestGitFlowRemoteStart : public QObject {
  Q_OBJECT
  using Flow = git::GitFlow;
  using Options = Flow::Options;
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static void init(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Flow Remote Test"}); git(path, {"config", "user.email", "flow-remote@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"}); git(path, {"config", "core.autocrlf", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    write(QDir(path).filePath("base.txt"), "base content\n");
    git(path, {"add", "."}); git(path, {"commit", "-m", "Base"});
  }
  static bool run(Flow &flow, const QStringList &args, const QString &remote = {}) {
    QSignalSpy finished(&flow, &Flow::finished);
    QString output;
    const auto connection = connect(&flow, &Flow::output, &flow, [&output](const QString &text) { output += text; });
    const bool success = flow.run(args, remote) && finished.wait(30000) && finished.first().first().toBool();
    disconnect(connection); if (!success) qInfo().noquote() << output;
    return success;
  }
  static QMap<QByteArray, QByteArray> config(const QString &path) {
    QMap<QByteArray, QByteArray> values;
    for (const auto &entry : git(path, {"config", "--local", "--null", "--list"}).split('\0')) {
      const auto at = entry.indexOf('\n'); if (at >= 0) values[entry.left(at)] = entry.mid(at + 1);
    }
    return values;
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto dir = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!dir.isEmpty()) { QDir().mkpath(dir); widget->grab().save(QDir(dir).filePath(name)); }
  }
private slots:
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
    if (Flow::version().isEmpty()) QSKIP("Pinned git-flow-next is required.");
  }
  void argumentsKeepConfigurationDefaultAndFinishContract() {
    auto args = Flow::operationArguments("feature", "start", "example", {});
    QVERIFY(!args.contains("--fetch") && !args.contains("--no-fetch"));
    Options options; options.startPoint = "HEAD"; options.startFetch = Options::Disabled;
    args = Flow::operationArguments("feature", "start", "example", options);
    QCOMPARE(args, QStringList({"feature", "start", "example", "HEAD", "--no-fetch"}));
    options.startFetch = Options::Enabled;
    QVERIFY(Flow::operationArguments("feature", "start", "example", options).contains("--fetch"));
    args = Flow::operationArguments("feature", "finish", "example", options);
    QVERIFY(args.contains("--no-fetch") && !args.contains("--fetch"));
    for (const auto flag : {"--no-push", "--no-pushtag", "--keepremote"}) QVERIFY(args.contains(flag));
  }
  void trackListsCachedRemoteOnlyNamesAndRunsRealWorkflow_data() {
    QTest::addColumn<bool>("light");
    QTest::newRow("Full custom prefix and remote") << false;
    QTest::newRow("Light custom prefix and remote") << true;
  }
  void trackListsCachedRemoteOnlyNamesAndRunsRealWorkflow() {
    QFETCH(bool, light);
    QTemporaryDir dir, remote;
    init(dir.path()); git(remote.path(), {"init", "--bare", "--initial-branch=main"});
    git(dir.path(), {"remote", "add", "team", remote.path()});
    git(dir.path(), {"remote", "add", "origin", remote.path()});
    Flow flow(dir.path()); Flow::Configuration naming; naming.featurePrefix = "topic_";
    QVERIFY(run(flow, Flow::initializeArguments(light, "main", "develop", naming), "team"));
    git(dir.path(), {"push", "team", "--all"});
    const auto base = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}).trimmed());
    git(remote.path(), {"update-ref", "refs/heads/topic_remote", base});
    git(remote.path(), {"update-ref", "refs/heads/topic_existing", base});
    git(dir.path(), {"fetch", "team"});
    git(dir.path(), {"branch", "topic_existing", base});
    git(dir.path(), {"checkout", "topic_existing"});
    git(dir.path(), {"update-ref", "refs/remotes/origin/topic_wrongRemote", base});
    git(dir.path(), {"update-ref", "refs/remotes/team/feature_wrongPrefix", base});
    git(dir.path(), {"symbolic-ref", "refs/remotes/team/topic_symbolic", "refs/remotes/team/topic_remote"});
    QCOMPARE(flow.trackableBranches("feature"), QStringList{"remote"});
    const auto remoteBefore = git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"});
    const auto before = config(dir.path());
    const auto index = git(dir.path(), {"ls-files", "--stage", "-v", "-z"});
    write(dir.filePath("untracked.bin"), QByteArray("keep\0untracked", 14));
    const auto repository = git::Repository::open(dir.path());
    repository.appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view); dialog->show();
    dialog->selectOperation("feature", "finish", "existing");
    dialog->selectOperation("feature", "track");
    auto names = dialog->findChild<QComboBox *>("FlowBranchName");
    QVERIFY(names && names->isEditable()); QCOMPARE(names->count(), 1); QCOMPARE(names->currentText(), QString("remote"));
    auto hint = dialog->findChild<QLabel *>("FlowTrackHint");
    QVERIFY(hint && hint->isVisible() && hint->text().contains("team") && hint->text().contains("Fetch"));
    names->setEditText("manual-name");
    dialog->findChild<QComboBox *>("FlowFinishStrategy")->setCurrentIndex(1);
    QCOMPARE(names->currentText(), QString("manual-name"));
    names->setCurrentIndex(0);
    // Repeated presentation refreshes must preserve the exact cached ref text,
    // including on Qt 6.4's editable combo box implementation.
    for (int i = 0; i < 3; ++i) {
      dialog->selectOperation("feature", "finish", "existing");
      dialog->selectOperation("feature", "track");
      QCOMPARE(names->count(), 1);
      QCOMPARE(names->itemText(0), QString("remote"));
      QCOMPARE(names->currentText(), QString("remote"));
    }
    screenshot(dialog, light ? "flow-track-light.png" : "flow-track-full.png");
    auto engine = dialog->findChild<Flow *>(); QVERIFY(engine);
    QSignalSpy finished(engine, &Flow::finished);
    dialog->findChild<QPushButton *>("RunGitFlow")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000); QVERIFY(finished.first().first().toBool());
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}).trimmed(), QByteArray("refs/heads/topic_remote"));
    QCOMPARE(git(dir.path(), {"rev-parse", "--abbrev-ref", "@{upstream}"}).trimmed(), QByteArray("team/topic_remote"));
    QCOMPARE(git(dir.path(), {"config", "branch.topic_remote.remote"}).trimmed(), QByteArray("team"));
    QCOMPARE(git(dir.path(), {"config", "branch.topic_remote.merge"}).trimmed(), QByteArray("refs/heads/topic_remote"));
    QCOMPARE(git(dir.path(), {"ls-files", "--stage", "-v", "-z"}), index);
    QCOMPARE(read(dir.filePath("base.txt")), QByteArray("base content\n"));
    QCOMPARE(read(dir.filePath("untracked.bin")), QByteArray("keep\0untracked", 14));
    QCOMPARE(git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"}), remoteBefore);
    const auto after = config(dir.path());
    for (auto it = before.cbegin(); it != before.cend(); ++it) QCOMPARE(after.value(it.key()), it.value());
    QVERIFY(flow.trackableBranches("feature").isEmpty());
    if (dialog) dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
  }
  void startFetchOverrideRunsThroughUiWithoutChangingConfiguration_data() {
    QTest::addColumn<bool>("fetch");
    QTest::newRow("No Fetch overrides configured true while remote is offline") << false;
    QTest::newRow("Fetch overrides configured false") << true;
  }
  void startFetchOverrideRunsThroughUiWithoutChangingConfiguration() {
    QFETCH(bool, fetch);
    QTemporaryDir dir, remote, traces;
    init(dir.path()); git(remote.path(), {"init", "--bare", "--initial-branch=main"});
    git(dir.path(), {"remote", "add", "team", remote.path()}); git(dir.path(), {"push", "team", "main"});
    Flow flow(dir.path()); Flow::Configuration naming; naming.featurePrefix = "topic_";
    QVERIFY(run(flow, Flow::initializeArguments(true, "main", {}, naming), "team"));
    git(dir.path(), {"config", "gitflow.feature.start.fetch", fetch ? "false" : "true"});
    if (!fetch) git(dir.path(), {"remote", "set-url", "team", remote.filePath("unavailable.git")});
    const auto before = config(dir.path());
    const auto index = git(dir.path(), {"ls-files", "--stage", "-v", "-z"});
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    const auto remoteRefs = git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"});
    write(dir.filePath("untracked.txt"), "kept working bytes\r\n");
    const auto tracePath = traces.filePath("git-trace.log");
    const auto oldTrace = qgetenv("GIT_TRACE"); const bool hadTrace = qEnvironmentVariableIsSet("GIT_TRACE");
    const auto restoreTrace = qScopeGuard([&] { if (hadTrace) qputenv("GIT_TRACE", oldTrace); else qunsetenv("GIT_TRACE"); });
    qputenv("GIT_TRACE", tracePath.toUtf8());
    const auto repository = git::Repository::open(dir.path());
    repository.appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view); dialog->show(); dialog->selectOperation("feature", "start");
    auto choice = dialog->findChild<QComboBox *>("FlowStartFetch");
    QVERIFY(choice && choice->isVisible());
    auto advanced = dialog->findChild<QToolButton *>("AdvancedFlowFinish");
    QVERIFY(advanced && !advanced->isVisible());
    QCOMPARE(choice->currentData().toInt(), int(Options::Configured));
    choice->setCurrentIndex(choice->findData(fetch ? Options::Enabled : Options::Disabled));
    dialog->findChild<QLineEdit *>("FlowStartName")->setText("offline-choice");
    screenshot(dialog, fetch ? "flow-start-fetch.png" : "flow-start-no-fetch.png");
    auto engine = dialog->findChild<Flow *>(); QVERIFY(engine); QSignalSpy finished(engine, &Flow::finished);
    write(tracePath, {});
    dialog->findChild<QPushButton *>("RunGitFlow")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000); QVERIFY(finished.first().first().toBool());
    QTRY_VERIFY(dialog.isNull());
    const auto trace = read(tracePath);
    QCOMPARE(trace.contains("built-in: git fetch ") || trace.contains("run_command: git fetch "), fetch);
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}).trimmed(), QByteArray("refs/heads/topic_offline-choice"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(dir.path(), {"ls-files", "--stage", "-v", "-z"}), index);
    QCOMPARE(read(dir.filePath("base.txt")), QByteArray("base content\n"));
    QCOMPARE(read(dir.filePath("untracked.txt")), QByteArray("kept working bytes\r\n"));
    QCOMPARE(git(remote.path(), {"for-each-ref", "--format=%(refname) %(objectname)"}), remoteRefs);
    const auto after = config(dir.path());
    for (auto it = before.cbegin(); it != before.cend(); ++it) QCOMPARE(after.value(it.key()), it.value());
    if (dialog) dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
  }
};
TEST_MAIN(TestGitFlowRemoteStart)
#include "GitFlowRemoteStart.moc"
