// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/RemoteActions.h"
#include "ui/ToolBar.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "git/Index.h"
#include "log/LogEntry.h"
#include <QFile>
#include <QMenu>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QToolButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QHostAddress>
#include <climits>

class TestRemoteActions : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static QString diagnostics(RepoView *view, const QSignalSpy &completed) {
    QStringList messages;
    for (const auto &operation : completed)
      messages << operation[0].toString() + ": " + (operation[1].toBool() ? "success" : "failure");
    for (const auto *entry : view->findChildren<LogEntry *>())
      if (entry->kind() == LogEntry::Error) messages << entry->text();
    return messages.join('\n');
  }
  struct Fixture {
    Test::ScratchRepository local;
    QTemporaryDir storage;
    QString root, bare, other;
    Fixture() {
      root = local->workdir().path();
      local->appConfig().setValue("autofetch.enable", false);
      bare = storage.filePath("remote.git");
      other = storage.filePath("other");
      write(QDir(root).filePath("shared.txt"), "base\n");
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"});
      git(storage.path(), {"init", "--bare", bare});
      git(root, {"remote", "add", "origin", bare});
      git(root, {"push", "-u", "origin", "main"});
      git(bare, {"symbolic-ref", "HEAD", "refs/heads/main"});
      git(storage.path(), {"clone", bare, other});
      git(other, {"config", "user.name", "Fixture"});
      git(other, {"config", "user.email", "fixture@example.invalid"});
    }
    void commit(const QString &workdir, const QString &name, const QByteArray &bytes) {
      write(QDir(workdir).filePath(name), bytes);
      git(workdir, {"add", "--", name});
      git(workdir, {"-c", "commit.gpgsign=false", "commit", "-m", name});
    }
    void publishOther() { git(other, {"push", "origin", "main"}); }
  };
private slots:
  void synchronizeHonorsOrderAndMergePolicy_data() {
    QTest::addColumn<bool>("pushFirst");
    QTest::addColumn<bool>("remoteAhead");
    QTest::addColumn<bool>("diverged");
    QTest::addColumn<bool>("rebase");
    QTest::newRow("push then pull") << true << false << false << false;
    QTest::newRow("pull then push fast-forward") << false << true << false << false;
    QTest::newRow("pull then push merge") << false << true << true << false;
    QTest::newRow("pull then push rebase") << false << true << true << true;
  }
  void synchronizeHonorsOrderAndMergePolicy() {
    QFETCH(bool, pushFirst);
    QFETCH(bool, remoteAhead);
    QFETCH(bool, diverged);
    QFETCH(bool, rebase);
    Fixture fixture;
    const auto prompt = Settings::instance()->prompt(Prompt::Kind::Merge);
    const auto restore = qScopeGuard([prompt] { Settings::instance()->setPrompt(Prompt::Kind::Merge, prompt); });
    Settings::instance()->setPrompt(Prompt::Kind::Merge, false);
    if (!remoteAhead || diverged) fixture.commit(fixture.root, "local.txt", "local commit\n");
    if (remoteAhead) { fixture.commit(fixture.other, "remote.txt", "remote commit\n"); fixture.publishOther(); }
    git(fixture.root, {"config", "pull.rebase", rebase ? "true" : "false"});
    QPointer<MainWindow> window = new MainWindow(fixture.local);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    if (diverged && !rebase) fixture.local->appConfig().setValue("autopush.enable", true);
    QSignalSpy completed(view, &RepoView::remoteOperationFinished);
    view->synchronize(pushFirst);
    QTRY_VERIFY2_WITH_TIMEOUT(completed.size() == 2, qPrintable(diagnostics(view, completed)), 10000);
    QCOMPARE(completed[0][0].toString(), pushFirst ? QString("push") : QString("fetch"));
    QCOMPARE(completed[1][0].toString(), pushFirst ? QString("fetch") : QString("push"));
    QVERIFY(completed[0][1].toBool() && completed[1][1].toBool());
    QTRY_COMPARE(git(fixture.bare, {"rev-parse", "refs/heads/main"}), git(fixture.root, {"rev-parse", "HEAD"}));
    QCOMPARE(fixture.local->state(), int(GIT_REPOSITORY_STATE_NONE));
    if (remoteAhead) QCOMPARE(read(QDir(fixture.root).filePath("remote.txt")), QByteArray("remote commit\n"));
    if (!remoteAhead || diverged) QCOMPARE(read(QDir(fixture.root).filePath("local.txt")), QByteArray("local commit\n"));
    if (diverged) {
      const auto parents = git(fixture.root, {"rev-list", "--parents", "-n", "1", "HEAD"}).split(' ');
      QCOMPARE(parents.size(), rebase ? 2 : 3);
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void synchronizeStopsAfterFirstFailure_data() {
    QTest::addColumn<QString>("failure");
    QTest::newRow("rejected push") << QString("push");
    QTest::newRow("failed fetch") << QString("fetch");
    QTest::newRow("merge conflict") << QString("merge");
    QTest::newRow("rebase conflict") << QString("rebase");
  }
  void synchronizeStopsAfterFirstFailure() {
    QFETCH(QString, failure);
    Fixture fixture;
    const bool conflict = failure == "merge" || failure == "rebase";
    fixture.commit(fixture.root, conflict ? "shared.txt" : "local.txt", "local side\n");
    fixture.commit(fixture.other, conflict ? "shared.txt" : "remote.txt", "remote side\n");
    fixture.publishOther();
    const auto localHead = git(fixture.root, {"rev-parse", "HEAD"});
    const auto remoteHead = git(fixture.bare, {"rev-parse", "refs/heads/main"});
    if (failure == "fetch") git(fixture.root, {"remote", "set-url", "origin", fixture.storage.filePath("missing.git")});
    git(fixture.root, {"config", "pull.rebase", failure == "rebase" ? "true" : "false"});
    QPointer<MainWindow> window = new MainWindow(fixture.local);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    QSignalSpy completed(view, &RepoView::remoteOperationFinished);
    view->synchronize(failure == "push");
    QTRY_VERIFY_WITH_TIMEOUT(!completed.isEmpty(), 10000);
    if (conflict) QTRY_VERIFY(fixture.local->index().hasConflicts());
    QCoreApplication::processEvents();
    QCOMPARE(completed.size(), 1);
    QCOMPARE(completed[0][0].toString(), failure == "push" ? QString("push") : QString("fetch"));
    QCOMPARE(completed[0][1].toBool(), conflict);
    QCOMPARE(git(fixture.bare, {"rev-parse", "refs/heads/main"}), remoteHead);
    if (failure != "rebase") QCOMPARE(git(fixture.root, {"rev-parse", "HEAD"}), localHead);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void dropdownsPinRepositoryAndApplyFreshStashIdentity() {
    Fixture fixture;
    const auto oldTracking = git(fixture.root, {"rev-parse", "refs/remotes/origin/main"});
    fixture.commit(fixture.other, "remote.txt", "newly fetched\n");
    fixture.publishOther();
    Test::ScratchRepository second;
    const auto secondPath = second->workdir().path();
    write(QDir(secondPath).filePath("unrelated.txt"), "untouched\n");
    QWidget menus;
    QPointer<MainWindow> window = new MainWindow(fixture.local);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto first = window->currentView();
    Test::refresh(first, false);
    auto toolbar = window->toolBar();
    toolbar->applyCommands({"pull", "fetch", "sync", "applyStash"}, true);
    for (auto action : toolbar->actions()) {
      const auto id = action->property("toolbarCommandId").toString();
      if (id != "pull" && id != "fetch" && id != "sync" && id != "applyStash") continue;
      auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
      if (id == "pull") {
        QVERIFY(button && !button->menu());
        QVERIFY(!action->menu());
        continue;
      }
      QVERIFY(button && button->menu());
      QCOMPARE(button->popupMode(), QToolButton::MenuButtonPopup);
      QVERIFY(!action->menu());
    }
    RepoView *current = first;
    const auto provider = [&current] { return current; };
    auto fetchMenu = RemoteActions::fetchMenu(&menus, provider);
    fetchMenu->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    QCOMPARE(fetchMenu->actions().size(), 2);
    QVERIFY(!fetchMenu->findChild<QAction *>("remote.fetch"));
    auto fetch = fetchMenu->findChild<QAction *>("remote.fetchAll");
    QVERIFY(fetch && fetch->isEnabled());
    current = window->addTab(second);
    QSignalSpy fetched(first, &RepoView::remoteOperationFinished);
    fetch->trigger();
    fetchMenu->close();
    QTRY_COMPARE_WITH_TIMEOUT(fetched.size(), 1, 10000);
    QVERIFY(fetched[0][1].toBool());
    QVERIFY(git(fixture.root, {"rev-parse", "refs/remotes/origin/main"}) != oldTracking);
    QVERIFY(!QFile::exists(QDir(secondPath).filePath("remote.txt")));
    current = first;
    write(QDir(fixture.root).filePath("shared.txt"), "older stash\n");
    const auto older = fixture.local->stash("Older");
    write(QDir(fixture.root).filePath("shared.txt"), "newer stash\n");
    QVERIFY(fixture.local->stash("Newer").isValid());
    auto apply = RemoteActions::applyStashMenu(&menus, provider);
    apply->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    QAction *selected = nullptr;
    for (auto action : apply->actions()) if (action->data().toString() == older.id().toString()) selected = action;
    QVERIFY(selected);
    write(QDir(fixture.root).filePath("shared.txt"), "externally inserted stash\n");
    QVERIFY(fixture.local->stash("External insertion").isValid());
    current = window->addTab(second);
    selected->trigger();
    // Stash apply is now deliberately asynchronous (including smudge filters).
    // Wait for the pinned view's actual completion, not an arbitrary delay.
    QVERIFY(first->isRepositoryOperationRunning());
    apply->close();
    QTRY_VERIFY_WITH_TIMEOUT(!first->isRepositoryOperationRunning(), 15000);
    QCOMPARE(read(QDir(fixture.root).filePath("shared.txt")), QByteArray("older stash\n"));
    QCOMPARE(fixture.local->stashes().size(), 3);
    QCOMPARE(read(QDir(secondPath).filePath("unrelated.txt")), QByteArray("untouched\n"));
    const auto previousOrder = QSettings().value("remote/syncPushFirst");
    auto sync = RemoteActions::syncMenu(&menus, provider);
    sync->findChild<QAction *>("sync.pullThenPush")->trigger();
    QVERIFY(!RemoteActions::pushFirst());
    auto reopened = RemoteActions::syncMenu(&menus, provider);
    reopened->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    QVERIFY(reopened->findChild<QAction *>("sync.pullThenPush")->isChecked());
    reopened->close();
    QSettings().setValue("remote/syncPushFirst", previousOrder);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    selected->trigger();
  }
  void shallowFetchDepthAndUnshallowUseActualTransport() {
    Fixture fixture;
    for (int i = 0; i < 8; ++i) fixture.commit(fixture.other, "history.txt", QByteArray::number(i));
    fixture.publishOther();
    QTcpServer reservation;
    QVERIFY(reservation.listen(QHostAddress::LocalHost, 0));
    const auto port = reservation.serverPort();
    reservation.close();
    QProcess daemon;
    daemon.start("git", {"daemon", "--reuseaddr", "--export-all", "--listen=127.0.0.1",
        "--port=" + QString::number(port), "--base-path=" + fixture.storage.path(), fixture.storage.path()});
    QVERIFY(daemon.waitForStarted());
    const auto stop = qScopeGuard([&daemon] { daemon.kill(); daemon.waitForFinished(); });
    QTcpSocket probe;
    QTRY_VERIFY_WITH_TIMEOUT(([&probe, port] {
      probe.abort();
      probe.connectToHost(QHostAddress::LocalHost, port);
      return probe.waitForConnected(100);
    })(), 5000);
    probe.abort();
    const auto url = QString("git://127.0.0.1:%1/remote.git").arg(port);
    const auto shallow = fixture.storage.filePath("shallow");
    QProcess clone;
    clone.start("git", {"clone", "--depth=2", url, shallow});
    QVERIFY(clone.waitForFinished(10000));
    QVERIFY2(clone.exitCode() == 0, clone.readAllStandardError().constData());
    auto repo = git::Repository::open(shallow);
    QVERIFY(repo.isValid());
    repo.appConfig().setValue("autofetch.enable", false);
    QVERIFY(repo.defaultRemote().isShallow());
    QCOMPARE(git(shallow, {"rev-list", "--count", "HEAD"}), QByteArray("2"));
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    QSignalSpy completed(view, &RepoView::remoteOperationFinished);
    view->fetch(repo.defaultRemote(), false, true, nullptr, nullptr, false, 5);
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 10000);
    QVERIFY(completed[0][1].toBool());
    QCOMPARE(git(shallow, {"rev-list", "--count", "HEAD"}), QByteArray("5"));
    view->fetch(repo.defaultRemote(), false, true, nullptr, nullptr, false, INT_MAX);
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 2, 10000);
    QVERIFY(completed[1][1].toBool());
    QCOMPARE(git(shallow, {"rev-parse", "--is-shallow-repository"}), QByteArray("false"));
    QCOMPARE(git(shallow, {"rev-list", "--count", "HEAD"}), QByteArray("9"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void pullWaitsForSubmoduleResultBeforePush_data() {
    QTest::addColumn<bool>("fail");
    QTest::newRow("updated submodule then push") << false;
    QTest::newRow("failed submodule stops push") << true;
  }
  void pullWaitsForSubmoduleResultBeforePush() {
    QFETCH(bool, fail);
    Fixture fixture;
    Test::ScratchRepository component;
    const auto componentRoot = component->workdir().path();
    fixture.commit(componentRoot, "module.txt", "old module\n");
    git(fixture.root, {"-c", "protocol.file.allow=always", "submodule", "add", componentRoot, "child"});
    git(fixture.root, {"-c", "commit.gpgsign=false", "commit", "-am", "Add child module"});
    git(fixture.root, {"push", "origin", "main"});
    git(fixture.other, {"pull", "--ff-only", "origin", "main"});
    git(fixture.other, {"-c", "protocol.file.allow=always", "submodule", "update", "--init"});
    const auto child = QDir(fixture.root).filePath("child");
    const auto originalChild = git(child, {"rev-parse", "HEAD"});
    fixture.commit(componentRoot, "module.txt", "updated module\n");
    const auto updatedChild = git(componentRoot, {"rev-parse", "HEAD"});
    const auto otherChild = QDir(fixture.other).filePath("child");
    git(otherChild, {"fetch", "origin"});
    git(otherChild, {"checkout", QString::fromLatin1(updatedChild)});
    git(fixture.other, {"add", "child"});
    git(fixture.other, {"-c", "commit.gpgsign=false", "commit", "-m", "Update child module"});
    fixture.publishOther();
    QString unavailable;
    const auto restore = qScopeGuard([&] {
      if (!unavailable.isEmpty()) QDir().rename(unavailable, componentRoot);
    });
    if (fail) {
      unavailable = componentRoot + "-unavailable";
      QVERIFY(QDir().rename(componentRoot, unavailable));
    }
    fixture.local->appConfig().setValue("autoupdate.enable", true);
    QPointer<MainWindow> window = new MainWindow(fixture.local);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    QSignalSpy completed(view, &RepoView::remoteOperationFinished);
    QByteArray childWhenPushed;
    connect(view, &RepoView::remoteOperationFinished, view, [&](const QString &operation, bool) {
      if (operation == "push") childWhenPushed = git(child, {"rev-parse", "HEAD"});
    });
    view->synchronize(false);
    QTRY_VERIFY_WITH_TIMEOUT(completed.size() >= 2, 10000);
    QCOMPARE(completed[0][0].toString(), QString("fetch"));
    QCOMPARE(completed[1][0].toString(), QString("submodule"));
    QCOMPARE(completed[1][1].toBool(), !fail);
    if (!fail) {
      QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 3, 10000);
      QCOMPARE(completed[2][0].toString(), QString("push"));
      QVERIFY(completed[2][1].toBool());
      QCOMPARE(childWhenPushed, updatedChild);
    } else {
      QCoreApplication::processEvents();
      QCOMPARE(completed.size(), 2);
      QCOMPARE(git(child, {"rev-parse", "HEAD"}), originalChild);
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestRemoteActions)
#include "RemoteActions.moc"
