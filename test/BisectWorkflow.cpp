// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/BisectWorkflow.h"
#include "ui/BisectDialog.h"
#include "ui/CommitGraphPicker.h"
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>

class TestBisectWorkflow : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static void init(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Bisect Test"}); git(path, {"config", "user.email", "bisect@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"}); git(path, {"config", "core.autocrlf", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
  }
  static QString commit(const QString &path, const QString &message) {
    git(path, {"add", "."}); git(path, {"commit", "-m", message});
    return QString::fromLatin1(git(path, {"rev-parse", "HEAD"}));
  }
  static QStringList history(const QTemporaryDir &dir) {
    init(dir.path()); QStringList commits;
    for (int i = 0; i < 8; ++i) {
      write(dir.filePath("behavior.txt"), i >= 4 ? "bad\n" : "good\n");
      write(dir.filePath("revision.txt"), QByteArray::number(i) + '\n');
      commits << commit(dir.path(), QString("Revision %1").arg(i));
    }
    write(dir.filePath("untracked.bin"), QByteArray("untracked\0bytes\r\n", 17));
    return commits;
  }
private slots:
  void findsFirstBadAndReturnsOriginalBranch_data() {
    QTest::addColumn<bool>("nonAncestor");
    QTest::newRow("ancestor bounds") << false;
    QTest::newRow("non-ancestor good tests merge base") << true;
  }
  void findsFirstBadAndReturnsOriginalBranch() {
    QFETCH(bool, nonAncestor);
    QTemporaryDir dir; const auto commits = history(dir);
    auto good = commits.first();
    if (nonAncestor) {
      git(dir.path(), {"checkout", "-b", "good-topic", good});
      write(dir.filePath("good-topic.txt"), "separate good branch\n");
      git(dir.path(), {"add", "good-topic.txt"});
      git(dir.path(), {"commit", "-m", "Known good on another branch"});
      good = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
      git(dir.path(), {"checkout", "main"});
    }
    const auto originalRefs = git(dir.path(), {"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads"});
    auto result = git::BisectWorkflow::inspect(dir.path());
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(result.snapshot.blockReason.isEmpty());
    result = git::BisectWorkflow::start(result.snapshot, good, commits.last());
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(result.snapshot.active && result.snapshot.noCheckout);
    if (nonAncestor) QCOMPARE(result.snapshot.candidate, commits.first());
    for (int step = 0; !result.snapshot.found && step < 10; ++step) {
      QVERIFY(!result.snapshot.checkoutNeeded);
      QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), result.snapshot.candidate.toLatin1());
      const auto index = read(result.snapshot.indexPath);
      const auto reopened = git::BisectWorkflow::inspect(dir.path());
      QCOMPARE(reopened.snapshot.fingerprint, result.snapshot.fingerprint);
      QCOMPARE(read(result.snapshot.indexPath), index);
      result = git::BisectWorkflow::act(reopened.snapshot, read(dir.filePath("behavior.txt")) == "bad\n"
          ? git::BisectWorkflow::Bad : git::BisectWorkflow::Good);
      QVERIFY2(result.ok(), qPrintable(result.error));
    }
    QVERIFY(result.snapshot.found); QCOMPARE(result.snapshot.firstBad, commits[4]);
    QCOMPARE(git::BisectWorkflow::inspect(dir.path()).snapshot.firstBad, commits[4]);
    QCOMPARE(git(dir.path(), {"for-each-ref", "--format=%(refname) %(objectname)", "refs/heads"}), originalRefs);
    result = git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::Reset);
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(!result.snapshot.active);
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), commits.last().toLatin1());
    QCOMPARE(read(dir.filePath("untracked.bin")), QByteArray("untracked\0bytes\r\n", 17));
  }
  void skipsCanProduceAnHonestAmbiguousResult() {
    QTemporaryDir dir; const auto commits = history(dir);
    auto result = git::BisectWorkflow::start(git::BisectWorkflow::inspect(dir.path()).snapshot, commits.first(), commits.last());
    QVERIFY2(result.ok(), qPrintable(result.error));
    for (int i = 0; !result.snapshot.ambiguous && i < 12; ++i) {
      result = git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::Skip);
      QVERIFY2(result.ok(), qPrintable(result.error));
    }
    QVERIFY(result.snapshot.ambiguous); QVERIFY(!result.snapshot.found);
    QVERIFY(result.snapshot.possibleBad.size() > 1);
    const auto reopened = git::BisectWorkflow::inspect(dir.path());
    QVERIFY(reopened.snapshot.ambiguous); QCOMPARE(reopened.snapshot.possibleBad, result.snapshot.possibleBad);
    result = git::BisectWorkflow::act(reopened.snapshot, git::BisectWorkflow::Reset);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
  }
  void dirtyStaleAndLockedOperationsPreserveUserState_data() {
    QTest::addColumn<QString>("kind");
    for (const auto name : {"dirty start", "dirty reset", "stale HEAD", "stale session", "index lock", "hidden changes"})
      QTest::newRow(name) << QString(name);
  }
  void dirtyStaleAndLockedOperationsPreserveUserState() {
    QFETCH(QString, kind);
    QTemporaryDir dir; const auto commits = history(dir);
    auto result = git::BisectWorkflow::inspect(dir.path());
    if (kind != "dirty start") {
      result = git::BisectWorkflow::start(result.snapshot, commits.first(), commits.last());
      QVERIFY2(result.ok(), qPrintable(result.error));
    }
    const auto snapshot = result.snapshot;
    if (kind == "dirty start" || kind == "dirty reset") write(dir.filePath("behavior.txt"), "unsaved user bytes\r\n");
    if (kind == "stale HEAD") git(dir.path(), {"checkout", "--detach", commits.first()});
    if (kind == "stale session") {
      QFile log(QDir(snapshot.gitdir).filePath("BISECT_LOG")); QVERIFY(log.open(QIODevice::Append)); log.write("# external state change\n");
    }
    if (kind == "index lock") write(snapshot.indexPath + ".lock", "foreign lock\n");
    if (kind == "hidden changes") {
      git(dir.path(), {"update-index", "--assume-unchanged", "behavior.txt"});
      write(dir.filePath("behavior.txt"), "hidden working bytes\n");
    }
    const auto head = read(QDir(snapshot.gitdir).filePath("HEAD")), index = read(snapshot.indexPath);
    const auto working = read(dir.filePath("behavior.txt"));
    QByteArray log;
    const auto logPath = QDir(snapshot.gitdir).filePath("BISECT_LOG");
    if (QFileInfo::exists(logPath)) log = read(logPath);
    result = kind == "dirty start" ? git::BisectWorkflow::start(snapshot, commits.first(), commits.last())
        : git::BisectWorkflow::act(snapshot, kind == "dirty reset" ? git::BisectWorkflow::Reset : git::BisectWorkflow::Good);
    QVERIFY(!result.ok()); QVERIFY(!result.attempted);
    QCOMPARE(read(QDir(snapshot.gitdir).filePath("HEAD")), head); QCOMPARE(read(snapshot.indexPath), index);
    QCOMPARE(read(dir.filePath("behavior.txt")), working);
    if (QFileInfo::exists(logPath)) QCOMPARE(read(logPath), log);
    if (kind == "index lock") QCOMPARE(read(snapshot.indexPath + ".lock"), QByteArray("foreign lock\n"));
  }
  void ignoredCollisionRetainsCandidateAndRetryCheckout() {
    QTemporaryDir dir; init(dir.path());
    write(dir.filePath("behavior.txt"), "good\n"); const auto good = commit(dir.path(), "Good");
    write(dir.filePath("behavior.txt"), "bad\n"); write(dir.filePath("ignored.txt"), "tracked candidate bytes\n");
    const auto candidate = commit(dir.path(), "First bad with path");
    git(dir.path(), {"rm", "ignored.txt"}); const auto bad = commit(dir.path(), "Later bad without path");
    write(dir.filePath(".git/info/exclude"), "ignored.txt\n"); write(dir.filePath("ignored.txt"), "irreplaceable ignored bytes\n");
    auto result = git::BisectWorkflow::start(git::BisectWorkflow::inspect(dir.path()).snapshot, good, bad);
    QVERIFY(!result.ok()); QVERIFY(result.attempted);
    QVERIFY(result.snapshot.active && result.snapshot.noCheckout && result.snapshot.checkoutNeeded);
    QCOMPARE(result.snapshot.candidate, candidate); QCOMPARE(result.snapshot.head, bad);
    QCOMPARE(read(dir.filePath("ignored.txt")), QByteArray("irreplaceable ignored bytes\n"));
    QVERIFY(!git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::Bad).ok());
    QVERIFY(QFile::rename(dir.filePath("ignored.txt"), dir.filePath("moved-user-file.txt")));
    result = git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::RetryCheckout);
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(!result.snapshot.checkoutNeeded);
    QCOMPARE(read(dir.filePath("moved-user-file.txt")), QByteArray("irreplaceable ignored bytes\n"));
    result = git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::Reset);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(dir.filePath("moved-user-file.txt")), QByteArray("irreplaceable ignored bytes\n"));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
  }
  void reopensExternalCheckoutModeAndKeepsUnrelatedIgnoredFiles() {
    QTemporaryDir dir; const auto commits = history(dir);
    git(dir.path(), {"bisect", "start", commits.last(), commits.first()});
    write(dir.filePath(".git/info/exclude"), "build-artifact\n"); write(dir.filePath("build-artifact"), "local ignored build output\n");
    auto result = git::BisectWorkflow::inspect(dir.path());
    QVERIFY(result.snapshot.active && !result.snapshot.noCheckout);
    for (int i = 0; !result.snapshot.found && i < 10; ++i) {
      result = git::BisectWorkflow::act(result.snapshot, read(dir.filePath("behavior.txt")) == "bad\n"
          ? git::BisectWorkflow::Bad : git::BisectWorkflow::Good);
      QVERIFY2(result.ok(), qPrintable(result.error));
    }
    QVERIFY(result.snapshot.found); QCOMPARE(result.snapshot.firstBad, commits[4]);
    result = git::BisectWorkflow::act(result.snapshot, git::BisectWorkflow::Reset);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QCOMPARE(read(dir.filePath("build-artifact")), QByteArray("local ignored build output\n"));
  }
  void linkedWorktreeResetHonorsOtherCheckedOutBranch() {
    QTemporaryDir main, linked, other; const auto commits = history(main);
    git(main.path(), {"worktree", "add", "-b", "topic", linked.path(), "HEAD"});
    const auto mainIndex = read(main.filePath(".git/index"));
    auto result = git::BisectWorkflow::start(git::BisectWorkflow::inspect(linked.path()).snapshot, commits.first(), commits.last());
    QVERIFY2(result.ok(), qPrintable(result.error));
    git(main.path(), {"worktree", "add", "--force", other.path(), "topic"});
    auto current = git::BisectWorkflow::inspect(linked.path());
    QVERIFY(!current.snapshot.resetReason.isEmpty());
    result = git::BisectWorkflow::act(current.snapshot, git::BisectWorkflow::Reset);
    QVERIFY(!result.ok()); QVERIFY(!result.attempted);
    git(main.path(), {"worktree", "remove", other.path()});
    result = git::BisectWorkflow::act(git::BisectWorkflow::inspect(linked.path()).snapshot, git::BisectWorkflow::Reset);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(linked.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/topic"));
    QCOMPARE(read(main.filePath(".git/index")), mainIndex);
    QCOMPARE(git(main.path(), {"rev-parse", "HEAD"}), commits.last().toLatin1());
  }
  void uiStartCancelReopenMarkAndReset() {
    QTemporaryDir dir; const auto commits = history(dir);
    auto repo = git::Repository::open(dir.path());
    QPointer<BisectDialog> dialog = new BisectDialog(repo); dialog->show();
    auto picker = dialog->findChild<CommitGraphPicker *>();
    picker->setCommit(repo.lookupCommit(commits.first()));
    auto choose = dialog->findChild<QPushButton *>("BisectChooseGood");
    QTRY_VERIFY_WITH_TIMEOUT(choose->isEnabled(), 15000); choose->click();
    auto start = dialog->findChild<QPushButton *>("StartBisect"); QTRY_VERIFY(start->isEnabled());
    const auto index = read(dir.filePath(".git/index"));
    start->click(); auto confirm = dialog->findChild<QMessageBox *>("BisectStartConfirmation"); QVERIFY(confirm);
    confirm->button(QMessageBox::Cancel)->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(dir.filePath(".git/index")), index); QVERIFY(!QFileInfo::exists(dir.filePath(".git/BISECT_START")));
    QSignalSpy changed(dialog, &BisectDialog::repositoryChanged);
    start->click(); dialog->findChild<QPushButton *>("ConfirmStartBisect")->click();
    QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 15000);
    QVERIFY(git::BisectWorkflow::inspect(dir.path()).snapshot.active);
    dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    dialog = new BisectDialog(repo); dialog->show();
    auto mark = dialog->findChild<QPushButton *>(read(dir.filePath("behavior.txt")) == "bad\n" ? "BisectMarkBad" : "BisectMarkGood");
    QTRY_VERIFY_WITH_TIMEOUT(mark->isEnabled(), 15000);
    QSignalSpy updated(dialog, &BisectDialog::repositoryChanged); mark->click();
    QTRY_COMPARE_WITH_TIMEOUT(updated.size(), 1, 15000);
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) { QVERIFY(QDir().mkpath(screenshots)); QVERIFY(dialog->grab().save(QDir(screenshots).filePath("bisect-active.png"))); }
    auto reset = dialog->findChild<QPushButton *>("BisectReset"); QTRY_VERIFY(reset->isEnabled());
    reset->click(); dialog->findChild<QPushButton *>("ConfirmBisectReset")->click();
    QTRY_COMPARE_WITH_TIMEOUT(updated.size(), 2, 15000);
    QVERIFY(!git::BisectWorkflow::inspect(dir.path()).snapshot.active);
    QCOMPARE(git(dir.path(), {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestBisectWorkflow)
#include "BisectWorkflow.moc"
