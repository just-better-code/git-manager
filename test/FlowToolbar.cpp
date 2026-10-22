// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/GitFlowContext.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include <QComboBox>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QSignalSpy>
#include <QTabWidget>
#include <QToolButton>

class TestFlowToolbar : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QString &name, const QByteArray &bytes) {
    QFile file(QDir(path).filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static void commit(const QString &path, const QString &message) {
    git(path, {"add", "."}); git(path, {"commit", "-m", message});
  }
  static void init(const QString &path) {
    git(path, {"init", "-b", "trunk"});
    git(path, {"config", "user.name", "Flow Toolbar Test"});
    git(path, {"config", "user.email", "flow@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"});
    write(path, "file.txt", "base\n"); commit(path, "Base");
  }
  static bool run(git::GitFlow &flow, const QStringList &args) {
    QSignalSpy finished(&flow, &git::GitFlow::finished);
    return flow.run(args) && finished.wait(30000) && finished.first().first().toBool();
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto dir = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (dir.isEmpty()) return;
    QDir().mkpath(dir);
    widget->grab().save(QDir(dir).filePath(name));
  }

private slots:
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
    if (git::GitFlow::version().isEmpty()) QSKIP("The pinned git-flow-next engine is required.");
  }
  void contextualFeatureWorkflow_data() {
    QTest::addColumn<bool>("light");
    QTest::newRow("full-main-develop") << false;
    QTest::newRow("light-main") << true;
  }
  void contextualFeatureWorkflow() {
    QFETCH(bool, light);
    QTemporaryDir dir;
    init(dir.path());
    QCOMPARE(git::GitFlowContext::read(dir.path()).primary, git::GitFlowContext::Configure);
    git::GitFlow flow(dir.path());
    git::GitFlow::Configuration names;
    names.featurePrefix = "topics-";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "trunk", "integration", names)));
    git(dir.path(), {"checkout", "trunk"});
    auto state = git::GitFlowContext::read(dir.path());
    QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
    QCOMPARE(state.primary, git::GitFlowContext::Start);
    if (!light) {
      git(dir.path(), {"checkout", "integration"});
      QCOMPARE(git::GitFlowContext::read(dir.path()).primary, git::GitFlowContext::Start);
    }
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "team/example", {})));
    write(dir.path(), "feature.txt", "feature\n"); commit(dir.path(), "Feature");
    state = git::GitFlowContext::read(dir.path());
    QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
    QCOMPARE(state.topic, QString("feature"));
    QCOMPARE(state.name, QString("team/example"));
    QCOMPARE(state.parent, light ? QString("trunk") : QString("integration"));
    QCOMPARE(state.primary, git::GitFlowContext::Finish);
    git(dir.path(), {"checkout", state.parent});
    write(dir.path(), "parent.txt", "parent\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", "topics-team/example"});
    state = git::GitFlowContext::read(dir.path());
    QCOMPARE(state.primary, git::GitFlowContext::Integrate);
    QCOMPARE(state.parentAhead, 1);
    QVERIFY(run(flow, git::GitFlow::operationArguments(state.topic, "update", state.name, {})));
    QCOMPARE(git(dir.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent"));
    state = git::GitFlowContext::read(dir.path());
    QCOMPARE(state.primary, git::GitFlowContext::Finish);
    git::GitFlow::Options finish;
    finish.keep = false;
    QVERIFY(run(flow, git::GitFlow::operationArguments(state.topic, "finish", state.name, finish)));
    QCOMPARE(git(dir.path(), {"show", state.parent + ":feature.txt"}), QByteArray("feature"));
    QCOMPARE(git::GitFlowContext::read(dir.path()).primary, git::GitFlowContext::Start);
  }
  void otherTopicContexts_data() {
    QTest::addColumn<QString>("topic");
    for (const auto topic : {"release", "hotfix", "support"})
      QTest::newRow(topic) << QString::fromLatin1(topic);
  }
  void otherTopicContexts() {
    QFETCH(QString, topic);
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    git::GitFlow::Configuration names;
    names.releasePrefix = "versions-"; names.hotfixPrefix = "fixes-"; names.supportPrefix = "maintenance-";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "trunk", "integration", names)));
    git::GitFlow::Options start;
    start.startPoint = "trunk";
    QVERIFY(run(flow, git::GitFlow::operationArguments(topic, "start", "1.0", start)));
    auto state = git::GitFlowContext::read(dir.path());
    QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
    QCOMPARE(state.topic, topic);
    QCOMPARE(state.parent, QString::fromUtf8(git(dir.path(), {"config", "gitflow.branch." + topic + ".parent"})));
    QCOMPARE(state.canFinish, topic != "support");
    QCOMPARE(state.primary, topic == "support" ? git::GitFlowContext::Start : git::GitFlowContext::Finish);
    git(dir.path(), {"checkout", state.parent});
    write(dir.path(), "parent.txt", "parent\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", state.branch});
    state = git::GitFlowContext::read(dir.path());
    QCOMPARE(state.primary, git::GitFlowContext::Integrate);
    QVERIFY(run(flow, git::GitFlow::operationArguments(topic, "update", state.name, {})));
    QCOMPARE(git(dir.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent"));
  }
  void recoveryTakesPriorityOverDetachedHead() {
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    git::GitFlow::Configuration names;
    names.featurePrefix = "topic-";
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "trunk", {}, names)));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "recover", {})));
    write(dir.path(), "file.txt", "feature\n"); commit(dir.path(), "Feature");
    git(dir.path(), {"checkout", "trunk"});
    write(dir.path(), "file.txt", "parent\n"); commit(dir.path(), "Parent");
    git(dir.path(), {"checkout", "topic-recover"});
    git::GitFlow::Options update;
    update.rebase = true;
    QVERIFY(!run(flow, git::GitFlow::operationArguments("feature", "update", "recover", update)));
    auto state = git::GitFlowContext::read(dir.path());
    QCOMPARE(state.primary, git::GitFlowContext::Recover);
    QVERIFY(state.recovery.active);
    QVERIFY(state.branch.isEmpty());
    QCOMPARE(state.name, QString("recover"));
    QVERIFY(run(flow, flow.recoveryArguments(true)));
    QCOMPARE(git::GitFlowContext::read(dir.path()).primary, git::GitFlowContext::Integrate);
  }
  void splitButtonRoutesOperationsAndConfiguration() {
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(true, "trunk", {}, {})));
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    window->resize(1500, 950); window->show();
    auto toolbar = window->toolBar();
    auto action = toolbar->findChild<QAction *>("toolbar.gitFlow");
    QVERIFY(action);
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("start"), 15000);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
    QVERIFY(button);
    QCOMPARE(button->popupMode(), QToolButton::MenuButtonPopup);
    screenshot(toolbar, "flow-toolbar-start.png");
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "example", {})));
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("finish"), 15000);
    git(dir.path(), {"checkout", "trunk"});
    write(dir.path(), "parent.txt", "parent\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", "feature/example"});
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("update"), 15000);
    action->trigger();
    auto view = window->currentView();
    QTRY_VERIFY(view->findChild<GitFlowDialog *>());
    auto dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), QString("update"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("example"));
    dialog->reject();
    QTRY_VERIFY(!view->findChild<GitFlowDialog *>());
    auto menu = toolbar->findChild<QMenu *>("GitFlowToolbarMenu");
    QVERIFY(menu);
    for (auto item : menu->actions()) {
      const auto operation = item->property("flowOperation").toString();
      if (operation == "publish" || operation == "track") {
        QVERIFY(!item->isEnabled());
        QVERIFY(!item->toolTip().isEmpty());
      }
    }
    menu->popup(toolbar->mapToGlobal(QPoint(0, toolbar->height())));
    QTest::qWait(80);
    screenshot(menu, "flow-toolbar-menu.png");
    menu->hide();
    auto configure = menu->findChild<QAction *>("ConfigureToolbarGitFlow");
    QVERIFY(configure);
    configure->trigger();
    QTRY_VERIFY(view->findChild<GitFlowDialog *>());
    dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->findChild<QTabWidget *>("FlowPages")->currentIndex(), 0);
    dialog->reject();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};

TEST_MAIN(TestFlowToolbar)
#include "FlowToolbar.moc"
