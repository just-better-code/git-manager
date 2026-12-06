// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include "ui/GitFlowDialog.h"
#include "ui/MenuBar.h"
#include "ui/DoubleTreeWidget.h"
#include "ui/TreeView.h"
#include "ui/EditorWindow.h"
#include "ui/BlameEditor.h"
#include "ui/IgnoreDialog.h"
#include "ui/DetailView.h"
#include "ui/ConflictSolverDialog.h"
#include "git/GitFlow.h"
#include "git/Config.h"
#include "conf/Settings.h"
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFile>
#include <QImage>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

class TestToolbarMenus : public QObject {
  Q_OBJECT
  static int changedPixels(const QImage &before, const QImage &after) {
    if (before.size() != after.size()) return 0;
    int changed = 0;
    for (int y = 0; y < before.height(); ++y)
      for (int x = 0; x < before.width(); ++x)
        changed += before.pixel(x, y) != after.pixel(x, y);
    return changed;
  }
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", root} + args); process.closeWriteChannel();
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Toolbar fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Toolbar fixture write failed");
  }
  static QByteArray read(const QString &path) { QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Toolbar fixture read failed"); return file.readAll(); }
  static QAction *command(ToolBar *toolbar, const QString &id) {
    for (auto action : toolbar->actions()) if (action->property("toolbarCommandId").toString() == id) return action;
    return nullptr;
  }
  static bool flow(git::GitFlow &engine, const QStringList &args) {
    QSignalSpy finished(&engine, &git::GitFlow::finished);
    return engine.run(args) && finished.wait(30000) && finished.first().first().toBool();
  }
  static bool selectFile(DoubleTreeWidget *panel, const QString &path) {
    for (auto tree : panel->findChildren<TreeView *>()) tree->clearSelection();
    for (auto tree : panel->findChildren<TreeView *>()) {
      QModelIndex match;
      std::function<void(const QModelIndex &)> visit = [&](const QModelIndex &parent) {
        for (int row = 0; row < tree->model()->rowCount(parent); ++row) {
          const auto index = tree->model()->index(row, 0, parent);
          if (index.data(Qt::EditRole).toString() == path) match = index;
          visit(index);
        }
      };
      visit({});
      if (!match.isValid()) continue;
      tree->selectionModel()->setCurrentIndex(match, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      return true;
    }
    return false;
  }
  struct Preferences {
    QMap<QString, QVariant> values;
    Preferences() { QSettings settings; for (const auto key : {"toolbar/commands", "toolbar/textBelowIcons", "toolbar/configVersion", "remote/syncPushFirst"}) if (settings.contains(key)) values.insert(key, settings.value(key)); }
    ~Preferences() { QSettings settings; for (const auto key : {"toolbar/commands", "toolbar/textBelowIcons", "toolbar/configVersion", "remote/syncPushFirst"}) if (values.contains(key)) settings.setValue(key, values.value(key)); else settings.remove(key); }
  };
  struct Fixture {
    Test::ScratchRepository local;
    QTemporaryDir storage;
    QString root, bare;
    Fixture() {
      root = local->workdir().path(); bare = storage.filePath("origin.git");
      local->appConfig().setValue("autofetch.enable", false);
      write(QDir(root).filePath("file.txt"), "base\n"); git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      git(root, {"branch", "-M", "trunk"}); git(storage.path(), {"init", "--bare", bare});
      git(root, {"remote", "add", "origin", bare}); git(root, {"push", "-u", "origin", "trunk"});
    }
  };
private slots:
  void referenceFileCommandsUseSelectedContext_data() {
    QTest::addColumn<int>("layout");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
  void referenceFileCommandsUseSelectedContext() {
    QFETCH(int, layout); Preferences preferences; Fixture f;
    write(QDir(f.root).filePath("file.txt"), "working selected bytes\n");
    write(QDir(f.root).filePath("untracked.txt"), "untracked bytes\n");
    const auto status = git(f.root, {"status", "--porcelain=v1"});
    QVERIFY(status.contains("M file.txt")); QVERIFY(status.contains("?? untracked.txt"));
    QPointer<MainWindow> window = new MainWindow(f.local);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->show(); auto view = window->currentView();
    view->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(layout));
    Test::refresh(view, true);
    auto panel = view->findChild<DoubleTreeWidget *>(); QVERIFY(panel);
    auto toolbar = window->toolBar();
    const QStringList ids{"conflictSolver", "blame", "ignore", "cherryPick", "revert"};
    toolbar->applyCommands(ids, true); QCOMPARE(toolbar->commandIds(), ids);
    for (const auto &id : ids) {
      const auto action = command(toolbar, id); QVERIFY2(action, qPrintable(id));
      QVERIFY2(!action->icon().isNull(), qPrintable(id));
      const auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
      QVERIFY(button); QCOMPARE(button->defaultAction(), action);
    }
    QTRY_VERIFY(!panel->isLoadingDiff() && selectFile(panel, "file.txt"));
    toolbar->updateRepository();
    QVERIFY(command(toolbar, "blame")->isEnabled());
    QVERIFY(!command(toolbar, "ignore")->isEnabled());
    QVERIFY(!command(toolbar, "conflictSolver")->isEnabled());
    QPointer<EditorWindow> editor;
    const auto cleanupEditor = qScopeGuard([&] { if (editor) delete editor; });
    command(toolbar, "blame")->trigger();
    for (auto widget : QApplication::topLevelWidgets())
      if (auto candidate = qobject_cast<EditorWindow *>(widget)) editor = candidate;
    QVERIFY(editor); QCOMPARE(editor->widget()->path(), QDir(f.root).filePath("file.txt"));
    editor->close(); QTRY_VERIFY(editor.isNull()); window->activateWindow();
    QVERIFY(selectFile(panel, "untracked.txt")); toolbar->updateRepository();
    QVERIFY(command(toolbar, "ignore")->isEnabled());
    QVERIFY(!command(toolbar, "blame")->isEnabled());
    command(toolbar, "ignore")->trigger();
    auto ignore = view->findChild<IgnoreDialog *>(); QVERIFY(ignore);
    QCOMPARE(ignore->ignoreText(), QString("untracked.txt")); ignore->reject();
    view->findChild<DetailView *>()->setLoading(); toolbar->updateRepository();
    QVERIFY(!command(toolbar, "blame")->isEnabled());
    QVERIFY(!command(toolbar, "ignore")->isEnabled());
    QVERIFY(!command(toolbar, "conflictSolver")->isEnabled());
    QCOMPARE(read(QDir(f.root).filePath("untracked.txt")), QByteArray("untracked bytes\n"));
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath(".gitignore")));
  }
  void historicalBlameUsesBlobWhenWorkingPathIsAbsent() {
    Preferences preferences; Fixture f;
    const auto original = f.local->lookupCommit(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})));
    git(f.root, {"rm", "file.txt"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Remove file"});
    QPointer<MainWindow> window = new MainWindow(f.local);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->show(); auto view = window->currentView(); Test::refresh(view, false);
    view->setWorkspaceLayout(RepoView::HistoryLayout); view->selectCommit(original, "file.txt");
    QTRY_VERIFY(view->commits().size() == 1 && view->commits().first().id() == original.id());
    auto panel = view->findChild<DoubleTreeWidget *>(); QVERIFY(panel);
    QTRY_VERIFY(!panel->isLoadingDiff() && selectFile(panel, "file.txt"));
    auto toolbar = window->toolBar(); toolbar->applyCommands({"blame", "cherryPick", "revert"}, false);
    toolbar->updateRepository(); MenuBar::instance(window)->updateBranch();
    QVERIFY(command(toolbar, "blame")->isEnabled());
    QVERIFY(command(toolbar, "cherryPick")->isEnabled()); QVERIFY(command(toolbar, "revert")->isEnabled());
    command(toolbar, "blame")->trigger(); QPointer<EditorWindow> editor;
    const auto cleanupEditor = qScopeGuard([&] { if (editor) delete editor; });
    for (auto widget : QApplication::topLevelWidgets())
      if (auto candidate = qobject_cast<EditorWindow *>(widget)) editor = candidate;
    QVERIFY(editor); QCOMPARE(editor->widget()->revision(), original.shortId());
    editor->close(); QTRY_VERIFY(editor.isNull());
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("file.txt")));
    for (const auto id : {"cherryPick", "revert"}) {
      command(toolbar, id)->trigger();
      QTRY_VERIFY(view->findChild<QDialog *>("NativeReplayDialog"));
      QPointer<QDialog> review = view->findChild<QDialog *>("NativeReplayDialog");
      const auto commits = review->findChild<QTreeWidget *>("ReplayCommits"); QVERIFY(commits);
      QCOMPARE(commits->topLevelItemCount(), 1);
      QCOMPARE(commits->topLevelItem(0)->data(0, Qt::UserRole).toString(), original.id().toString());
      review->reject(); QTRY_VERIFY(review.isNull()); window->activateWindow();
    }
    QCOMPARE(git(f.root, {"log", "-1", "--format=%s"}), QByteArray("Remove file"));
  }
  void conflictSolverCommandOpensSelectedConflict() {
    Preferences preferences; Fixture f;
    git(f.root, {"checkout", "-b", "incoming"});
    write(QDir(f.root).filePath("file.txt"), "incoming bytes\n"); git(f.root, {"add", "."});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Incoming"});
    git(f.root, {"checkout", "trunk"});
    write(QDir(f.root).filePath("file.txt"), "local bytes\n"); git(f.root, {"add", "."});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Local"});
    QProcess merge; merge.start("git", {"-C", f.root, "merge", "incoming"});
    QVERIFY(merge.waitForFinished(30000)); QCOMPARE(merge.exitCode(), 1);
    QVERIFY(!git(f.root, {"ls-files", "-u", "--", "file.txt"}).isEmpty());
    const auto before = read(QDir(f.root).filePath("file.txt"));
    QPointer<MainWindow> window = new MainWindow(f.local);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->show(); auto view = window->currentView(); Test::refresh(view, true);
    auto panel = view->findChild<DoubleTreeWidget *>(); QVERIFY(panel);
    QTRY_VERIFY(!panel->isLoadingDiff() && selectFile(panel, "file.txt"));
    auto toolbar = window->toolBar(); toolbar->applyCommands({"conflictSolver"}, false); toolbar->updateRepository();
    auto action = command(toolbar, "conflictSolver"); QVERIFY(action && action->isEnabled()); action->trigger();
    QTRY_VERIFY(window->findChild<ConflictSolverDialog *>());
    window->findChild<ConflictSolverDialog *>()->reject();
    QCOMPARE(read(QDir(f.root).filePath("file.txt")), before);
    QVERIFY(!git(f.root, {"ls-files", "-u", "--", "file.txt"}).isEmpty());
  }
  void initTestCase() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
  }
  void pressedFeedbackInBothToolbarModes() {
    Preferences preferences;
    Test::ScratchRepository repository;
    repository->appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1000, 700);
    window->show();
    auto toolbar = window->toolBar();
    for (bool textBelowIcons : {false, true}) {
      toolbar->applyCommands({"perspective"}, textBelowIcons);
      auto action = command(toolbar, "perspective"); QVERIFY(action);
      auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
      QVERIFY(button && button->isEnabled());
      const QImage idle = button->grab().toImage();
      button->setDown(true);
      const QImage pressed = button->grab().toImage();
      button->setDown(false);
      QVERIFY2(changedPixels(idle, pressed) > idle.width() * idle.height() / 4,
               "Toolbar press must change the button surface visibly");
      const QString screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!screenshots.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshots));
        const QString mode = textBelowIcons ? "text" : "compact";
        QVERIFY(idle.save(QDir(screenshots).filePath("toolbar-" + mode + "-idle.png")));
        QVERIFY(pressed.save(QDir(screenshots).filePath("toolbar-" + mode + "-pressed.png")));
      }

      button->setCheckable(true);
      button->setChecked(true);
      const QImage checked = button->grab().toImage();
      button->setDown(true);
      const QImage checkedPressed = button->grab().toImage();
      button->setDown(false);
      QVERIFY2(changedPixels(checked, checkedPressed) > checked.width() * checked.height() / 4,
               "A checked toolbar button must still show a distinct press");
      if (!screenshots.isEmpty()) {
        const QString mode = textBelowIcons ? "text" : "compact";
        QVERIFY(checkedPressed.save(QDir(screenshots).filePath("toolbar-" + mode + "-checked-pressed.png")));
      }
    }
  }
  void rightClickOpensExistingDropdownWithIcons() {
    Preferences preferences; Fixture f;
    git::GitFlow engine(f.root); QVERIFY2(!git::GitFlow::version().isEmpty(), "Pinned Git Flow engine required");
    QVERIFY(flow(engine, git::GitFlow::initializeArguments(true, "trunk", {}, {})));
    write(QDir(f.root).filePath("file.txt"), "stash bytes\n"); git(f.root, {"stash", "push", "-m", "Toolbar stash"});
    QPointer<MainWindow> window = new MainWindow(f.local); const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1500, 950); window->show(); Test::refresh(window->currentView(), false);
    auto toolbar = window->toolBar(); toolbar->applyCommands({"fetch", "sync", "applyStash", "gitFlow", "spacer"}, true); toolbar->updateRepository();
    auto primary = command(toolbar, "gitFlow"); QVERIFY(primary);
    QTRY_COMPARE_WITH_TIMEOUT(primary->property("flowPrimaryAction").toString(), QString("start"), 15000);
    for (const auto id : {"fetch", "sync", "applyStash", "gitFlow"}) {
      auto action = command(toolbar, id); QVERIFY(action);
      auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY2(button, id);
      auto expected = button->menu() ? button->menu() : action->menu(); QVERIFY2(expected, id);
      QContextMenuEvent context(QContextMenuEvent::Mouse, button->rect().center(), button->mapToGlobal(button->rect().center()));
      QApplication::sendEvent(button, &context); QTRY_VERIFY(expected->isVisible());
      QVERIFY(!expected->actions().isEmpty());
      for (auto item : expected->actions()) if (!item->isSeparator()) QVERIFY2(!item->icon().isNull(), qPrintable(item->text()));
      QCOMPARE(QApplication::activePopupWidget(), expected); expected->hide();
    }
    bool compactShown = false;
    QTimer::singleShot(0, toolbar, [&compactShown] {
      auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (menu) { compactShown = menu->findChild<QAction *>("ToolbarCompactMode"); menu->close(); }
    });
    QContextMenuEvent empty(QContextMenuEvent::Mouse, QPoint(toolbar->width() - 3, toolbar->height() / 2), toolbar->mapToGlobal(QPoint(toolbar->width() - 3, toolbar->height() / 2)));
    QApplication::sendEvent(toolbar, &empty); QVERIFY(compactShown);
  }
  void standaloneFlowCommandsPersistWithoutDropdownAndPrefillContext() {
    Preferences preferences; Fixture f; git::GitFlow engine(f.root);
    QVERIFY(!git::GitFlow::version().isEmpty()); QVERIFY(flow(engine, git::GitFlow::initializeArguments(true, "trunk", {}, {})));
    QVERIFY(flow(engine, git::GitFlow::operationArguments("feature", "start", "standalone", {})));
    write(QDir(f.root).filePath("feature.txt"), "feature bytes\n"); git(f.root, {"add", "."}); git(f.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Feature"});
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = read(f.local->dir().filePath("index"));
    QPointer<MainWindow> window = new MainWindow(f.local); const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1550, 950); window->show(); Test::refresh(window->currentView(), false);
    const QStringList ids{"flowStartFeature", "flowFinishFeature", "flowIntegrate", "flowTrackFeature", "flowConfigure", "fetchAll", "fetchMore", "syncPushThenPull", "syncPullThenPush", "applyLatestStash"};
    auto toolbar = window->toolBar(); toolbar->applyCommands(ids, false); toolbar->updateRepository(); QCOMPARE(toolbar->commandIds(), ids);
    auto finishCommand = command(toolbar, "flowFinishFeature"); QVERIFY(finishCommand);
    QTRY_VERIFY_WITH_TIMEOUT(finishCommand->isEnabled(), 15000);
    for (const auto &id : ids) {
      auto action = command(toolbar, id); QVERIFY2(action, qPrintable(id)); QVERIFY2(!action->icon().isNull(), qPrintable(id));
      auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button); QVERIFY(!action->menu() && !button->menu());
    }
    for (const auto &id : {QString("flowStartFeature"), QString("flowFinishFeature"), QString("flowIntegrate"), QString("flowConfigure")}) {
      auto action = command(toolbar, id); QVERIFY(action->isEnabled()); auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
      QTest::mouseClick(button, Qt::LeftButton); auto view = window->currentView(); QTRY_VERIFY(view->findChild<GitFlowDialog *>());
      QPointer<GitFlowDialog> dialog = view->findChild<GitFlowDialog *>();
      if (id == "flowConfigure") QCOMPARE(dialog->windowTitle(), QString("Configure Git Flow"));
      else {
        QCOMPARE(dialog->findChild<QComboBox *>("FlowTopic")->currentData().toString(), QString("feature"));
        QCOMPARE(dialog->findChild<QComboBox *>("FlowOperation")->currentData().toString(), id == "flowStartFeature" ? QString("start") : id == "flowFinishFeature" ? QString("finish") : QString("update"));
        if (id != "flowStartFeature") QCOMPARE(dialog->findChild<QComboBox *>("FlowBranchName")->currentText(), QString("standalone"));
      }
      dialog->reject(); QTRY_VERIFY(dialog.isNull()); window->activateWindow();
    }
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(f.local->dir().filePath("index")), index);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
    window = new MainWindow(f.local); window->show(); toolbar = window->toolBar(); QCOMPARE(toolbar->commandIds(), ids);
    for (const auto &id : ids) QVERIFY(!qobject_cast<QToolButton *>(toolbar->widgetForAction(command(toolbar, id)))->menu());
    git(f.root, {"checkout", "trunk"}); Test::refresh(window->currentView(), false); toolbar->updateRepository();
    QTRY_VERIFY_WITH_TIMEOUT(command(toolbar, "flowStartFeature")->isEnabled(), 15000);
    QVERIFY(!command(toolbar, "flowFinishFeature")->isEnabled());
  }
  void standaloneSyncExecutesItsExplicitOrder_data() {
    QTest::addColumn<bool>("pushFirst"); QTest::newRow("Push then Pull") << true; QTest::newRow("Pull then Push") << false;
  }
  void standaloneSyncExecutesItsExplicitOrder() {
    QFETCH(bool, pushFirst); Preferences preferences; Fixture f;
    const auto prompt = Settings::instance()->prompt(Prompt::Kind::Merge);
    const auto restore = qScopeGuard([prompt] { Settings::instance()->setPrompt(Prompt::Kind::Merge, prompt); }); Settings::instance()->setPrompt(Prompt::Kind::Merge, false);
    write(QDir(f.root).filePath("local.txt"), "published bytes\n"); git(f.root, {"add", "."}); git(f.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Local"});
    const auto head = git(f.root, {"rev-parse", "HEAD"}); QSettings().setValue("remote/syncPushFirst", !pushFirst);
    QPointer<MainWindow> window = new MainWindow(f.local); const auto cleanup = qScopeGuard([&] { if (window) delete window; }); window->show();
    auto view = window->currentView(); Test::refresh(view, false); auto toolbar = window->toolBar();
    const auto id = pushFirst ? QString("syncPushThenPull") : QString("syncPullThenPush"); toolbar->applyCommands({id}, false); toolbar->updateRepository();
    auto action = command(toolbar, id); QVERIFY(action && action->isEnabled()); auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button && !button->menu());
    QSignalSpy completed(view, &RepoView::remoteOperationFinished); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 15000);
    QCOMPARE(completed[0][0].toString(), pushFirst ? QString("push") : QString("fetch"));
    QCOMPARE(completed[1][0].toString(), pushFirst ? QString("fetch") : QString("push"));
    QVERIFY(completed[0][1].toBool() && completed[1][1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/trunk"}), head); QCOMPARE(QSettings().value("remote/syncPushFirst").toBool(), !pushFirst);
  }
};
TEST_MAIN(TestToolbarMenus)
#include "ToolbarMenus.moc"
