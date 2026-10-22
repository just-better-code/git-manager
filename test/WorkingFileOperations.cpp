// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/WorkingFileOperations.h"
#include "git/Config.h"
#include "log/LogEntry.h"
#include "ui/FileContextMenu.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QComboBox>
#include <QDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QSignalSpy>

class TestWorkingFileOperations : public QObject {
  Q_OBJECT
  using Operations = git::WorkingFileOperations;
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_OPTIONAL_LOCKS", "0"); env.insert("GIT_LITERAL_PATHSPECS", "1");
    process.setProcessEnvironment(env);
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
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
    QString root;
    Fixture() {
      root = repo->workdir().path();
      repo->appConfig().setValue("autofetch.enable", false);
      for (const auto name : {"source.txt", "other.txt", "assumed.txt", "skipped.txt"})
        write(file(name), QByteArray(name) + " base\n");
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    }
    QString file(const QString &path) const { return QDir(root).filePath(path); }
    QString indexPath() const {
      return QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"})).trimmed();
    }
  };
  static QByteArray encoded(const QList<quint32> &characters, int unit, bool little, const QByteArray &bom) {
    QByteArray bytes = bom;
    for (const auto character : characters)
      for (int i = 0; i < unit; ++i) bytes += char((character >> (8 * (little ? i : unit - i - 1))) & 0xff);
    return bytes;
  }
private slots:
  void moveKeepsStagedAndWorkingVersionsSeparate_data() {
    QTest::addColumn<bool>("split"); QTest::addColumn<bool>("linked");
    QTest::newRow("ordinary") << false << false;
    QTest::newRow("split") << true << false;
    QTest::newRow("linked split") << true << true;
  }
  void moveKeepsStagedAndWorkingVersionsSeparate() {
    QFETCH(bool, split); QFETCH(bool, linked);
    Fixture fixture;
    QTemporaryDir linkedDirectory;
    if (linked) {
      git(fixture.root, {"worktree", "add", "-b", "linked", linkedDirectory.path(), "HEAD"});
      fixture.root = linkedDirectory.path();
    }
    const QByteArray staged("staged\0bytes\n", 13), working("working\0bytes\r\n", 15);
    write(fixture.file("source.txt"), staged);
    write(fixture.file("other.txt"), "other staged\n");
    git(fixture.root, {"add", "--", "source.txt", "other.txt"});
    git(fixture.root, {"update-index", "--chmod=+x", "--", "source.txt"});
    write(fixture.file("source.txt"), working);
    write(fixture.file("other.txt"), "other working\n");
    git(fixture.root, {"update-index", "--assume-unchanged", "assumed.txt"});
    git(fixture.root, {"update-index", "--skip-worktree", "skipped.txt"});
    if (split) git(fixture.root, {"update-index", "--split-index"});
    const auto opened = Operations::inspect(fixture.root, "source.txt");
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto permissions = QFile::permissions(fixture.file("source.txt"));
    // New unrelated staging after the dialog opens must survive the move.
    write(fixture.file("assumed.txt"), "hidden working\n");
    write(fixture.file("new-staged.txt"), "new unrelated staging\n");
    git(fixture.root, {"add", "--", "new-staged.txt"});
    const auto other = git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt", "new-staged.txt"});
    const QString target("nested/odd\n[renamed]*.txt");
    const auto result = Operations::move(opened.snapshot, target);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!QFileInfo::exists(fixture.file("source.txt")));
    QCOMPARE(read(fixture.file(target)), working);
    QCOMPARE(QFile::permissions(fixture.file(target)), permissions);
    QCOMPARE(git(fixture.root, {"show", ":" + target}), staged);
    QVERIFY(git(fixture.root, {"ls-files", "--stage", "-z", "--", "source.txt"}).isEmpty());
    QVERIFY(git(fixture.root, {"ls-files", "--stage", "--", target}).startsWith("100755 "));
    QCOMPARE(git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt", "new-staged.txt"}), other);
    QCOMPARE(read(fixture.file("other.txt")), QByteArray("other working\n"));
    QCOMPARE(read(fixture.file("assumed.txt")), QByteArray("hidden working\n"));
    QVERIFY(!QFileInfo::exists(fixture.indexPath() + ".lock"));
  }
  void untrackedMoveNeverStages() {
    Fixture fixture;
    const QString source("-new\n[file].txt"), target("folder/new name.txt");
    write(fixture.file(source), "untracked\r\n");
    const auto opened = Operations::inspect(fixture.root, source);
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QVERIFY(!opened.snapshot.tracked);
    const auto index = read(fixture.indexPath());
    const auto result = Operations::move(opened.snapshot, target);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(fixture.file(target)), QByteArray("untracked\r\n"));
    QCOMPARE(read(fixture.indexPath()), index);
    QVERIFY(git(fixture.root, {"ls-files", "--stage", "--", target}).isEmpty());
  }
  void unsafeOrStaleMovesDoNotOverwrite_data() {
    QTest::addColumn<QString>("change");
    for (const auto name : {"working", "index", "head", "lock", "target", "indexed target", "indexed parent", "HEAD parent", "escape", "symlink parent"})
      QTest::newRow(name) << QString(name);
  }
  void unsafeOrStaleMovesDoNotOverwrite() {
    QFETCH(QString, change);
    Fixture fixture;
    write(fixture.file("source.txt"), "staged source\n");
    git(fixture.root, {"add", "--", "source.txt"});
    write(fixture.file("source.txt"), "working source\r\n");
    auto opened = Operations::inspect(fixture.root, "source.txt");
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QString target("target.txt");
    QTemporaryDir outside;
    if (change == "working") write(fixture.file("source.txt"), "external edit\n");
    if (change == "index") git(fixture.root, {"add", "--", "source.txt"});
    if (change == "head") git(fixture.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "External"});
    if (change == "lock") write(fixture.indexPath() + ".lock", "external lock\n");
    if (change == "target" || change == "indexed target") write(fixture.file(target), "never overwrite\n");
    if (change == "indexed target") { git(fixture.root, {"add", "--", target}); QVERIFY(QFile::remove(fixture.file(target))); }
    if (change == "indexed parent" || change == "HEAD parent") {
      write(fixture.file("parent.txt"), "keep parent entry\n");
      git(fixture.root, {"add", "--", "parent.txt"});
      if (change == "HEAD parent") {
        git(fixture.root, {"-c", "commit.gpgsign=false", "commit", "-m", "Parent file"});
        git(fixture.root, {"rm", "--", "parent.txt"});
      } else QVERIFY(QFile::remove(fixture.file("parent.txt")));
      target = "parent.txt/child.txt";
    }
    if (change == "escape") target = "../escape.txt";
    if (change == "symlink parent") { QVERIFY(QFile::link(outside.path(), fixture.file("link"))); target = "link/escape.txt"; }
    if (change == "HEAD parent") {
      opened = Operations::inspect(fixture.root, "source.txt");
      QVERIFY2(opened.ok(), qPrintable(opened.error));
    }
    const auto index = read(fixture.indexPath()), bytes = read(fixture.file("source.txt"));
    const auto result = Operations::move(opened.snapshot, target);
    QVERIFY(!result.ok());
    QVERIFY(result.changedPaths.isEmpty());
    QCOMPARE(read(fixture.indexPath()), index);
    QCOMPARE(read(fixture.file("source.txt")), bytes);
    if (change == "target") QCOMPARE(read(fixture.file(target)), QByteArray("never overwrite\n"));
    if (change == "lock") QCOMPARE(read(fixture.indexPath() + ".lock"), QByteArray("external lock\n"));
    if (change == "symlink parent") QVERIFY(!QFileInfo::exists(outside.filePath("escape.txt")));
  }
  void lineEndingsPreserveEncodingBomEofAndStaging_data() {
    QTest::addColumn<QByteArray>("input"); QTest::addColumn<QByteArray>("lf"); QTest::addColumn<QByteArray>("crlf");
    QTest::newRow("raw legacy bytes") << QByteArray("a\xe9\r\nb\nc\rtail") << QByteArray("a\xe9\nb\nc\ntail") << QByteArray("a\xe9\r\nb\r\nc\r\ntail");
    QTest::newRow("UTF8 BOM") << QByteArray::fromHex("efbbbf610d0a620a630d") << QByteArray::fromHex("efbbbf610a620a630a") << QByteArray::fromHex("efbbbf610d0a620d0a630d0a");
    for (const auto unit : {2, 4}) for (const auto little : {false, true}) {
      const auto bom = QByteArray::fromHex(unit == 2 ? (little ? "fffe" : "feff") : (little ? "fffe0000" : "0000feff"));
      const auto input = encoded({'a', '\r', '\n', 0x03a9, '\n', 'b', '\r', 'z'}, unit, little, bom);
      const auto lf = encoded({'a', '\n', 0x03a9, '\n', 'b', '\n', 'z'}, unit, little, bom);
      const auto crlf = encoded({'a', '\r', '\n', 0x03a9, '\r', '\n', 'b', '\r', '\n', 'z'}, unit, little, bom);
      QTest::newRow(qPrintable(QString("UTF%1 %2").arg(unit * 8).arg(little ? "LE" : "BE"))) << input << lf << crlf;
    }
  }
  void lineEndingsPreserveEncodingBomEofAndStaging() {
    QFETCH(QByteArray, input); QFETCH(QByteArray, lf); QFETCH(QByteArray, crlf);
    Fixture fixture;
    write(fixture.file("source.txt"), "staged version\n");
    write(fixture.file("other.txt"), "other staged\n");
    git(fixture.root, {"add", "--", "source.txt", "other.txt"});
    write(fixture.file("source.txt"), input);
    write(fixture.file("other.txt"), "other working\n");
    // A required failing clean filter proves conversion never runs filters.
    write(fixture.file(".gitattributes"), "source.txt filter=trap\n");
    git(fixture.root, {"config", "filter.trap.clean", "false"});
    git(fixture.root, {"config", "filter.trap.required", "true"});
    git(fixture.root, {"update-index", "--assume-unchanged", "assumed.txt"});
    const auto index = read(fixture.indexPath());
    const auto permissions = QFile::permissions(fixture.file("source.txt"));
    auto opened = Operations::inspect(fixture.root, "source.txt");
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    auto result = Operations::fixLineEndings({opened.snapshot}, Operations::LF);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(fixture.file("source.txt")), lf);
    QCOMPARE(read(fixture.indexPath()), index);
    opened = Operations::inspect(fixture.root, "source.txt");
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    result = Operations::fixLineEndings({opened.snapshot}, Operations::CRLF);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(fixture.file("source.txt")), crlf);
    QCOMPARE(QFile::permissions(fixture.file("source.txt")), permissions);
    QCOMPARE(read(fixture.indexPath()), index);
    QCOMPARE(read(fixture.file("other.txt")), QByteArray("other working\n"));
  }
  void binaryAndFlagGuardsLeaveBytesUntouched() {
    Fixture fixture;
    for (const auto attribute : {QByteArray("source.txt -diff\n"), QByteArray("source.txt diff=custom\n")}) {
      write(fixture.file(".gitattributes"), attribute);
      git(fixture.root, {"config", "diff.custom.binary", "true"});
      write(fixture.file("source.txt"), "ascii\r\ntext\n");
      const auto opened = Operations::inspect(fixture.root, "source.txt");
      QVERIFY2(opened.ok(), qPrintable(opened.error));
      const auto index = read(fixture.indexPath());
      const auto result = Operations::fixLineEndings({opened.snapshot}, Operations::LF);
      QVERIFY(!result.ok());
      QCOMPARE(read(fixture.file("source.txt")), QByteArray("ascii\r\ntext\n"));
      QCOMPARE(read(fixture.indexPath()), index);
    }
    QVERIFY(QFile::remove(fixture.file(".gitattributes")));
    write(fixture.file("source.txt"), QByteArray("binary\0\r\n", 9));
    auto opened = Operations::inspect(fixture.root, "source.txt");
    QVERIFY(opened.ok());
    QVERIFY(!Operations::fixLineEndings({opened.snapshot}, Operations::LF).ok());
    git(fixture.root, {"update-index", "--assume-unchanged", "source.txt"});
    QVERIFY(!Operations::inspect(fixture.root, "source.txt").ok());
    git(fixture.root, {"update-index", "--no-assume-unchanged", "source.txt"});
    git(fixture.root, {"update-index", "--skip-worktree", "source.txt"});
    QVERIFY(!Operations::inspect(fixture.root, "source.txt").ok());
  }
  void staleBatchAndLockNeverConvertEarlierFiles() {
    Fixture fixture;
    write(fixture.file("source.txt"), "first\r\n");
    write(fixture.file("other.txt"), "second\r\n");
    auto first = Operations::inspect(fixture.root, "source.txt");
    auto second = Operations::inspect(fixture.root, "other.txt");
    QVERIFY(first.ok() && second.ok());
    const auto index = read(fixture.indexPath());
    write(fixture.file("other.txt"), "external edit\r\n");
    const auto stale = Operations::fixLineEndings({first.snapshot, second.snapshot}, Operations::LF);
    QVERIFY(!stale.ok());
    QVERIFY(stale.changedPaths.isEmpty());
    QCOMPARE(stale.failedPath, QString("other.txt"));
    QCOMPARE(read(fixture.file("source.txt")), QByteArray("first\r\n"));
    QCOMPARE(read(fixture.file("other.txt")), QByteArray("external edit\r\n"));
    QCOMPARE(read(fixture.indexPath()), index);
    second = Operations::inspect(fixture.root, "other.txt");
    QVERIFY(second.ok());
    write(fixture.indexPath() + ".lock", "external lock\n");
    const auto locked = Operations::fixLineEndings({first.snapshot, second.snapshot}, Operations::LF);
    QVERIFY(!locked.ok());
    QVERIFY(locked.changedPaths.isEmpty());
    QCOMPARE(read(fixture.file("source.txt")), QByteArray("first\r\n"));
    QCOMPARE(read(fixture.file("other.txt")), QByteArray("external edit\r\n"));
    QCOMPARE(read(fixture.indexPath()), index);
    QCOMPARE(read(fixture.indexPath() + ".lock"), QByteArray("external lock\n"));
  }
  void dialogsCancelWithoutWritesAndApplyToPinnedFiles() {
    Fixture fixture;
    write(fixture.file("source.txt"), "staged original\n");
    git(fixture.root, {"add", "--", "source.txt"});
    write(fixture.file("source.txt"), "working mixed\r\nlast\n");
    const auto index = read(fixture.indexPath());
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView(); Test::refresh(view, true);
    const auto menu = new FileContextMenu(view, {"source.txt"}, fixture.repo->index(), view);
    const auto move = menu->findChild<QAction *>("file.moveRename");
    const auto eol = menu->findChild<QAction *>("file.fixLineEndings");
    QVERIFY(move && eol);
    move->trigger();
    QTRY_VERIFY(view->findChild<QInputDialog *>("MoveRenameDialog"));
    auto rename = view->findChild<QInputDialog *>("MoveRenameDialog");
    rename->setTextValue("cancelled.txt"); rename->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(fixture.indexPath()), index);
    QVERIFY(!QFileInfo::exists(fixture.file("cancelled.txt")));
    eol->trigger();
    QTRY_VERIFY(view->findChild<QDialog *>("FixLineEndingsDialog"));
    auto endings = view->findChild<QDialog *>("FixLineEndingsDialog");
    endings->findChild<QComboBox *>("LineEndingMode")->setCurrentIndex(1); endings->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(fixture.file("source.txt")), QByteArray("working mixed\r\nlast\n"));
    QCOMPARE(read(fixture.indexPath()), index);
    eol->trigger();
    QTRY_VERIFY(view->findChild<QDialog *>("FixLineEndingsDialog"));
    endings = view->findChild<QDialog *>("FixLineEndingsDialog");
    endings->findChild<QComboBox *>("LineEndingMode")->setCurrentIndex(1); endings->accept();
    QTRY_COMPARE(read(fixture.file("source.txt")), QByteArray("working mixed\r\nlast\r\n"));
    QCOMPARE(read(fixture.indexPath()), index);
    move->trigger();
    QTRY_VERIFY(view->findChild<QInputDialog *>("MoveRenameDialog"));
    rename = view->findChild<QInputDialog *>("MoveRenameDialog");
    QSignalSpy moved(fixture.repo->notifier(), &git::RepositoryNotifier::indexChanged);
    rename->setTextValue("moved.txt"); rename->accept();
    QTRY_VERIFY(!moved.isEmpty());
    QVERIFY(QFileInfo::exists(fixture.file("moved.txt")));
    QTRY_VERIFY(!QFileInfo::exists(fixture.file("source.txt")));
    QTRY_COMPARE(git(fixture.root, {"show", ":moved.txt"}), QByteArray("staged original\n"));
    QCOMPARE(read(fixture.file("moved.txt")), QByteArray("working mixed\r\nlast\r\n"));
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestWorkingFileOperations)
#include "WorkingFileOperations.moc"
