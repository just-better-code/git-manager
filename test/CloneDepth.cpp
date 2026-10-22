// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "dialogs/CloneDialog.h"
#include "git/Remote.h"
#include "log/LogEntry.h"
#include <QCheckBox>
#include <QFile>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QTcpServer>
#include <QTcpSocket>

class TestCloneDepth : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
private slots:
  void explicitControlsAndFailedCloneCannotInitialize() {
    QTemporaryDir storage;
    CloneDialog init(CloneDialog::Init);
    init.setAttribute(Qt::WA_DeleteOnClose, false);
    QVERIFY(!init.findChild<QCheckBox *>("CloneShallow"));
    CloneDialog clone(CloneDialog::Clone);
    clone.setAttribute(Qt::WA_DeleteOnClose, false);
    clone.setField("url", storage.filePath("missing-remote.git"));
    clone.show();
    QVERIFY(QTest::qWaitForWindowExposed(&clone));
    clone.next();
    auto shallow = clone.findChild<QCheckBox *>("CloneShallow");
    auto depth = clone.findChild<QSpinBox *>("CloneHistoryDepth");
    QVERIFY(shallow && depth);
    QVERIFY(!shallow->isChecked());
    QVERIFY(!depth->isEnabled());
    QCOMPARE(depth->value(), 100);
    if (git::Remote::supportsFetchDepth()) {
      shallow->setChecked(true);
      QVERIFY(depth->isEnabled());
      depth->setValue(3);
      QCOMPARE(clone.field("depth").toInt(), 3);
      QVERIFY(clone.field("shallow").toBool());
      shallow->setChecked(false);
    }
    clone.setField("path", storage.path());
    clone.setField("name", "failed-clone");
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      QVERIFY(clone.grab().save(QDir(screenshots).filePath("clone-depth.png")));
    }
    clone.accept();
    QVERIFY(!QFileInfo::exists(clone.path()));
    clone.next();
    QTRY_VERIFY_WITH_TIMEOUT(([&clone] {
      for (auto entry : clone.findChildren<LogEntry *>())
        if (entry->kind() == LogEntry::Error) return true;
      return false;
    })(), 10000);
    QVERIFY(!clone.currentPage()->isComplete());
    clone.accept();
    QVERIFY(!QFileInfo::exists(QDir(clone.path()).filePath(".git")));
    QVERIFY(!git::Repository::open(clone.path()).isValid());
    clone.reject();
  }

  void invalidDepthDoesNotCreateDestination() {
    QTemporaryDir dir;
    git::Remote::Callbacks callbacks("unused");
    const auto result = git::Remote::clone(&callbacks, "unused", dir.filePath("invalid"), false, -1);
    QVERIFY(!result);
    QVERIFY(result.errorString().contains("depth", Qt::CaseInsensitive));
    QVERIFY(!QFileInfo::exists(dir.filePath("invalid")));
  }

  void actualCloneDepth_data() {
    QTest::addColumn<int>("depth");
    QTest::addColumn<bool>("bare");
    QTest::newRow("complete worktree") << 0 << false;
    QTest::newRow("shallow worktree") << 2 << false;
    QTest::newRow("shallow bare") << 3 << true;
  }
  void actualCloneDepth() {
    QFETCH(int, depth);
    QFETCH(bool, bare);
    if (depth && !git::Remote::supportsFetchDepth()) QSKIP("libgit2 shallow clone support is required.");
    QTemporaryDir storage;
    const auto source = storage.filePath("source");
    QVERIFY(QDir().mkpath(source));
    git(source, {"init", "-b", "main"});
    git(source, {"config", "user.name", "Clone fixture"});
    git(source, {"config", "user.email", "clone@example.invalid"});
    for (int i = 0; i < 7; ++i) {
      QFile file(QDir(source).filePath("history.txt"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(QByteArray::number(i) + '\n'), 2);
      file.close();
      git(source, {"add", "history.txt"});
      git(source, {"-c", "commit.gpgsign=false", "commit", "-m", "Commit " + QString::number(i)});
    }
    git(storage.path(), {"clone", "--bare", source, storage.filePath("remote.git")});
    QTcpServer reservation;
    QVERIFY2(reservation.listen(QHostAddress::LocalHost, 0), qPrintable(reservation.errorString()));
    const auto port = reservation.serverPort();
    reservation.close();
    QProcess daemon;
    daemon.start("git", {"daemon", "--reuseaddr", "--export-all", "--listen=127.0.0.1",
        "--port=" + QString::number(port), "--base-path=" + storage.path(), storage.path()});
    QVERIFY(daemon.waitForStarted());
    const auto stop = qScopeGuard([&daemon] { daemon.kill(); daemon.waitForFinished(); });
    QTcpSocket probe;
    QTRY_VERIFY_WITH_TIMEOUT(([&probe, port] {
      probe.abort(); probe.connectToHost(QHostAddress::LocalHost, port);
      return probe.waitForConnected(100);
    })(), 5000);
    probe.abort();
    const auto url = QString("git://127.0.0.1:%1/remote.git").arg(port);
    git::Remote::Callbacks callbacks(url);
    const auto destination = storage.filePath("cloned");
    const auto result = git::Remote::clone(&callbacks, url, destination, bare, depth);
    QVERIFY2(bool(result), qPrintable(result.errorString()));
    QCOMPARE(git(destination, {"rev-list", "--count", "HEAD"}), QByteArray::number(depth ? depth : 7));
    QCOMPARE(git(destination, {"rev-parse", "--is-shallow-repository"}), depth ? QByteArray("true") : QByteArray("false"));
    QCOMPARE(git(destination, {"rev-parse", "--is-bare-repository"}), bare ? QByteArray("true") : QByteArray("false"));
    QCOMPARE(git(destination, {"show", "HEAD:history.txt"}), QByteArray("6"));
    QCOMPARE(git(destination, {"config", "--get", "remote.origin.url"}), url.toUtf8());
    if (!bare) {
      QFile content(QDir(destination).filePath("history.txt"));
      QVERIFY(content.open(QIODevice::ReadOnly));
      QCOMPARE(content.readAll(), QByteArray("6\n"));
    }
  }
};

TEST_MAIN(TestCloneDepth)
#include "CloneDepth.moc"
