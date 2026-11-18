// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/GitFlowContext.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include <QComboBox>
#include <QCheckBox>
#include <QFile>
#include <QMessageBox>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTimer>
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
    QCOMPARE(action->text(), QString("Start Feature")); QCOMPARE(button->text(), QString("Start Feature"));
    QCOMPARE(button->popupMode(), QToolButton::MenuButtonPopup);
    screenshot(toolbar, "flow-toolbar-start.png");
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "example", {})));
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("finish"), 15000);
    QCOMPARE(action->text(), QString("Finish Feature")); QCOMPARE(button->text(), QString("Finish Feature"));
    git(dir.path(), {"checkout", "trunk"});
    write(dir.path(), "parent.txt", "parent\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", "feature/example"});
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("update"), 15000);
    QCOMPARE(action->text(), QString("Integrate trunk")); QCOMPARE(button->text(), QString("Integrate trunk"));
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() / 3, button->height() / 2));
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
  void primaryButtonExecutesIntegrateAndFinish_data() {
    QTest::addColumn<bool>("light");
    QTest::newRow("Full configured develop parent") << false;
    QTest::newRow("Light custom trunk parent") << true;
  }
  void menuIntegrateSurvivesContextRefreshDuringClick_data() {
    QTest::addColumn<bool>("light");
    QTest::addColumn<bool>("history");
    QTest::newRow("Full Main") << false << false;
    QTest::newRow("Full History") << false << true;
    QTest::newRow("Light Main") << true << false;
    QTest::newRow("Light History") << true << true;
  }
  void primaryFollowsCheckoutWithoutManualRefresh_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("Main") << false;
    QTest::newRow("History") << true;
  }
  void primaryFollowsCheckoutWithoutManualRefresh() {
    QFETCH(bool, history);
    QTemporaryDir dir; init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(false, "trunk", "development", {})));
    // Imported configurations can retain an obsolete AVH prefix alongside
    // the explicit current engine prefix. The current prefix takes precedence.
    git(dir.path(), {"config", "gitflow.prefix.feature", "old-topics/"});
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "context-check", {})));
    git(dir.path(), {"checkout", "development"});
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1550, 1000); window->show();
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    if (history) view->setWorkspaceLayout(RepoView::HistoryLayout);
    auto toolbar = window->toolBar();
    auto action = toolbar->findChild<QAction *>("toolbar.gitFlow"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_COMPARE_WITH_TIMEOUT(button->text(), QString("Start Feature"), 15000);
    git(dir.path(), {"checkout", "feature/context-check"});
    // Rely on the real repository watcher, without manually updating the toolbar.
    QTRY_COMPARE_WITH_TIMEOUT(button->text(), QString("Finish Feature"), 15000);
    QCOMPARE(action->property("flowPrimaryAction").toString(), QString("finish"));
    QCOMPARE(button->defaultAction(), action);
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier,
                      QPoint(button->width() / 3, button->height() / 2));
    QTRY_VERIFY(view->findChild<GitFlowDialog *>());
    QPointer<GitFlowDialog> dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), QString("finish"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("context-check"));
    dialog->reject(); QTRY_VERIFY(dialog.isNull());
  }
  void menuIntegrateSurvivesContextRefreshDuringClick() {
    QFETCH(bool, light); QFETCH(bool, history);
    QTemporaryDir dir;
    init(dir.path());
    git::GitFlow flow(dir.path());
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "trunk", "integration", {})));
    const auto parent = light ? QString("trunk") : QString("integration");
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "menu-refresh", {})));
    write(dir.path(), "feature.txt", "feature bytes\n"); commit(dir.path(), "Feature");
    git(dir.path(), {"checkout", parent});
    write(dir.path(), "parent.txt", "parent bytes\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", "feature/menu-refresh"});
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1550, 1000); window->show();
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    if (history) view->setWorkspaceLayout(RepoView::HistoryLayout);
    auto toolbar = window->toolBar();
    auto action = toolbar->findChild<QAction *>("toolbar.gitFlow"); QVERIFY(action);
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("update"), 15000);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QCOMPARE(button->defaultAction(), action);
    QCOMPARE(button->text(), "Integrate " + parent);
    auto menu = toolbar->findChild<QMenu *>("GitFlowToolbarMenu"); QVERIFY(menu);
    bool clicked = false;
    QTimer::singleShot(0, menu, [&] {
      const auto closeMenu = qScopeGuard([&] { menu->hide(); });
      QVERIFY(menu->isVisible());
      QPointer<QAction> integrate;
      for (auto item : menu->actions())
        if (item->property("flowOperation").toString() == "update") integrate = item;
      QVERIFY(integrate && integrate->isEnabled());
      const auto point = menu->actionGeometry(integrate).center();
      QTest::mouseMove(menu, point);
      QTest::mousePress(menu, Qt::LeftButton, Qt::NoModifier, point);
      // Observe async completion, rather than assuming an arbitrary worker delay.
      auto standalone = toolbar->findChild<QAction *>("toolbar.flowIntegrate"); QVERIFY(standalone);
      standalone->setText("Awaiting context refresh");
      toolbar->updateRepository();
      QTRY_COMPARE_WITH_TIMEOUT(standalone->text(), "Integrate " + parent, 15000);
      QVERIFY2(integrate, "An asynchronous context refresh deleted the pressed menu action");
      QCOMPARE(menu->actionAt(point), integrate.data());
      QTest::mouseRelease(menu, Qt::LeftButton, Qt::NoModifier, point);
      clicked = true;
    });
    // QToolButton opens the real dropdown in a nested event loop.
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() - 4, button->height() / 2));
    QVERIFY(clicked);
    QCOMPARE(button->defaultAction(), action);
    QCOMPARE(button->text(), "Integrate " + parent);
    QTRY_VERIFY(view->findChild<GitFlowDialog *>());
    QPointer<GitFlowDialog> dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), QString("update"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("menu-refresh"));
    auto engine = dialog->findChild<git::GitFlow *>(); QVERIFY(engine);
    QSignalSpy updated(engine, &git::GitFlow::finished);
    auto runButton = dialog->findChild<QPushButton *>("RunGitFlow"); QTRY_VERIFY(runButton->isEnabled());
    QTest::mouseClick(runButton, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(updated.size(), 1, 30000);
    QVERIFY(updated.first().first().toBool());
    QCOMPARE(git(dir.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent bytes"));
    QCOMPARE(git(dir.path(), {"show", "HEAD:feature.txt"}), QByteArray("feature bytes"));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "--short", "HEAD"}), QByteArray("feature/menu-refresh"));
    QTRY_VERIFY(dialog.isNull());
    QTRY_COMPARE_WITH_TIMEOUT(action->property("flowPrimaryAction").toString(), QString("finish"), 15000);
    QCOMPARE(button->defaultAction(), action);
    QCOMPARE(button->text(), QString("Finish Feature"));
  }
  void primaryButtonExecutesIntegrateAndFinish() {
    QFETCH(bool, light); QTemporaryDir dir, remote; init(dir.path());
    git::GitFlow flow(dir.path()); git::GitFlow::Configuration names;
    QVERIFY(run(flow, git::GitFlow::initializeArguments(light, "trunk", light ? QString() : QString("develop"), names)));
    QVERIFY(run(flow, git::GitFlow::operationArguments("feature", "start", "toolbar-roundtrip", {})));
    write(dir.path(), "feature.txt", "feature bytes\n"); commit(dir.path(), "Feature from toolbar fixture");
    const auto parent = light ? QString("trunk") : QString("develop");
    git(dir.path(), {"checkout", parent}); write(dir.path(), "parent.txt", "parent bytes\n"); commit(dir.path(), "Parent advanced");
    git(dir.path(), {"checkout", "feature/toolbar-roundtrip"});
    const auto bare = remote.filePath("origin.git"); git(remote.path(), {"clone", "--bare", dir.path(), bare});
    git(dir.path(), {"remote", "add", "origin", bare});
    for (const auto flag : {"push", "pushtag", "fetch"}) git(dir.path(), {"config", "gitflow.feature.finish." + QString(flag), "true"});
    const auto remoteBefore = git(bare, {"for-each-ref", "--format=%(refname) %(objectname)"});
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1550, 1000); window->show(); auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto toolbar = window->toolBar(); auto action = toolbar->findChild<QAction *>("toolbar.gitFlow"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    toolbar->updateRepository();
    QTRY_COMPARE_WITH_TIMEOUT(button->text(), "Integrate " + parent, 15000);
    QCOMPARE(action->text(), "Integrate " + parent);
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() / 3, button->height() / 2));
    QTRY_VERIFY(view->findChild<GitFlowDialog *>());
    QPointer<GitFlowDialog> dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->windowTitle(), "Integrate " + parent);
    QCOMPARE(dialog->findChild<QComboBox *>("FlowTopic")->currentData().toString(), QString("feature"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), QString("update"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("toolbar-roundtrip"));
    auto engine = dialog->findChild<git::GitFlow *>(); QVERIFY(engine);
    QSignalSpy updated(engine, &git::GitFlow::finished);
    auto runButton = dialog->findChild<QPushButton *>("RunGitFlow"); QTRY_VERIFY(runButton->isEnabled());
    screenshot(dialog, light ? "flow-form-light-integrate.png" : "flow-form-full-integrate.png");
    QTest::mouseClick(runButton, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(updated.size(), 1, 30000); QVERIFY(updated.first().first().toBool());
    QCOMPARE(git(dir.path(), {"show", "HEAD:parent.txt"}), QByteArray("parent bytes"));
    const auto integratedFeatureHead = git(dir.path(), {"rev-parse", "HEAD"});
    QTRY_VERIFY(dialog.isNull()); window->activateWindow();
    QTRY_COMPARE_WITH_TIMEOUT(button->text(), QString("Finish Feature"), 15000); QCOMPARE(action->text(), QString("Finish Feature"));
    screenshot(toolbar, light ? "flow-primary-light-finish.png" : "flow-primary-full-finish.png");
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() / 3, button->height() / 2));
    QTRY_VERIFY(view->findChild<GitFlowDialog *>()); dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), QString("finish"));
    QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("toolbar-roundtrip"));
    auto removeLocal = dialog->findChild<QCheckBox *>("FlowDeleteLocal");
    QVERIFY(removeLocal && removeLocal->isVisible()); removeLocal->setChecked(true);
    auto finishStrategy = dialog->findChild<QComboBox *>("FlowFinishStrategy");
    QVERIFY(finishStrategy && !finishStrategy->isVisible());
    auto mergeStrategy = dialog->findChild<QRadioButton *>("FlowFinishMerge");
    QVERIFY(mergeStrategy && mergeStrategy->isVisible() && mergeStrategy->isChecked());
    QVERIFY(dialog->findChild<QRadioButton *>("FlowFinishSquash")->isVisible());
    QVERIFY(dialog->findChild<QRadioButton *>("FlowFinishRebase")->isVisible());
    screenshot(dialog, light ? "flow-form-light-finish.png" : "flow-form-full-finish.png");
    engine = dialog->findChild<git::GitFlow *>(); QVERIFY(engine); QSignalSpy finished(engine, &git::GitFlow::finished);
    bool confirmed = false;
    QTimer::singleShot(0, dialog, [&confirmed, dialog] {
      auto question = dialog->findChild<QMessageBox *>();
      if (question && question->button(QMessageBox::Yes)) {
        confirmed = true; QTest::mouseClick(question->button(QMessageBox::Yes), Qt::LeftButton);
      }
    });
    runButton = dialog->findChild<QPushButton *>("RunGitFlow"); QVERIFY(runButton->isEnabled());
    QTest::mouseClick(runButton, Qt::LeftButton); QVERIFY(confirmed);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000); QVERIFY(finished.first().first().toBool());
    QTRY_VERIFY(dialog.isNull());
    QTRY_COMPARE_WITH_TIMEOUT(button->text(), QString("Start Feature"), 15000); QCOMPARE(action->text(), QString("Start Feature"));
    QCOMPARE(git(dir.path(), {"show", parent + ":feature.txt"}), QByteArray("feature bytes"));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "--short", "HEAD"}), parent.toUtf8());
    QCOMPARE(git(dir.path(), {"branch", "--list", "feature/toolbar-roundtrip"}), QByteArray());
    QCOMPARE(git(dir.path(), {"merge-base", QString::fromLatin1(integratedFeatureHead), parent}), integratedFeatureHead);
    QCOMPARE(git(bare, {"for-each-ref", "--format=%(refname) %(objectname)"}), remoteBefore);
    screenshot(toolbar, light ? "flow-primary-light-start.png" : "flow-primary-full-start.png");
    window->activateWindow();
    QTest::mouseClick(button, Qt::LeftButton, Qt::NoModifier, QPoint(button->width() / 3, button->height() / 2));
    QTRY_VERIFY(view->findChild<GitFlowDialog *>()); dialog = view->findChild<GitFlowDialog *>();
    QCOMPARE(dialog->windowTitle(), QString("Start Feature"));
    screenshot(dialog, light ? "flow-form-light-start.png" : "flow-form-full-start.png");
    dialog->selectConfiguration();
    QCOMPARE(dialog->windowTitle(), QString("Configure Git Flow"));
    screenshot(dialog, light ? "flow-form-light-configure.png" : "flow-form-full-configure.png");
    dialog->reject(); QTRY_VERIFY(dialog.isNull());
  }
};

TEST_MAIN(TestFlowToolbar)
#include "FlowToolbar.moc"
