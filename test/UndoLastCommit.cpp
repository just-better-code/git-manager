// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/UndoLastCommit.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/CommitEditor.h"
#include "ui/DoubleTreeWidget.h"
#include "ui/TreeView.h"
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QUrl>
#include <QTextEdit>

class TestUndoLastCommit : public QObject {
  Q_OBJECT
  static QByteArray run(const QString &path, const QStringList &args, int expected = 0) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode() != expected)
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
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
  static void init(const QString &path) {
    QDir().mkpath(path);
    run(path, {"init", "--initial-branch=main"});
    run(path, {"config", "user.name", "Undo Test"});
    run(path, {"config", "user.email", "undo@example.invalid"});
    run(path, {"config", "commit.gpgsign", "false"});
    run(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
  }
  static void commit(const QString &path, const QString &message) {
    run(path, {"add", "."});
    run(path, {"commit", "-m", message});
  }
  static QByteArray twoCommits(const QString &path) {
    init(path);
    write(QDir(path).filePath("file.txt"), "base\n");
    commit(path, "Base");
    const auto parent = run(path, {"rev-parse", "HEAD"}).trimmed();
    write(QDir(path).filePath("file.txt"), "last commit\n");
    write(QDir(path).filePath("committed-new.txt"), "added by last commit\n");
    commit(path, "Last commit");
    return parent;
  }

private slots:
  void dirtyAndStagedBytesRemainUnstaged_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary index") << false;
    QTest::newRow("split index") << true;
  }
  void dirtyAndStagedBytesRemainUnstaged() {
    QFETCH(bool, split);
    QTemporaryDir dir;
    const auto path = dir.path();
    const auto parent = twoCommits(path);
    write(QDir(path).filePath("file.txt"), "staged content\n");
    write(QDir(path).filePath("staged-new.txt"), "new staged bytes\n");
    run(path, {"add", "."});
    const QByteArray working("working\0tail\r\n", 14);
    write(QDir(path).filePath("file.txt"), working);
    write(QDir(path).filePath("odd\n[untracked].txt"), "untracked\r\nno newline");
    if (split) run(path, {"update-index", "--split-index"});
    const QStringList files{"file.txt", "committed-new.txt", "staged-new.txt", "odd\n[untracked].txt"};
    QMap<QString, QByteArray> before;
    for (const auto &file : files) before[file] = read(QDir(path).filePath(file));
    const auto opened = git::UndoLastCommit::inspect(path);
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QCOMPARE(opened.snapshot.parent, parent);
    const auto result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.changed);
    QCOMPARE(run(path, {"rev-parse", "HEAD"}).trimmed(), parent);
    QCOMPARE(run(path, {"write-tree"}), run(path, {"rev-parse", "HEAD^{tree}"}));
    QVERIFY(run(path, {"diff", "--cached", "--name-only"}).isEmpty());
    for (const auto &file : files) QCOMPARE(read(QDir(path).filePath(file)), before[file]);
    QVERIFY(run(path, {"diff", "--name-only"}).contains("file.txt"));
    QVERIFY(run(path, {"ls-files", "--others", "--exclude-standard"}).contains("committed-new.txt"));
    QVERIFY(!QFileInfo::exists(opened.snapshot.indexPath + ".lock"));
    QVERIFY(!result.recoveryPath.isEmpty());
    QProcess recovered;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_INDEX_FILE", result.recoveryPath);
    recovered.setProcessEnvironment(env);
    recovered.start("git", {"-C", path, "show", ":file.txt"});
    QVERIFY(recovered.waitForFinished(30000));
    QCOMPARE(recovered.exitCode(), 0);
    QCOMPARE(recovered.readAllStandardOutput(), QByteArray("staged content\n"));
  }
  void firstCommitBecomesAnUnbornBranch() {
    QTemporaryDir dir;
    init(dir.path());
    write(dir.filePath("first.txt"), "first file\r\n");
    commit(dir.path(), "First");
    const auto opened = git::UndoLastCommit::inspect(dir.path());
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QVERIFY(opened.snapshot.parent.isEmpty());
    const auto result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(run(dir.path(), {"symbolic-ref", "HEAD"}).trimmed(), QByteArray("refs/heads/main"));
    QVERIFY(run(dir.path(), {"rev-parse", "--verify", "--quiet", "HEAD"}, 1).isEmpty());
    QVERIFY(run(dir.path(), {"ls-files"}).isEmpty());
    QCOMPARE(read(dir.filePath("first.txt")), QByteArray("first file\r\n"));
  }
  void mergeCommitReturnsToItsFirstParent() {
    QTemporaryDir dir;
    const auto path = dir.path();
    twoCommits(path);
    run(path, {"checkout", "-b", "topic"});
    write(dir.filePath("topic.txt"), "topic\n");
    commit(path, "Topic");
    run(path, {"checkout", "main"});
    const auto parent = run(path, {"rev-parse", "HEAD"}).trimmed();
    run(path, {"merge", "--no-ff", "topic", "-m", "Merge topic"});
    const auto opened = git::UndoLastCommit::inspect(path);
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QVERIFY(opened.snapshot.merge);
    QCOMPARE(opened.snapshot.parent, parent);
    const auto result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(run(path, {"rev-parse", "HEAD"}).trimmed(), parent);
    QCOMPARE(read(dir.filePath("topic.txt")), QByteArray("topic\n"));
    QVERIFY(run(path, {"ls-files", "--", "topic.txt"}).isEmpty());
  }
  void staleOrLockedStateIsNotChanged_data() {
    QTest::addColumn<QString>("change");
    for (const auto change : {"index", "head", "branch", "index.lock", "HEAD.lock"})
      QTest::newRow(change) << QString::fromLatin1(change);
  }
  void staleOrLockedStateIsNotChanged() {
    QFETCH(QString, change);
    QTemporaryDir dir;
    const auto path = dir.path();
    twoCommits(path);
    const auto opened = git::UndoLastCommit::inspect(path);
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    QString lock;
    if (change == "index") {
      write(dir.filePath("file.txt"), "newer staging\n");
      run(path, {"add", "file.txt"});
    } else if (change == "head") {
      run(path, {"commit", "--allow-empty", "-m", "External commit"});
    } else if (change == "branch") {
      run(path, {"checkout", "-b", "foreign"});
    } else {
      lock = change == "index.lock" ? opened.snapshot.indexPath + ".lock"
                                    : opened.snapshot.headPath + ".lock";
      write(lock, "foreign lock owner");
    }
    const auto head = run(path, {"rev-parse", "HEAD"});
    const auto branch = run(path, {"symbolic-ref", "HEAD"});
    const auto index = read(opened.snapshot.indexPath);
    const auto bytes = read(dir.filePath("file.txt"));
    const auto refs = run(path, {"show-ref"});
    const auto result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY(!result.ok());
    QVERIFY(!result.changed);
    QCOMPARE(run(path, {"rev-parse", "HEAD"}), head);
    QCOMPARE(run(path, {"symbolic-ref", "HEAD"}), branch);
    QCOMPARE(run(path, {"show-ref"}), refs);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(read(dir.filePath("file.txt")), bytes);
    if (!lock.isEmpty()) QCOMPARE(read(lock), QByteArray("foreign lock owner"));
  }
  void pendingOperationsAndDetachedHeadAreRejected() {
    QTemporaryDir dir;
    twoCommits(dir.path());
    const auto opened = git::UndoLastCommit::inspect(dir.path());
    QVERIFY(opened.ok());
    write(QDir(opened.snapshot.gitdir).filePath("MERGE_HEAD"), opened.snapshot.head + '\n');
    auto result = git::UndoLastCommit::inspect(dir.path());
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("pending"));
    QVERIFY(QFile::remove(QDir(opened.snapshot.gitdir).filePath("MERGE_HEAD")));
    QVERIFY(QDir().mkpath(QDir(opened.snapshot.gitdir).filePath("rebase-merge")));
    QVERIFY(!git::UndoLastCommit::apply(opened.snapshot).ok());
    QVERIFY(QDir(QDir(opened.snapshot.gitdir).filePath("rebase-merge")).removeRecursively());
    run(dir.path(), {"checkout", "--detach"});
    result = git::UndoLastCommit::inspect(dir.path());
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("detached"));
    QCOMPARE(run(dir.path(), {"rev-parse", "HEAD"}).trimmed(), opened.snapshot.head);
  }
  void publishedCommitIsRejectedWithoutChangingTheRemote() {
    QTemporaryDir dir;
    const auto path = dir.filePath("working");
    twoCommits(path);
    const auto opened = git::UndoLastCommit::inspect(path);
    QVERIFY(opened.ok());
    const auto remote = dir.filePath("remote.git");
    QVERIFY(QDir().mkpath(remote));
    run(remote, {"init", "--bare"});
    run(path, {"remote", "add", "origin", remote});
    run(path, {"push", "-u", "origin", "main"});
    const auto refs = run(remote, {"show-ref"});
    auto result = git::UndoLastCommit::inspect(path);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("remote-tracking"));
    result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY(!result.ok());
    QCOMPARE(run(remote, {"show-ref"}), refs);
    QCOMPARE(run(path, {"rev-parse", "HEAD"}).trimmed(), opened.snapshot.head);
    QCOMPARE(read(opened.snapshot.indexPath), opened.snapshot.indexBytes);
  }
  void conflictedAndCorruptIndexesAreRejected() {
    QTemporaryDir dir;
    twoCommits(dir.path());
    run(dir.path(), {"checkout", "-b", "topic"});
    write(dir.filePath("file.txt"), "topic conflict\n");
    commit(dir.path(), "Topic");
    run(dir.path(), {"checkout", "main"});
    write(dir.filePath("file.txt"), "main conflict\n");
    commit(dir.path(), "Main");
    run(dir.path(), {"merge", "topic"}, 1);
    const auto head = run(dir.path(), {"rev-parse", "HEAD"});
    const auto indexPath = dir.filePath(".git/index");
    const auto conflictedIndex = read(indexPath);
    QVERIFY(QFile::remove(dir.filePath(".git/MERGE_HEAD")));
    auto result = git::UndoLastCommit::inspect(dir.path());
    QVERIFY(!result.ok());
    QCOMPARE(read(indexPath), conflictedIndex);
    write(indexPath, "broken index");
    result = git::UndoLastCommit::inspect(dir.path());
    QVERIFY(!result.ok());
    QCOMPARE(read(indexPath), QByteArray("broken index"));
    QCOMPARE(run(dir.path(), {"rev-parse", "HEAD"}), head);
  }
  void linkedWorktreeLeavesTheOtherBranchUnchanged() {
    QTemporaryDir dir;
    const auto path = dir.filePath("main");
    const auto parent = twoCommits(path);
    const auto mainHead = run(path, {"rev-parse", "HEAD"});
    const auto linked = dir.filePath("linked");
    run(path, {"worktree", "add", "-b", "linked", linked});
    const auto opened = git::UndoLastCommit::inspect(linked);
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto result = git::UndoLastCommit::apply(opened.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(run(linked, {"rev-parse", "HEAD"}).trimmed(), parent);
    QCOMPARE(run(path, {"rev-parse", "HEAD"}), mainHead);
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("last commit\n"));
    QCOMPARE(read(QDir(linked).filePath("file.txt")), QByteArray("last commit\n"));
  }
  void confirmationCancelThenAccept_data() {
    QTest::addColumn<QString>("draft");
    QTest::newRow("empty draft uses undone message") << QString();
    QTest::newRow("existing draft is preserved") << QString("My existing draft\n\nKeep these notes.");
  }
  void confirmationCancelThenAccept() {
    QFETCH(QString, draft);
    QTemporaryDir dir;
    const auto parent = twoCommits(dir.path());
    run(dir.path(), {"commit", "--amend", "-m", "Undone subject\n\nOriginal body with українські letters."});
    auto fullMessage = run(dir.path(), {"show", "-s", "--format=%B", "--encoding=UTF-8", "HEAD"});
    if (fullMessage.endsWith('\n')) fullMessage.chop(1);
    const auto undoneMessage = QString::fromUtf8(fullMessage);
    const auto inspected = git::UndoLastCommit::inspect(dir.path());
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    QCOMPARE(inspected.snapshot.message, undoneMessage);
    const auto head = run(dir.path(), {"rev-parse", "HEAD"});
    const auto index = read(dir.filePath(".git/index"));
    const auto bytes = read(dir.filePath("file.txt"));
    QPointer<MainWindow> window = new MainWindow(git::Repository::open(dir.path()));
    window->show();
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto editor = view->findChild<CommitEditor *>();
    QVERIFY(editor);
    editor->setMessage(draft);
    auto restore = editor->findChild<QPushButton *>("UseUndoneCommitMessage");
    QVERIFY(restore);
    view->undoLastCommit();
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("UndoLastCommitConfirmation"), 15000);
    auto confirm = view->findChild<QMessageBox *>("UndoLastCommitConfirmation");
    confirm->button(QMessageBox::Cancel)->click();
    QTRY_VERIFY(!view->findChild<QMessageBox *>("UndoLastCommitConfirmation"));
    QCOMPARE(run(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(editor->message(), draft);
    QVERIFY(restore->isHidden());
    view->undoLastCommit();
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("UndoLastCommitConfirmation"), 15000);
    auto undo = view->findChild<QPushButton *>("ConfirmUndoLastCommit");
    QVERIFY(undo);
    write(dir.filePath(".git/index.lock"), "foreign lock\n");
    undo->click();
    QMessageBox *failure = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
      for (auto box : view->findChildren<QMessageBox *>()) {
        if (box->text().contains("index is locked")) { failure = box; return true; }
      }
      return false;
    })(), 15000);
    QCOMPARE(editor->message(), draft);
    QVERIFY(restore->isHidden());
    QCOMPARE(run(dir.path(), {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(dir.filePath(".git/index")), index);
    failure->button(QMessageBox::Ok)->click();
    QVERIFY(QFile::remove(dir.filePath(".git/index.lock")));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    view->undoLastCommit();
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("UndoLastCommitConfirmation"), 15000);
    undo = view->findChild<QPushButton *>("ConfirmUndoLastCommit");
    QVERIFY(undo);
    undo->click();
    QTRY_COMPARE_WITH_TIMEOUT(run(dir.path(), {"rev-parse", "HEAD"}).trimmed(), parent, 15000);
    QTest::qWait(50);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QCOMPARE(read(dir.filePath("file.txt")), bytes);
    QVERIFY(!view->findChild<QMessageBox *>("UndoLastCommitStagingBackup"));
    // Opening Commit with an explicit file selection stages that scope. This
    // scenario reviews Undo's existing Index and the retained message draft.
    for (auto tree : view->findChild<DoubleTreeWidget *>()->findChildren<TreeView *>())
      tree->clearSelection();
    view->commit();
    auto dialog = view->findChild<QDialog *>("WorkspaceCommitDialog");
    QVERIFY(dialog && dialog->isVisible());
    auto message = editor->findChild<QTextEdit *>("MessageEditor");
    QVERIFY(message);
    if (draft.isEmpty()) {
      QCOMPARE(editor->message(), undoneMessage);
      QVERIFY(restore->isHidden());
    } else {
      QCOMPARE(editor->message(), draft);
      QVERIFY(restore->isVisible());
      restore->click();
      QCOMPARE(editor->message(), undoneMessage);
      message->undo();
      QCOMPARE(editor->message(), draft);
      QVERIFY(restore->isVisible());
      restore->click();
    }
    QVERIFY(editor->message() != QString("Base\n"));
    message->insertPlainText("edited draft");
    QVERIFY(editor->message().contains("edited draft"));
    QCOMPARE(run(dir.path(), {"rev-parse", "HEAD"}).trimmed(), parent);
    QVERIFY(run(dir.path(), {"diff", "--cached", "--name-only"}).isEmpty());
    dialog->reject();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void shallowBoundaryIsNotMistakenForAnInitialCommit() {
    QTemporaryDir dir;
    const auto source = dir.filePath("source");
    twoCommits(source);
    const auto path = dir.filePath("shallow");
    run(dir.path(), {"clone", "--depth=1", "--branch", "main",
                     QUrl::fromLocalFile(source).toString(), path});
    run(path, {"remote", "remove", "origin"});
    QCOMPARE(run(path, {"rev-parse", "--is-shallow-repository"}).trimmed(), QByteArray("true"));
    const auto head = run(path, {"rev-parse", "HEAD"});
    const auto index = read(QDir(path).filePath(".git/index"));
    const auto result = git::UndoLastCommit::inspect(path);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("parent commit"));
    QCOMPARE(run(path, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(QDir(path).filePath(".git/index")), index);
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("last commit\n"));
  }
};

TEST_MAIN(TestUndoLastCommit)
#include "UndoLastCommit.moc"
