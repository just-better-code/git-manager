// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/RemoteHistoryDialog.h"
#include <QCheckBox>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QTreeWidget>

class TestRemoteHistory : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment(); env.insert("GIT_OPTIONAL_LOCKS", "0");
    process.setProcessEnvironment(env);
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  struct Fixture {
    Test::ScratchRepository source;
    QTemporaryDir storage;
    QString bare, root;
    git::Repository repo;
    QPointer<MainWindow> window;
    Fixture() {
      const auto src = source->workdir().path();
      git(src, {"symbolic-ref", "HEAD", "refs/heads/main"});
      for (int i = 0; i < 7; ++i) {
        write(QDir(src).filePath("history.txt"), QByteArray::number(i) + '\n');
        git(src, {"add", "."});
        git(src, {"-c", "commit.gpgsign=false", "commit", "-m", "History " + QString::number(i)});
      }
      git(src, {"checkout", "-b", "feature"});
      git(src, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Feature"});
      git(src, {"checkout", "main"});
      bare = storage.filePath("remote.git"); root = storage.filePath("local");
      git(storage.path(), {"clone", "--bare", src, bare});
    }
    ~Fixture() { if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); } }
    RepoView *open(const QString &url = {}, int depth = 0) {
      QStringList args{"clone", "--single-branch", "-b", "main"};
      if (depth) args << "--depth" << QString::number(depth);
      git(storage.path(), args + QStringList{url.isEmpty() ? bare : url, root});
      repo = git::Repository::open(root); repo.appConfig().setValue("autofetch.enable", false);
      write(QDir(root).filePath("history.txt"), "staged version\n"); git(root, {"add", "history.txt"});
      write(QDir(root).filePath("history.txt"), "working version\r\nno newline");
      window = new MainWindow(repo); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window did not open");
      Test::refresh(window->currentView(), true);
      return window->currentView();
    }
    QByteArray config() const { return read(repo.dir().filePath("config")); }
    QByteArray index() const { return read(repo.dir().filePath("index")); }
    QByteArray localRefs() const { return git(root, {"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads/"}); }
    QByteArray allRefs() const { return git(root, {"for-each-ref", "--format=%(refname) %(objectname)"}); }
  };
  static int events(const QSignalSpy &spy, const QString &operation) {
    int count = 0; for (const auto &row : spy) if (row[0].toString() == operation) ++count; return count;
  }
  static QTreeWidgetItem *feature(RemoteHistoryDialog *dialog) {
    const auto tree = dialog->findChild<QTreeWidget *>("FetchMoreBranches");
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
      if (tree->topLevelItem(i)->text(0) == "feature") return tree->topLevelItem(i);
    return nullptr;
  }
private slots:
  void readOnlyCancelThenFetchAdditionalBranchAndRemember_data() {
    QTest::addColumn<bool>("rewrite");
    QTest::newRow("normal URL") << false;
    QTest::newRow("insteadOf URL") << true;
  }
  void readOnlyCancelThenFetchAdditionalBranchAndRemember() {
    QFETCH(bool, rewrite);
    Fixture f; auto view = f.open(); QSignalSpy done(view, &RepoView::remoteOperationFinished);
    if (rewrite) {
      git(f.root, {"config", "url.file://" + f.storage.path() + "/.insteadOf", "manager-test:"});
      git(f.root, {"remote", "set-url", "origin", "manager-test:remote.git"});
    }
    const auto config = f.config(), index = f.index(), refs = f.allRefs(), local = f.localRefs();
    const auto head = git(f.root, {"symbolic-ref", "HEAD"});
    const auto working = read(QDir(f.root).filePath("history.txt"));
    view->promptToFetchMore(); QPointer<RemoteHistoryDialog> dialog = view->findChild<RemoteHistoryDialog *>();
    QVERIFY(dialog); QTRY_COMPARE_WITH_TIMEOUT(events(done, "list"), 1, 10000);
    QVERIFY(feature(dialog)); QCOMPARE(f.config(), config); QCOMPARE(f.index(), index); QCOMPARE(f.allRefs(), refs);
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("fetch-more-branches.png")));
    dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(!dialog);
    QCOMPARE(f.config(), config); QCOMPARE(f.allRefs(), refs); QCOMPARE(read(QDir(f.root).filePath("history.txt")), working);
    const auto original = f.repo.lookupRemote("origin").fetchRefspecs();
    view->promptToFetchMore(); dialog = view->findChild<RemoteHistoryDialog *>();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "list"), 2, 10000); QVERIFY(feature(dialog));
    feature(dialog)->setCheckState(0, Qt::Checked); dialog->accept();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "fetch"), 1, 10000); QVERIFY(done.last()[1].toBool());
    QCOMPARE(git(f.root, {"rev-parse", "refs/remotes/origin/feature"}), git(f.bare, {"rev-parse", "feature"}));
    auto expected = original; expected << "+refs/heads/feature:refs/remotes/origin/feature";
    QCOMPARE(f.repo.lookupRemote("origin").fetchRefspecs(), expected);
    const auto src = f.source->workdir().path(); git(src, {"checkout", "feature"});
    git(src, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Next feature"});
    git(src, {"push", f.bare, "feature"});
    view->fetch(); QTRY_COMPARE_WITH_TIMEOUT(events(done, "fetch"), 2, 10000); QVERIFY(done.last()[1].toBool());
    QCOMPARE(git(f.root, {"rev-parse", "refs/remotes/origin/feature"}), git(f.bare, {"rev-parse", "feature"}));
    QCOMPARE(f.localRefs(), local); QCOMPARE(f.index(), index); QCOMPARE(read(QDir(f.root).filePath("history.txt")), working);
    QCOMPARE(git(f.root, {"symbolic-ref", "HEAD"}), head);
  }
  void staleRemoteSelectionAndLockedConfigAreNotOverwritten_data() {
    QTest::addColumn<bool>("url"); QTest::newRow("URL") << true; QTest::newRow("fetch mappings") << false;
  }
  void staleRemoteSelectionAndLockedConfigAreNotOverwritten() {
    QFETCH(bool, url);
    Fixture f; auto view = f.open(); QSignalSpy done(view, &RepoView::remoteOperationFinished);
    view->promptToFetchMore(); QPointer<RemoteHistoryDialog> dialog = view->findChild<RemoteHistoryDialog *>();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "list"), 1, 10000); QVERIFY(feature(dialog));
    feature(dialog)->setCheckState(0, Qt::Checked);
    auto remote = f.repo.lookupRemote("origin"); const auto oldUrl = remote.url(); const auto oldSpecs = remote.fetchRefspecs();
    if (url) git(f.root, {"remote", "set-url", "origin", f.storage.filePath("other.git")});
    else git(f.root, {"config", "--add", "remote.origin.fetch", "+refs/heads/other:refs/remotes/origin/other"});
    const auto config = f.config(), refs = f.allRefs(), index = f.index();
    QTimer::singleShot(0, dialog, [dialog] { if (dialog) if (auto warning = dialog->findChild<QMessageBox *>()) warning->accept(); });
    dialog->accept(); QVERIFY(dialog && dialog->isVisible()); QCOMPARE(events(done, "fetch"), 0);
    QVERIFY(!remote.rememberFetchRefspecs(oldUrl, oldSpecs, {"+refs/heads/feature:refs/remotes/origin/feature"}));
    QCOMPARE(f.config(), config); QCOMPARE(f.allRefs(), refs); QCOMPARE(f.index(), index);
    dialog->reject();
    remote = f.repo.lookupRemote("origin");
    write(f.repo.dir().filePath("config.lock"), "another operation");
    QVERIFY(!remote.rememberFetchRefspecs(remote.url(), remote.fetchRefspecs(), {"+refs/heads/feature:refs/remotes/origin/feature"}));
    QCOMPARE(f.config(), config); QVERIFY(QFile::remove(f.repo.dir().filePath("config.lock")));
  }
  void failedFetchAndSymbolicDestinationDoNotRememberBranches_data() {
    QTest::addColumn<bool>("symbolic"); QTest::newRow("remote disappeared") << false; QTest::newRow("symbolic destination") << true;
  }
  void failedFetchAndSymbolicDestinationDoNotRememberBranches() {
    QFETCH(bool, symbolic);
    Fixture f; auto view = f.open(); QSignalSpy done(view, &RepoView::remoteOperationFinished);
    view->promptToFetchMore(); QPointer<RemoteHistoryDialog> dialog = view->findChild<RemoteHistoryDialog *>();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "list"), 1, 10000); QVERIFY(feature(dialog));
    if (symbolic) {
      git(f.root, {"branch", "keep", "main"});
      git(f.root, {"symbolic-ref", "refs/remotes/origin/feature", "refs/heads/keep"});
    } else QVERIFY(QDir().rename(f.bare, f.bare + ".away"));
    const auto config = f.config(), refs = f.allRefs(), index = f.index();
    feature(dialog)->setCheckState(0, Qt::Checked); dialog->accept();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "fetch"), 1, 10000); QVERIFY(!done.last()[1].toBool());
    QVERIFY(view->findChild<QMessageBox *>("FetchErrorDialog"));
    QCOMPARE(f.config(), config); QCOMPARE(f.allRefs(), refs); QCOMPARE(f.index(), index);
    QCOMPARE(read(QDir(f.root).filePath("history.txt")), QByteArray("working version\r\nno newline"));
  }
  void absoluteDepthCanonicalDestinationsAndClosedQuery() {
    QVERIFY(git::Remote::supportsFetchDepth());
    Fixture f; QTcpServer reservation;
    QVERIFY2(reservation.listen(QHostAddress::LocalHost, 0), qPrintable(reservation.errorString()));
    const auto port = reservation.serverPort(); reservation.close();
    QProcess daemon;
    daemon.start("git", {"daemon", "--reuseaddr", "--export-all", "--listen=127.0.0.1", "--port=" + QString::number(port),
        "--base-path=" + f.storage.path(), f.storage.path()});
    QVERIFY(daemon.waitForStarted()); const auto stop = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
    QTcpSocket probe;
    QTRY_VERIFY_WITH_TIMEOUT(([&] { probe.abort(); probe.connectToHost(QHostAddress::LocalHost, port); return probe.waitForConnected(100); })(), 5000);
    probe.abort(); auto view = f.open(QString("git://127.0.0.1:%1/remote.git").arg(port), 2);
    QSignalSpy done(view, &RepoView::remoteOperationFinished);
    QCOMPARE(git(f.root, {"rev-list", "--count", "HEAD"}), QByteArray("2"));
    const auto local = f.localRefs(), index = f.index(), config = f.config();
    for (int depth : {5, 3, 0}) {
      view->promptToSetDepth(); auto dialog = view->findChild<RemoteHistoryDialog *>(); QVERIFY(dialog);
      dialog->findChild<QSpinBox *>("HistoryDepth")->setValue(depth ? depth : 100);
      dialog->findChild<QCheckBox *>("HistoryComplete")->setChecked(depth == 0);
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (depth == 5 && !shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("set-depth.png")));
      const int before = events(done, "fetch"); dialog->accept();
      QTRY_COMPARE_WITH_TIMEOUT(events(done, "fetch"), before + 1, 10000); QVERIFY(done.last()[1].toBool());
      QCOMPARE(git(f.root, {"rev-list", "--count", "HEAD"}), QByteArray::number(depth ? depth : 7));
      QCOMPARE(git(f.root, {"rev-parse", "--is-shallow-repository"}), depth ? QByteArray("true") : QByteArray("false"));
      QCOMPARE(f.localRefs(), local); QCOMPARE(f.index(), index); QCOMPARE(f.config(), config);
    }
    git(f.root, {"branch", "review", "main~1"}); const auto review = git(f.root, {"rev-parse", "review"});
    git(f.root, {"config", "--replace-all", "remote.origin.fetch", "+refs/heads/main:refs/heads/review"});
    const auto custom = f.config(); view->promptToSetDepth(); auto dialog = view->findChild<RemoteHistoryDialog *>();
    dialog->findChild<QSpinBox *>("HistoryDepth")->setValue(4); dialog->accept();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "fetch"), 4, 10000); QVERIFY(done.last()[1].toBool());
    QCOMPARE(git(f.root, {"rev-parse", "review"}), review); QCOMPARE(f.config(), custom);
    QTcpServer stalled; QVERIFY(stalled.listen(QHostAddress::LocalHost, 0));
    const auto stopQuery = qScopeGuard([&] {
      for (auto socket : stalled.findChildren<QTcpSocket *>()) socket->abort();
      stalled.close();
    });
    git(f.root, {"remote", "set-url", "origin", QString("git://127.0.0.1:%1/stalled").arg(stalled.serverPort())});
    const auto before = f.config(); view->promptToFetchMore(); QPointer<RemoteHistoryDialog> closing = view->findChild<RemoteHistoryDialog *>();
    const int lists = events(done, "list");
    QTRY_VERIFY_WITH_TIMEOUT(stalled.hasPendingConnections(), 5000);
    auto socket = stalled.nextPendingConnection(); QVERIFY(socket);
    closing->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(!closing);
    socket->abort(); delete socket; stalled.close();
    QTRY_COMPARE_WITH_TIMEOUT(events(done, "list"), lists + 1, 10000); QVERIFY(!done.last()[1].toBool());
    QCOMPARE(f.config(), before); QCOMPARE(f.index(), index);
  }
};
TEST_MAIN(TestRemoteHistory)
#include "RemoteHistory.moc"
