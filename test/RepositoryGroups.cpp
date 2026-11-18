// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "conf/RepositoryGroups.h"
#include "conf/RecentRepositories.h"
#include "conf/RecentRepository.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/SideBar.h"
#include "ui/TabWidget.h"
#include <QAbstractItemModelTester>
#include <QFile>
#include <QFont>
#include <QLineEdit>
#include <QMimeData>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QMessageBox>
#include <QTreeView>

class TestRepositoryGroups : public QObject {
  Q_OBJECT
  static QModelIndex named(QAbstractItemModel *model, const QString &name,
                           const QModelIndex &parent = {}) {
    for (int i = 0; i < model->rowCount(parent); ++i) {
      const auto index = model->index(i, 0, parent);
      if (index.data().toString() == name) return index;
    }
    return {};
  }
private slots:
  void remoteUnavailableDiagnostics_data() {
    QTest::addColumn<QString>("reason");
    QTest::addColumn<bool>("unavailable");
    QTest::newRow("ssh-server") << QString("ERROR: Repository not found.") << true;
    QTest::newRow("sideband-after-generic-error") << QString("early EOF\nERROR: Repository not found.") << true;
    QTest::newRow("git-daemon") << QString("access denied or repository not exported: /missing.git") << true;
    QTest::newRow("gitlab-project") << QString("The project you were looking for could not be found or you don't have permission to view it.") << true;
    QTest::newRow("native-ssh") << QString("'/missing.git' does not appear to be a git repository") << true;
    QTest::newRow("network-timeout") << QString("Connection timed out") << false;
    QTest::newRow("ssh-auth") << QString("Permission denied (publickey).") << false;
    QTest::newRow("generic-early-eof") << QString("early EOF") << false;
  }
  void remoteUnavailableDiagnostics() {
    QFETCH(QString, reason); QFETCH(bool, unavailable);
    Test::ScratchRepository repo;
    repo->appConfig().setValue("autofetch.enable", false);
    const auto remote = repo->addRemote("origin", "https://example.invalid/missing.git");
    MainWindow window(repo);
    auto sidebar = window.findChild<SideBar *>();
    QVERIFY(sidebar);
    sidebar->recordFetch(repo->dir(false).path(), "origin", remote.url(), remote.url(), false, reason);
    QCOMPARE(sidebar->unavailableRemotes(repo->dir(false).path()).contains("origin"), unavailable);
  }
  void actualAutomaticFetchMarksMissingRemote_data() {
    QTest::addColumn<QByteArray>("serverError");
    QTest::newRow("repository-not-found") << QByteArray("Repository not found");
    QTest::newRow("repository-not-exported") << QByteArray("access denied or repository not exported: /missing.git");
  }
  void actualAutomaticFetchMarksMissingRemote() {
    QFETCH(QByteArray, serverError);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    connect(&server, &QTcpServer::newConnection, &server, [&] {
      auto socket = server.nextPendingConnection();
      connect(socket, &QTcpSocket::readyRead, socket, [socket, serverError] {
        socket->readAll();
        const auto payload = "ERR " + serverError + '\n';
        socket->write(QByteArray::number(payload.size() + 4, 16).rightJustified(4, '0') + payload);
        socket->disconnectFromHost();
      });
    });
    Test::ScratchRepository repo;
    repo->appConfig().setValue("autofetch.enable", false);
    repo->addRemote("origin", QString("git://127.0.0.1:%1/missing.git").arg(server.serverPort()));
    MainWindow window(repo);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto view = window.currentView();
    auto sidebar = window.findChild<SideBar *>();
    auto tree = sidebar->findChild<QTreeView *>("RepositoriesTree");
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    repo->appConfig().setValue("autofetch.enable", true);
    view->startFetchTimer();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.first()[1].toBool());
    QTRY_VERIFY(sidebar->unavailableRemotes(repo->dir(false).path()).contains("origin"));
    auto firstOpenRow = [tree] {
      return tree->model()->index(0, 0, named(tree->model(), "Open"));
    };
    QTRY_VERIFY(firstOpenRow().data(Qt::FontRole).value<QFont>().strikeOut());
    QVERIFY(firstOpenRow().data(Qt::ToolTipRole).toString().contains(QString::fromUtf8(serverError)));
    QVERIFY(window.findChildren<QMessageBox *>().isEmpty());
  }
  void persistentGroupsDoNotChangeRepositories() {
    QSettings().remove("repositories/groups");
    QTemporaryDir dir;
    const auto path = dir.filePath("not-yet-present");
    RepositoryGroups groups;
    const auto first = groups.create("Personal");
    const auto second = groups.create("Work");
    QVERIFY(!first.isEmpty() && !second.isEmpty());
    QVERIFY(groups.create(" personal ").isEmpty());
    QVERIFY(groups.create(" \t").isEmpty());
    QVERIFY(groups.addRepository(first, path));
    QVERIFY(!groups.addRepository(first, path + "/../not-yet-present"));
    QVERIFY(groups.addRepository(second, path));
    QVERIFY(groups.rename(first, "Projects"));
    QVERIFY(!groups.rename(first, "work"));
    RepositoryGroups restored;
    QCOMPARE(restored.groups().size(), 2);
    QCOMPARE(restored.groups().first().id, first);
    QCOMPARE(restored.groups().first().name, QString("Projects"));
    QCOMPARE(restored.groups().first().paths, QStringList{path});
    QVERIFY(groups.remove(first));
    QVERIFY(!QFileInfo::exists(path));
    QCOMPARE(groups.groups().first().paths, QStringList{path});
#ifdef Q_OS_UNIX
    const auto target = dir.filePath("target");
    QVERIFY(QDir().mkpath(target));
    QVERIFY(QFile::link(target, path));
    QVERIFY(!groups.addRepository(second, target));
#endif
    QVERIFY(groups.removeRepository(second, path));
    QCOMPARE(groups.groups().first().paths.size(), 0);
    QSettings().remove("repositories/groups");
  }

  void filteringGroupingSwitchingAndReopening() {
    Test::ScratchRepository first, second;
    QSettings().remove("repositories/groups");
    QSettings().remove("repositories/collapsed");
    auto groups = RepositoryGroups::instance();
    const auto id = groups->create("Personal projects");
    QVERIFY(groups->addRepository(id, first->dir(false).path()));
    QPointer<MainWindow> window = new MainWindow(first);
    window->resize(1600, 1000); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto tabs = window->findChild<TabWidget *>();
    window->addTab(second);
    tabs->setTabText(1, "Other repository");
    tabs->setCurrentIndex(1);
    auto sidebar = window->findChild<SideBar *>();
    auto filter = sidebar->findChild<QLineEdit *>("RepositoriesFilter");
    auto tree = sidebar->findChild<QTreeView *>("RepositoriesTree");
    auto model = tree->model();
    QAbstractItemModelTester modelTester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    QTRY_VERIFY(named(model, "Personal projects").isValid());
    QTRY_COMPARE(model->rowCount(named(model, "Open")), 2);
    QTRY_COMPARE(tree->currentIndex().data(Qt::UserRole).toString(), RepositoryGroups::normalizedPath(second->dir(false).path()));
    tabs->setCurrentIndex(0);
    QTRY_COMPARE(tree->currentIndex().data(Qt::UserRole).toString(), RepositoryGroups::normalizedPath(first->dir(false).path()));
    const auto group = named(model, "Personal projects");
    QVERIFY(!group.data(Qt::DecorationRole).value<QIcon>().isNull());
    tree->collapse(group);
    filter->setText("personal");
    QCOMPARE(model->rowCount(), 1);
    QCOMPARE(model->rowCount(model->index(0, 0)), 1);
    QVERIFY(tree->isExpanded(model->index(0, 0)));
    filter->clear();
    QVERIFY(!tree->isExpanded(named(model, "Personal projects")));

    filter->setText(second->dir(false).path());
    const auto opened = named(model, "Open");
    QCOMPARE(model->rowCount(opened), 1);
    const auto leaf = model->index(0, 0, opened);
    QCOMPARE(leaf.data().toString(), QString("Other repository"));
    const auto point = tree->visualRect(leaf).center();
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_COMPARE(tabs->currentIndex(), 1);
    filter->clear();
    QTRY_COMPARE(model->rowCount(named(model, "Open")), 2);

    const auto source = model->index(1, 0, named(model, "Open"));
    QScopedPointer<QMimeData> data(model->mimeData({source}));
    const auto target = named(model, "Personal projects");
    QVERIFY(model->dropMimeData(data.data(), Qt::CopyAction, -1, -1, target));
    QTRY_COMPARE(model->rowCount(named(model, "Personal projects")), 2);
    QVERIFY(groups->rename(id, "Renamed projects"));
    QTRY_VERIFY(named(model, "Renamed projects").isValid());
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      window->currentView()->setWorkspaceLayout(layout);
      QVERIFY(sidebar->isVisible());
      QVERIFY(named(model, "Renamed projects").isValid());
    }
    const auto screenshot = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshot.isEmpty()) {
      QDir().mkpath(screenshot);
      tree->expand(named(model, "Renamed projects"));
      QVERIFY(window->grab().save(QDir(screenshot).filePath("repository-groups.png")));
    }
    window->close(); QTRY_VERIFY(window.isNull());
    QPointer<MainWindow> reopened = new MainWindow(first);
    reopened->show();
    auto reopenedTree = reopened->findChild<QTreeView *>("RepositoriesTree");
    QTRY_VERIFY(named(reopenedTree->model(), "Renamed projects").isValid());
    QVERIFY(groups->remove(id));
    QVERIFY(QFileInfo::exists(first->dir(false).path()));
    QVERIFY(QFileInfo::exists(second->dir(false).path()));
    reopened->close(); QTRY_VERIFY(reopened.isNull());
  }

  void unavailableRemoteMarksEveryRepositoryRow() {
    Test::ScratchRepository repo;
    QTemporaryDir bare;
    QCOMPARE(QProcess::execute("git", {"init", "--bare", bare.path()}), 0);
    repo->appConfig().setValue("autofetch.enable", false);
    const auto path = repo->dir(false).path();
    const auto origin = repo->addRemote("origin", "https://example.invalid/missing.git");
    const auto backup = repo->addRemote("backup", bare.path());
    QSettings().remove("repositories/groups");
    auto groups = RepositoryGroups::instance();
    const auto groupId = groups->create("Unavailable fixture");
    QVERIFY(groups->addRepository(groupId, path));
    RecentRepositories::instance()->add(path);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto sidebar = window->findChild<SideBar *>();
    auto tree = sidebar->findChild<QTreeView *>("RepositoriesTree");
    auto filter = sidebar->findChild<QLineEdit *>("RepositoriesFilter");
    auto model = tree->model();
    auto leaf = [model, &path](const QString &section) {
      const auto root = named(model, section);
      for (int i = 0; i < model->rowCount(root); ++i) {
        const auto index = model->index(i, 0, root);
        if (index.data(Qt::UserRole).toString() == RepositoryGroups::normalizedPath(path)) return index;
      }
      return QModelIndex();
    };
    QTRY_VERIFY(leaf("Open").isValid() && leaf("Recent").isValid() && leaf("Unavailable fixture").isValid());
    auto state = sidebar;
    const auto unavailable = QString("Repository not found");
    state->recordFetch(path, "origin", origin.url(), origin.url(), false, unavailable);
    for (const auto &section : {"Open", "Recent", "Unavailable fixture"}) {
      QTRY_VERIFY(leaf(section).data(Qt::FontRole).value<QFont>().strikeOut());
      QVERIFY(leaf(section).data(Qt::ToolTipRole).toString().contains("origin"));
      QVERIFY(leaf(section).data(Qt::ToolTipRole).toString().contains(unavailable));
      QVERIFY(!leaf(section).data(Qt::ToolTipRole).toString().contains("example.invalid"));
    }
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      tree->expandAll();
      QTest::qWait(50);
      QVERIFY(QDir().mkpath(screenshots));
      QVERIFY(sidebar->grab().save(QDir(screenshots).filePath("unavailable-repository.png")));
    }
    filter->setText("Unavailable fixture");
    QTRY_VERIFY(leaf("Unavailable fixture").data(Qt::FontRole).value<QFont>().strikeOut());
    filter->clear();
    state->recordFetch(path, "backup", backup.url(), backup.url(), false, unavailable);
    QTRY_VERIFY(leaf("Open").data(Qt::ToolTipRole).toString().contains("backup"));
    state->recordFetch(path, "origin", origin.url(), origin.url(), true, {});
    QTRY_VERIFY(leaf("Open").data(Qt::ToolTipRole).toString().contains("backup") &&
                !leaf("Open").data(Qt::ToolTipRole).toString().contains("origin"));
    state->recordFetch(path, "backup", backup.url(), backup.url(), false, "Connection timed out");
    QVERIFY(leaf("Open").data(Qt::FontRole).value<QFont>().strikeOut());
    state->recordFetch(path, "origin", origin.url(), "https://example.invalid/new.git", false, unavailable);
    QVERIFY(!state->unavailableRemotes(path).contains("origin"));
    QSignalSpy finished(window->currentView(), &RepoView::remoteOperationFinished);
    window->currentView()->fetch(backup, false, true);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(finished.first().at(1).toBool());
    QTRY_VERIFY(!leaf("Open").data(Qt::FontRole).value<QFont>().strikeOut());
    state->recordFetch(path, "backup", backup.url(), backup.url(), false, "Connection timed out");
    QTRY_VERIFY(!leaf("Open").data(Qt::FontRole).value<QFont>().strikeOut());
    groups->remove(groupId);
    auto recent = RecentRepositories::instance();
    for (int i = recent->count() - 1; i >= 0; --i)
      if (RepositoryGroups::normalizedPath(recent->repository(i)->gitpath()) ==
          RepositoryGroups::normalizedPath(path)) recent->remove(i);
    window->close();
    QTRY_VERIFY(window.isNull());
  }
};

TEST_MAIN(TestRepositoryGroups)
#include "RepositoryGroups.moc"
