// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "dialogs/ResetDialog.h"
#include "git/ResetWorkflow.h"
#include "ui/CommitGraphPicker.h"
#include <QComboBox>
#include <QFile>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>

class TestResetWorkflow : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &arguments) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + arguments);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
      qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static QString prepare(const QTemporaryDir &dir) {
    git(dir.path(), {"init", "--initial-branch=main"});
    git(dir.path(), {"config", "user.name", "Reset Test"});
    git(dir.path(), {"config", "user.email", "reset@example.invalid"});
    git(dir.path(), {"config", "commit.gpgsign", "false"});
    git(dir.path(), {"config", "core.hooksPath", dir.filePath("no-hooks")});
    write(dir.filePath("file.txt"), "base\n");
    git(dir.path(), {"add", "."});
    git(dir.path(), {"commit", "-m", "Base"});
    const auto target = git(dir.path(), {"rev-parse", "HEAD"});
    write(dir.filePath("file.txt"), "last commit\n");
    git(dir.path(), {"add", "."});
    git(dir.path(), {"commit", "-m", "Latest"});
    return QString::fromLatin1(target);
  }
private slots:
  void exactModes_data() {
    QTest::addColumn<int>("mode");
    QTest::newRow("Soft") << int(GIT_RESET_SOFT);
    QTest::newRow("Mixed") << int(GIT_RESET_MIXED);
    QTest::newRow("Hard") << int(GIT_RESET_HARD);
  }
  void exactModes() {
    QFETCH(int, mode);
    QTemporaryDir dir;
    const auto target = prepare(dir);
    write(dir.filePath("file.txt"), "staged only\n");
    git(dir.path(), {"add", "file.txt"});
    write(dir.filePath("file.txt"), "working bytes\r\n");
    write(dir.filePath("untracked.txt"), QByteArray("untracked\0bytes", 15));
    write(dir.filePath(".git/info/exclude"), "ignored.txt\n");
    write(dir.filePath("ignored.txt"), "ignored unchanged\n");
    const auto index = read(dir.filePath(".git/index"));
    const auto inspected = git::ResetWorkflow::inspect(dir.path(), target, git_reset_t(mode));
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    const auto result = git::ResetWorkflow::apply(inspected.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.attempted);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), target.toLatin1());
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QCOMPARE(read(dir.filePath("file.txt")), mode == GIT_RESET_HARD ? QByteArray("base\n") : QByteArray("working bytes\r\n"));
    QCOMPARE(read(dir.filePath("untracked.txt")), QByteArray("untracked\0bytes", 15));
    QCOMPARE(read(dir.filePath("ignored.txt")), QByteArray("ignored unchanged\n"));
    QCOMPARE(git(dir.path(), {"show", ":file.txt"}), mode == GIT_RESET_SOFT ? QByteArray("staged only") : QByteArray("base"));
    if (mode == GIT_RESET_SOFT) QCOMPARE(read(dir.filePath(".git/index")), index);
  }
  void staleAndLocked_data() {
    QTest::addColumn<QString>("change");
    for (const auto name : {"branch", "HEAD", "index", "worktree", "target", "lock", "pending"})
      QTest::newRow(name) << QString::fromLatin1(name);
  }
  void staleAndLocked() {
    QFETCH(QString, change);
    QTemporaryDir dir;
    const auto target = prepare(dir);
    git(dir.path(), {"branch", "target", target});
    const auto inspected = git::ResetWorkflow::inspect(dir.path(), target, GIT_RESET_HARD, "refs/heads/target");
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    if (change == "branch") git(dir.path(), {"checkout", "-b", "other"});
    if (change == "HEAD") git(dir.path(), {"update-ref", "HEAD", target});
    if (change == "index") {
      write(dir.filePath("file.txt"), "newer staging\n");
      git(dir.path(), {"add", "file.txt"});
    }
    if (change == "worktree") write(dir.filePath("file.txt"), "new working edit\n");
    if (change == "target") git(dir.path(), {"branch", "-f", "target", "HEAD"});
    if (change == "lock") write(dir.filePath(".git/index.lock"), "foreign lock\n");
    if (change == "pending") write(dir.filePath(".git/MERGE_HEAD"), target.toLatin1() + '\n');
    const auto refs = git(dir.path(), {"show-ref"});
    const auto index = read(dir.filePath(".git/index"));
    const auto working = read(dir.filePath("file.txt"));
    const auto result = git::ResetWorkflow::apply(inspected.snapshot);
    QVERIFY(!result.ok());
    QVERIFY(!result.attempted);
    QCOMPARE(git(dir.path(), {"show-ref"}), refs);
    QCOMPARE(read(dir.filePath(".git/index")), index);
    QCOMPARE(read(dir.filePath("file.txt")), working);
    if (change == "lock") QCOMPARE(read(dir.filePath(".git/index.lock")), QByteArray("foreign lock\n"));
  }
  void hardProtectsUntrackedCollision_data() {
    QTest::addColumn<bool>("ignored");
    QTest::newRow("untracked") << false;
    QTest::newRow("ignored") << true;
  }
  void hardProtectsUntrackedCollision() {
    QFETCH(bool, ignored);
    QTemporaryDir dir;
    const auto target = prepare(dir);
    git(dir.path(), {"rm", "file.txt"});
    git(dir.path(), {"commit", "-m", "Remove file"});
    if (ignored) write(dir.filePath(".git/info/exclude"), "file.txt\n");
    write(dir.filePath("file.txt"), "irreplaceable untracked bytes\n");
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    const auto index = read(dir.filePath(".git/index"));
    const auto result = git::ResetWorkflow::inspect(dir.path(), target, GIT_RESET_HARD);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("file.txt"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(dir.filePath(".git/index")), index);
    QCOMPARE(read(dir.filePath("file.txt")), QByteArray("irreplaceable untracked bytes\n"));
  }
  void linkedWorktreeUsesOwnIndexAndHead() {
    QTemporaryDir main, linked;
    const auto target = prepare(main);
    git(main.path(), {"worktree", "add", "-b", "linked", linked.path(), "HEAD"});
    const auto mainHead = git(main.path(), {"rev-parse", "HEAD"});
    const auto mainIndex = read(main.filePath(".git/index"));
    write(linked.filePath("file.txt"), "linked working bytes\n");
    const auto inspected = git::ResetWorkflow::inspect(linked.path(), target, GIT_RESET_MIXED);
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    QVERIFY(inspected.snapshot.gitdir.contains("worktrees"));
    const auto result = git::ResetWorkflow::apply(inspected.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(linked.path(), {"rev-parse", "HEAD"}), target.toLatin1());
    QCOMPARE(git(linked.path(), {"show", ":file.txt"}), QByteArray("base"));
    QCOMPARE(read(linked.filePath("file.txt")), QByteArray("linked working bytes\n"));
    QCOMPARE(git(main.path(), {"rev-parse", "HEAD"}), mainHead);
    QCOMPARE(read(main.filePath(".git/index")), mainIndex);
  }
  void conflictedIndexAndDuplicateWorktreeBranchAreRejected() {
    QTemporaryDir dir, linked;
    const auto target = prepare(dir);
    const auto blob = git(dir.path(), {"rev-parse", "HEAD:file.txt"});
    QProcess update;
    update.start("git", {"-C", dir.path(), "update-index", "--index-info"});
    QVERIFY(update.waitForStarted());
    update.write(QByteArray("0 0000000000000000000000000000000000000000\tfile.txt\n") +
                 "100644 " + blob + " 1\tfile.txt\n" +
                 "100644 " + blob + " 2\tfile.txt\n" +
                 "100644 " + blob + " 3\tfile.txt\n");
    update.closeWriteChannel();
    QVERIFY(update.waitForFinished());
    QCOMPARE(update.exitCode(), 0);
    const auto index = read(dir.filePath(".git/index"));
    const auto conflict = git::ResetWorkflow::inspect(dir.path(), target, GIT_RESET_SOFT);
    QVERIFY(!conflict.ok());
    QVERIFY(conflict.error.contains("conflict"));
    QCOMPARE(read(dir.filePath(".git/index")), index);
    git(dir.path(), {"reset", "--hard", "HEAD"});
    git(dir.path(), {"worktree", "add", "--force", linked.path(), "main"});
    const auto duplicate = git::ResetWorkflow::inspect(linked.path(), target, GIT_RESET_MIXED);
    QVERIFY(!duplicate.ok());
    QVERIFY(duplicate.error.contains("another worktree"));
  }
  void hardConfirmationCancelAcceptAndStale() {
    QTemporaryDir dir;
    const auto target = prepare(dir);
    const auto oldHead = git(dir.path(), {"rev-parse", "HEAD"});
    write(dir.filePath("file.txt"), "dirty before confirmation\n");
    auto repo = git::Repository::open(dir.path());
    QPointer<ResetDialog> dialog = new ResetDialog(repo);
    dialog->setCommit(repo.lookupCommit(target));
    auto mode = dialog->findChild<QComboBox *>("ResetMode");
    mode->setCurrentIndex(mode->findData(int(GIT_RESET_HARD)));
    dialog->show();
    auto button = dialog->findChild<QPushButton *>("ResetToTarget");
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->findChild<CommitGraphPicker *>()->isLoading(), 15000);
    QTRY_VERIFY(button->isEnabled());
    button->click();
    QTRY_VERIFY(dialog->findChild<QMessageBox *>("HardResetConfirmation"));
    auto confirm = dialog->findChild<QMessageBox *>("HardResetConfirmation");
    confirm->button(QMessageBox::Cancel)->click();
    QTRY_VERIFY(button->isEnabled());
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), oldHead);
    QCOMPARE(read(dir.filePath("file.txt")), QByteArray("dirty before confirmation\n"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QSignalSpy finished(dialog, &ResetDialog::resetFinished);
    button->click();
    QTRY_VERIFY(dialog->findChild<QMessageBox *>("HardResetConfirmation"));
    confirm = dialog->findChild<QMessageBox *>("HardResetConfirmation");
    write(dir.filePath("file.txt"), "edit during confirmation\n");
    confirm->findChild<QPushButton *>("ConfirmHardReset")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(!finished.first()[0].toString().isEmpty());
    QCOMPARE(finished.first()[1].toBool(), false);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), oldHead);
    QCOMPARE(read(dir.filePath("file.txt")), QByteArray("edit during confirmation\n"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(button->isEnabled());
    button->click();
    QTRY_VERIFY(dialog->findChild<QMessageBox *>("HardResetConfirmation"));
    confirm = dialog->findChild<QMessageBox *>("HardResetConfirmation");
    confirm->findChild<QPushButton *>("ConfirmHardReset")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
    QVERIFY(finished.last()[0].toString().isEmpty());
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), target.toLatin1());
    QCOMPARE(read(dir.filePath("file.txt")), QByteArray("base\n"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(dialog.isNull());
  }
};

TEST_MAIN(TestResetWorkflow)
#include "ResetWorkflow.moc"
