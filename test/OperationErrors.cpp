// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <git2/sys/errors.h>
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>

class TestOperationErrors : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(10000) || process.exitCode())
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
  struct Fixture {
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QString file = "blocked <file>.txt";
    QPointer<MainWindow> window;
    Fixture() {
      git(root, {"config", "commit.gpgsign", "false"});
      git(root, {"config", "core.autocrlf", "false"});
      write(QDir(root).filePath(file), "base\n");
      write(QDir(root).filePath("other.txt"), "other base\n");
      git(root, {"add", "."}); git(root, {"commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"}); git(root, {"checkout", "-b", "topic"});
      write(QDir(root).filePath(file), "topic\n");
      git(root, {"add", "."}); git(root, {"commit", "-m", "Topic"}); git(root, {"checkout", "main"});
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
    }
    RepoView *open(bool dirty = false) {
      window = new MainWindow(repo); window->resize(1400, 900); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window did not open");
      auto view = window->currentView(); Test::refresh(view, dirty); return view;
    }
    ~Fixture() { if (window) delete window; }
  };
  static QMessageBox *errorDialog(RepoView *view) {
    return view->findChild<QMessageBox *>("GitOperationErrorDialog");
  }
private slots:
  void blockedCheckoutShowsFilesAndPreservesChanges() {
    Fixture f;
    write(QDir(f.root).filePath(f.file), "private draft\r\n");
    write(QDir(f.root).filePath("other.txt"), "other staged\n");
    git(f.root, {"add", "other.txt"});
    write(QDir(f.root).filePath("other.txt"), "other working\n");
    write(QDir(f.root).filePath("untracked.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    const auto index = read(f.repo->dir().filePath("index"));
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto dialog = errorDialog(view);
    QVERIFY(dialog->text().contains("topic"));
    QVERIFY(dialog->informativeText().contains(f.file));
    QVERIFY(dialog->detailedText().contains(f.file));
    QCOMPARE(dialog->textFormat(), Qt::PlainText);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("private draft\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("other working\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.bin")), QByteArray("private\0bytes", 13));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots); QVERIFY(dialog->grab().save(QDir(shots).filePath("checkout-error.png")));
    }
    view->setLogVisible(false);
    auto output = dialog->findChild<QPushButton *>("ShowOperationErrorOutput"); QVERIFY(output);
    QTest::mouseClick(output, Qt::LeftButton);
    QTRY_VERIFY(view->isLogVisible());
    QTRY_VERIFY(view->panelWidget(RepoView::OutputPanel)->isVisible());
  }
  void successfulCheckoutDoesNotShowError() {
    Fixture f; auto view = f.open();
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QCoreApplication::processEvents();
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("topic"));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("topic\n"));
    QVERIFY(!errorDialog(view));
  }
  void closingOwnerCancelsQueuedError() {
    Fixture f; auto view = f.open();
    git_error_clear();
    view->error(view->addLogEntry("fixture", "Stage"), "stage", {}, "Fixture failure");
    delete f.window;
    QVERIFY(f.window.isNull());
    QCoreApplication::processEvents();
  }
  void fetchKeepsItsOwnDialogAndBackgroundPolicy_data() {
    QTest::addColumn<bool>("interactive");
    QTest::newRow("interactive") << true;
    QTest::newRow("background") << false;
  }
  void fetchKeepsItsOwnDialogAndBackgroundPolicy() {
    QFETCH(bool, interactive);
    Fixture f; auto remote = f.repo->addRemote("offline", QDir(f.root).filePath("missing.git"));
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->fetch(remote, false, interactive);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.first()[1].toBool());
    QCoreApplication::processEvents();
    QVERIFY(!errorDialog(view));
    QCOMPARE(view->findChildren<QMessageBox *>("FetchErrorDialog").size(), interactive ? 1 : 0);
  }
};
TEST_MAIN(TestOperationErrors)
#include "OperationErrors.moc"
