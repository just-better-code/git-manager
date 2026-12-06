// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include "ui/TreeView.h"
#include <git2/sys/index.h>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>

class TestIndexStagingFailures : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args, const QByteArray &input = {}) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    process.write(input); process.closeWriteChannel();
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
  static QString prepare(git::Repository repo) {
    const auto root = repo.workdir().path();
    git(root, {"config", "commit.gpgsign", "false"});
    git(root, {"config", "core.autocrlf", "false"});
    write(QDir(root).filePath("sample.txt"), "base\n");
    write(QDir(root).filePath("other.txt"), "other base\n");
    git(root, {"add", "."}); git(root, {"commit", "-m", "Base"});
    write(QDir(root).filePath("other.txt"), "other staged\n");
    git(root, {"add", "other.txt"});
    write(QDir(root).filePath("other.txt"), "other working\n");
    repo.appConfig().setValue("autofetch.enable", false);
    repo.appConfig().setValue("index.enable", false);
    return QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"}).trimmed());
  }
  static QModelIndex find(TreeView *tree) {
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "sample.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    return matches.isEmpty() ? QModelIndex() : matches.first();
  }
private slots:
  void externalStagingSurvivesCachedHandleMutation_data() {
    QTest::addColumn<int>("operation"); QTest::addColumn<bool>("split");
    for (int operation = 0; operation < 4; ++operation) {
      const auto name = QByteArray::number(operation);
      QTest::newRow((name + "-ordinary").constData()) << operation << false;
      QTest::newRow((name + "-split").constData()) << operation << true;
    }
  }
  void externalStagingSurvivesCachedHandleMutation() {
    QFETCH(int, operation); QFETCH(bool, split);
    Test::ScratchRepository repo;
    prepare(repo);
    const auto root = repo->workdir().path();
    write(QDir(root).filePath("sample.txt"), "selected staging\n");
    if (operation == 1) git(root, {"add", "sample.txt"});
    write(QDir(root).filePath("sample.txt"), "selected working\r\nlast");
    auto cached = repo->index();
    cached.isStaged("sample.txt");
    // Only the cached handle predates this external Git update. These bytes
    // are intentionally absent from Working, so a lost update is observable.
    write(QDir(root).filePath("other.txt"), "new external staged-only bytes\n");
    git(root, {"add", "other.txt"});
    git(root, {"update-index", "--assume-unchanged", "other.txt"});
    git(root, {"update-index", "--skip-worktree", "other.txt"});
    write(QDir(root).filePath("other.txt"), "unrelated working remains\r\n");
    if (split) git(root, {"update-index", "--split-index"});
    const auto unrelated = git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"});
    const auto refs = git(root, {"show-ref"});
    bool saved = false;
    if (operation < 2) saved = cached.setStaged({"sample.txt"}, operation == 0, false);
    else if (operation == 2) saved = cached.add("sample.txt", "partial selected bytes\n");
    else saved = cached.setMode("sample.txt", GIT_FILEMODE_BLOB_EXECUTABLE);
    QVERIFY2(saved, qPrintable(git::Repository::lastError()));
    QCOMPARE(git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), unrelated);
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("new external staged-only bytes\n"));
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("unrelated working remains\r\n"));
    QCOMPARE(read(QDir(root).filePath("sample.txt")), QByteArray("selected working\r\nlast"));
    QCOMPARE(git(root, {"show-ref"}), refs);
    const QByteArray expected[] = {"selected working\r\nlast", "base\n", "partial selected bytes\n", "base\n"};
    QCOMPARE(git(root, {"show", ":sample.txt"}), expected[operation]);
    QVERIFY(cached.isTracked("sample.txt"));
    QVERIFY(cached.assumeUnchanged("other.txt"));
    QVERIFY(cached.skipWorktree("other.txt"));
  }
  void unrelatedConflictStagesAndResolveUndoSurvive() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto root = repo->workdir().path();
    auto cached = repo->index();
    const auto ancestor = git(root, {"hash-object", "-w", "--stdin"}, "ancestor\n").trimmed();
    const auto ours = git(root, {"hash-object", "-w", "--stdin"}, "ours\n").trimmed();
    const auto theirs = git(root, {"hash-object", "-w", "--stdin"}, "theirs\n").trimmed();
    QByteArray records;
    for (const auto &path : {QByteArray("unmerged.txt"), QByteArray("resolved.txt")}) {
      records += "100644 " + ancestor + " 1\t" + path + '\n';
      records += "100644 " + ours + " 2\t" + path + '\n';
      records += "100644 " + theirs + " 3\t" + path + '\n';
    }
    git(root, {"update-index", "--index-info"}, records);
    write(QDir(root).filePath("resolved.txt"), "resolved\n");
    git(root, {"add", "resolved.txt"});
    const auto conflicts = git(root, {"ls-files", "--unmerged", "-z"});
    const auto reuc = git(root, {"ls-files", "--resolve-undo", "-z"});
    QVERIFY(!conflicts.isEmpty()); QVERIFY(!reuc.isEmpty());
    write(QDir(root).filePath("sample.txt"), "selected\n");
    QVERIFY(cached.setStaged({"sample.txt"}, true, false));
    QCOMPARE(git(root, {"ls-files", "--unmerged", "-z"}), conflicts);
    QCOMPARE(git(root, {"ls-files", "--resolve-undo", "-z"}), reuc);
    QVERIFY(cached.hasConflicts());
  }
  void unrelatedRenameConflictNamesSurvive() {
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    auto cached = repo->index();
    git_index *native = nullptr;
    QVERIFY(!git_index_open(&native, indexPath.toUtf8()));
    const auto cleanup = qScopeGuard([&] { git_index_free(native); });
    QVERIFY(!git_index_name_add(native, "ancestor.txt", "ours.txt", "theirs.txt"));
    QVERIFY(!git_index_write(native));
    write(QDir(root).filePath("sample.txt"), "selected\n");
    QVERIFY(cached.setStaged({"sample.txt"}, true, false));
    QVERIFY(!git_index_read(native, true));
    QCOMPARE(git_index_name_entrycount(native), size_t(1));
    const auto entry = git_index_name_get_byindex(native, 0);
    QVERIFY(entry);
    QCOMPARE(QByteArray(entry->ancestor), QByteArray("ancestor.txt"));
    QCOMPARE(QByteArray(entry->ours), QByteArray("ours.txt"));
    QCOMPARE(QByteArray(entry->theirs), QByteArray("theirs.txt"));
  }
  void directoryConfirmationPrecedesLockAndFreshSnapshot() {
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    auto cached = repo->index();
    QVERIFY(QDir(root).mkpath("directory"));
    write(QDir(root).filePath("directory/file.txt"), "selected directory file\n");
    bool confirmed = false, heldLock = false;
    QObject context;
    connect(repo->notifier(), &git::RepositoryNotifier::directoryAboutToBeStaged, &context,
            [&](const QString &, int, bool &allow) {
      confirmed = true; heldLock = QFileInfo::exists(indexPath + ".lock"); allow = true;
      write(QDir(root).filePath("other.txt"), "external staging during review\n");
      git(root, {"add", "other.txt"});
      write(QDir(root).filePath("other.txt"), "retained working bytes\n");
    });
    QVERIFY(cached.setStaged({"directory"}, true, false));
    QVERIFY(confirmed); QVERIFY(!heldLock);
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("external staging during review\n"));
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("retained working bytes\n"));
    QCOMPARE(git(root, {"show", ":directory/file.txt"}), QByteArray("selected directory file\n"));
  }
  void lockedBatchRestoresSharedIndexAndCachedState_data() {
    QTest::addColumn<bool>("staged");
    QTest::newRow("stage") << true;
    QTest::newRow("unstage") << false;
  }
  void lockedBatchRestoresSharedIndexAndCachedState() {
    QFETCH(bool, staged);
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    write(QDir(root).filePath("sample.txt"), "staged draft\n");
    if (!staged) git(root, {"add", "sample.txt"});
    write(QDir(root).filePath("sample.txt"), "working draft\r\nlast");
    auto index = repo->index();
    const auto state = index.isStaged("sample.txt");
    const auto before = read(indexPath);
    const auto entries = git(root, {"ls-files", "--stage", "-z"});
    const auto refs = git(root, {"show-ref"});
    QSignalSpy changed(repo->notifier(), &git::RepositoryNotifier::indexChanged);
    QSignalSpy errors(repo->notifier(), &git::RepositoryNotifier::indexStageError);
    write(indexPath + ".lock", "foreign lock");
    QVERIFY(!index.setStaged({"sample.txt", "other.txt"}, staged, false));
    QCOMPARE(errors.count(), 1);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(read(indexPath), before);
    QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), entries);
    QCOMPARE(git(root, {"show-ref"}), refs);
    QCOMPARE(index.isStaged("sample.txt"), state);
    QCOMPARE(repo->status(index).indexOf("sample.txt") >= 0, true);
    QCOMPARE(read(QDir(root).filePath("sample.txt")), QByteArray("working draft\r\nlast"));
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("other working\n"));
    QCOMPARE(read(indexPath + ".lock"), QByteArray("foreign lock"));
    QVERIFY(QFile::remove(indexPath + ".lock"));
    QVERIFY(index.setStaged({"sample.txt"}, staged, false));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(git(root, {"show", ":sample.txt"}), staged ? QByteArray("working draft\r\nlast") : QByteArray("base\n"));
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
  }
  void partialBufferFailureDoesNotBecomeCachedSuccess() {
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    write(QDir(root).filePath("sample.txt"), "working bytes\n");
    auto index = repo->index();
    QCOMPARE(index.isStaged("sample.txt"), git::Index::Unstaged);
    const auto before = read(indexPath);
    QSignalSpy changed(repo->notifier(), &git::RepositoryNotifier::indexChanged);
    QSignalSpy errors(repo->notifier(), &git::RepositoryNotifier::indexStageError);
    write(indexPath + ".lock", "foreign lock");
    QVERIFY(!index.add("sample.txt", "partial staged bytes\n"));
    QCOMPARE(errors.count(), 1); QCOMPARE(changed.count(), 0);
    QCOMPARE(read(indexPath), before);
    QCOMPARE(index.isStaged("sample.txt"), git::Index::Unstaged);
    QCOMPARE(git(root, {"show", ":sample.txt"}), QByteArray("base\n"));
    QVERIFY(QFile::remove(indexPath + ".lock"));
    QVERIFY(index.add("sample.txt", "partial staged bytes\n"));
    QCOMPARE(git(root, {"show", ":sample.txt"}), QByteArray("partial staged bytes\n"));
    QCOMPARE(index.isStaged("sample.txt"), git::Index::PartiallyStaged);
    QCOMPARE(read(QDir(root).filePath("sample.txt")), QByteArray("working bytes\n"));
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
  }
  void renameFailureRestoresBothEntriesBeforeRetry() {
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    QVERIFY(QFile::rename(QDir(root).filePath("sample.txt"), QDir(root).filePath("renamed.txt")));
    auto index = repo->index();
    const auto before = read(indexPath);
    const auto entries = git(root, {"ls-files", "--stage", "-z"});
    write(indexPath + ".lock", "foreign lock");
    QVERIFY(!index.setStaged({"renamed.txt"}, true, false));
    QCOMPARE(read(indexPath), before);
    QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), entries);
    QVERIFY(index.isTracked("sample.txt"));
    QVERIFY(!index.isTracked("renamed.txt"));
    QVERIFY(QFile::remove(indexPath + ".lock"));
    QVERIFY(index.setStaged({"renamed.txt"}, true, false));
    QVERIFY(!index.isTracked("sample.txt"));
    QVERIFY(index.isTracked("renamed.txt"));
    QCOMPARE(git(root, {"show", ":renamed.txt"}), QByteArray("base\n"));
    const auto renamedIndex = read(indexPath);
    write(indexPath + ".lock", "foreign lock");
    QVERIFY(!index.setStaged({"renamed.txt"}, false, false));
    QCOMPARE(read(indexPath), renamedIndex);
    QVERIFY(!index.isTracked("sample.txt"));
    QVERIFY(index.isTracked("renamed.txt"));
    QVERIFY(QFile::remove(indexPath + ".lock"));
    QVERIFY(index.setStaged({"renamed.txt"}, false, false));
    QVERIFY(index.isTracked("sample.txt"));
    QVERIFY(!index.isTracked("renamed.txt"));
    QCOMPARE(read(QDir(root).filePath("renamed.txt")), QByteArray("base\n"));
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
  }
  void executableModePersistsAndLockFailureRestoresIt() {
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    auto index = repo->index();
    const auto working = read(QDir(root).filePath("sample.txt"));
    const auto permissions = QFile::permissions(QDir(root).filePath("sample.txt"));
    QSignalSpy changed(repo->notifier(), &git::RepositoryNotifier::indexChanged);
    QSignalSpy errors(repo->notifier(), &git::RepositoryNotifier::indexStageError);
    QVERIFY(index.setMode("sample.txt", GIT_FILEMODE_BLOB_EXECUTABLE));
    QVERIFY(git(root, {"ls-files", "--stage", "--", "sample.txt"}).startsWith("100755 "));
    auto reopened = git::Repository::open(root);
    QCOMPARE(reopened.index().mode("sample.txt"), GIT_FILEMODE_BLOB_EXECUTABLE);
    const auto before = read(indexPath);
    write(indexPath + ".lock", "foreign lock");
    QVERIFY(!index.setMode("sample.txt", GIT_FILEMODE_BLOB));
    QCOMPARE(errors.count(), 1); QCOMPARE(changed.count(), 1);
    QCOMPARE(read(indexPath), before);
    QCOMPARE(index.mode("sample.txt"), GIT_FILEMODE_BLOB_EXECUTABLE);
    QCOMPARE(read(QDir(root).filePath("sample.txt")), working);
    QCOMPARE(QFile::permissions(QDir(root).filePath("sample.txt")), permissions);
    QVERIFY(QFile::remove(indexPath + ".lock"));
    QVERIFY(index.setMode("sample.txt", GIT_FILEMODE_BLOB));
    QVERIFY(git(root, {"ls-files", "--stage", "--", "sample.txt"}).startsWith("100644 "));
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
  }
  void danglingSymlinkStagesItsTargetBytes() {
#ifndef Q_OS_UNIX
    QSKIP("Symbolic link fixture requires a Unix filesystem.");
#else
    Test::ScratchRepository repo;
    prepare(repo);
    const auto root = repo->workdir().path();
    const auto path = QDir(root).filePath("sample.txt");
    QVERIFY(QFile::remove(path));
    QVERIFY(QFile::link("missing-target", path));
    QVERIFY(QFileInfo(path).isSymLink());
    QVERIFY(!QFileInfo(path).exists());
    auto index = repo->index();
    QVERIFY(index.setStaged({"sample.txt"}, true, false));
    QVERIFY(git(root, {"ls-files", "--stage", "--", "sample.txt"}).startsWith("120000 "));
    QCOMPARE(git(root, {"show", ":sample.txt"}), QByteArray("missing-target"));
    QVERIFY(index.setStaged({"sample.txt"}, false, false));
    QCOMPARE(git(root, {"show", ":sample.txt"}), QByteArray("base\n"));
    QVERIFY(QFileInfo(path).isSymLink());
    QVERIFY(!QFileInfo(path).exists());
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
#endif
  }
  void lockedUiCheckboxAndToolbar_data() {
    QTest::addColumn<bool>("toolbar"); QTest::addColumn<bool>("staged");
    QTest::newRow("checkbox-stage") << false << true;
    QTest::newRow("checkbox-unstage") << false << false;
    QTest::newRow("toolbar-stage") << true << true;
    QTest::newRow("toolbar-unstage") << true << false;
  }
  void lockedUiCheckboxAndToolbar() {
    QFETCH(bool, toolbar); QFETCH(bool, staged);
    Test::ScratchRepository repo;
    const auto indexPath = prepare(repo);
    const auto root = repo->workdir().path();
    write(QDir(root).filePath("sample.txt"), "staged draft\n");
    if (!staged) git(root, {"add", "sample.txt"});
    write(QDir(root).filePath("sample.txt"), "working draft\n");
    if (!staged) git(root, {"add", "sample.txt"});
    QPointer<MainWindow> window = new MainWindow(repo);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    window->resize(1400, 900); window->show();
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>(staged ? "Unstaged" : "Staged");
    QVERIFY(tree);
    QTRY_VERIFY(find(tree).isValid());
    tree->setCurrentIndex(find(tree)); tree->scrollTo(find(tree));
    const auto checkboxState = find(tree).data(Qt::CheckStateRole).toInt();
    const auto before = read(indexPath);
    const auto refs = git(root, {"show-ref"});
    write(indexPath + ".lock", "foreign lock");
    QSignalSpy changed(repo->notifier(), &git::RepositoryNotifier::indexChanged);
    QSignalSpy errors(repo->notifier(), &git::RepositoryNotifier::indexStageError);
    const auto originalCommands = window->toolBar()->commandIds();
    const bool originalTextBelow = window->toolBar()->toolButtonStyle() == Qt::ToolButtonTextUnderIcon;
    const auto restoreToolbar = qScopeGuard([&] {
      if (window) window->toolBar()->applyCommands(originalCommands, originalTextBelow);
    });
    if (toolbar) {
      window->toolBar()->applyCommands({"stage", "unstage"}, false);
      QAction *command = nullptr;
      for (auto action : window->toolBar()->actions())
        if (action->property("toolbarCommandId").toString() == (staged ? "stage" : "unstage")) command = action;
      QVERIFY(command && command->isEnabled());
      auto button = window->toolBar()->widgetForAction(command); QVERIFY(button);
      QTest::mouseClick(button, Qt::LeftButton);
    } else {
      const auto rect = tree->checkRect(find(tree)); QVERIFY(rect.isValid());
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    }
    QTRY_VERIFY(view->findChild<QMessageBox *>("GitOperationErrorDialog"));
    QCOMPARE(errors.count(), 1); QCOMPARE(changed.count(), 0);
    QCOMPARE(read(indexPath), before);
    QCOMPARE(git(root, {"show-ref"}), refs);
    QCOMPARE(find(tree).data(Qt::CheckStateRole).toInt(), checkboxState);
    QCOMPARE(read(QDir(root).filePath("sample.txt")), QByteArray("working draft\n"));
    QCOMPARE(git(root, {"show", ":sample.txt"}), staged ? QByteArray("base\n") : QByteArray("working draft\n"));
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("other staged\n"));
    view->findChild<QMessageBox *>("GitOperationErrorDialog")->accept();
    QVERIFY(QFile::remove(indexPath + ".lock"));
  }
};
TEST_MAIN(TestIndexStagingFailures)
#include "IndexStagingFailures.moc"
