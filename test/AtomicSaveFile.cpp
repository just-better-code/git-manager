// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "util/AtomicSaveFile.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <sys/resource.h>
#endif

class TestAtomicSaveFile : public QObject {
  Q_OBJECT
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.flush())
      qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    const auto bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) qFatal("Fixture read failed");
    return bytes;
  }
private slots:
#ifdef Q_OS_UNIX
  void failedBufferedCommitPreservesDestination_data() {
    QTest::addColumn<bool>("existing"); QTest::addColumn<quint64>("maximumSize");
    QTest::newRow("existing-no-bytes") << true << quint64(0);
    QTest::newRow("existing-partial-seven-bytes") << true << quint64(7);
    QTest::newRow("absent-no-bytes") << false << quint64(0);
    QTest::newRow("absent-partial-seven-bytes") << false << quint64(7);
  }
  void failedBufferedCommitPreservesDestination() {
    QFETCH(bool, existing); QFETCH(quint64, maximumSize);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("saved.txt");
    const QByteArray original = "original complete bytes\r\nwith no final newline";
    const QByteArray replacement = QByteArray::fromHex("efbbbf") + "replacement bytes must never appear partially\r\nlast";
    QFile::Permissions permissions;
    if (existing) {
      write(path, original);
      QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                         QFileDevice::ExeOwner | QFileDevice::ReadGroup));
      permissions = QFile::permissions(path);
    }
    struct rlimit originalLimit;
    QVERIFY(getrlimit(RLIMIT_FSIZE, &originalLimit) == 0);
    const auto expectedFiles = existing ? QStringList{"saved.txt"} : QStringList{};
    {
      AtomicSaveFile save(path);
      save.setDirectWriteFallback(false);
      QVERIFY(save.open(QIODevice::WriteOnly));
      struct sigaction originalSignal, ignoredSignal = {};
      ignoredSignal.sa_handler = SIG_IGN;
      sigemptyset(&ignoredSignal.sa_mask);
      QVERIFY(sigaction(SIGXFSZ, &ignoredSignal, &originalSignal) == 0);
      bool limited = false, committed = true;
      qint64 written = -1;
      int restoredLimit = -1, restoredSignal = -1;
      QString error;
      {
        const auto restore = qScopeGuard([&] {
          restoredLimit = setrlimit(RLIMIT_FSIZE, &originalLimit);
          restoredSignal = sigaction(SIGXFSZ, &originalSignal, nullptr);
        });
        auto limit = originalLimit;
        limit.rlim_cur = static_cast<rlim_t>(maximumSize);
        limited = setrlimit(RLIMIT_FSIZE, &limit) == 0;
        if (limited) {
          written = save.write(replacement);
          committed = save.commit();
          error = save.errorString();
        }
      }
      // Restore process state before QtTest can write an XML log or report an
      // assertion. The limit also applies to builders running as root.
      QVERIFY(limited);
      QCOMPARE(restoredLimit, 0); QCOMPARE(restoredSignal, 0);
      QCOMPARE(written, qint64(replacement.size()));
      QVERIFY(!committed); QVERIFY(!error.isEmpty());
      QCOMPARE(QFileInfo::exists(path), existing);
      if (existing) {
        QCOMPARE(read(path), original);
        QCOMPARE(QFile::permissions(path), permissions);
      }
      // A failed save must remain cancelled even after disk writes become
      // possible again; retrying commit cannot publish its partial temporary.
      QVERIFY(!save.commit());
      QCOMPARE(QFileInfo::exists(path), existing);
      if (existing) {
        QCOMPARE(read(path), original);
        QCOMPARE(QFile::permissions(path), permissions);
      }
    }
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot), expectedFiles);
    QCOMPARE(QFileInfo::exists(path), existing);
    if (existing) QCOMPARE(read(path), original);
  }
#endif
  void successfulCommitReplacesOnlyWithCompleteBytes_data() {
    QTest::addColumn<bool>("existing"); QTest::addColumn<QByteArray>("replacement");
    QTest::newRow("existing-empty") << true << QByteArray();
    QTest::newRow("existing-text") << true << (QByteArray::fromHex("efbbbf") + "new\r\nlast");
    QTest::newRow("absent-empty") << false << QByteArray();
    QTest::newRow("absent-binary") << false << QByteArray("new\0raw\r\nlast", 13);
  }
  void successfulCommitReplacesOnlyWithCompleteBytes() {
    QFETCH(bool, existing); QFETCH(QByteArray, replacement);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    const auto path = directory.filePath("saved.txt");
    QFile::Permissions permissions;
    if (existing) {
      write(path, "original bytes\n");
      QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup));
      permissions = QFile::permissions(path);
    }
    {
      AtomicSaveFile save(path);
      save.setDirectWriteFallback(false);
      QVERIFY(save.open(QIODevice::WriteOnly));
      QCOMPARE(save.write(replacement), qint64(replacement.size()));
      QVERIFY2(save.commit(), qPrintable(save.errorString()));
    }
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(read(path), replacement);
    if (existing) QCOMPARE(QFile::permissions(path), permissions);
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{"saved.txt"});
  }
};
TEST_MAIN(TestAtomicSaveFile)
#include "AtomicSaveFile.moc"
