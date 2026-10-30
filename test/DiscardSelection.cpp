// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/DiscardWorkflow.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include "ui/TreeView.h"
#include <QAction>
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QToolButton>

class TestDiscardSelection : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static git::Repository prepare(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Discard Fixture"}); git(path, {"config", "user.email", "discard@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"}); git(path, {"config", "core.autocrlf", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    for (const auto &file : {"selected[1].txt", "other.txt"}) write(QDir(path).filePath(file), "committed\n");
    git(path, {"add", "."}); git(path, {"commit", "-m", "Base"});
    write(QDir(path).filePath("selected[1].txt"), "selected staging\n");
    write(QDir(path).filePath("other.txt"), "other staging\n"); git(path, {"add", "."});
    write(QDir(path).filePath("selected[1].txt"), "selected working\r\n");
    write(QDir(path).filePath("other.txt"), "other working\r\n");
    write(QDir(path).filePath("untracked.bin"), QByteArray("private\0bytes\r\n", 15));
    auto repository = git::Repository::open(path); repository.appConfig().setValue("autofetch.enable", false); return repository;
  }
  static bool select(TreeView *tree, const QString &name) {
    const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, name, 1, Qt::MatchFixedString | Qt::MatchRecursive);
    if (found.isEmpty()) return false;
    tree->setCurrentIndex(found.first());
    tree->selectionModel()->select(found.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    return true;
  }
  struct ToolbarSettings {
    QMap<QString, QVariant> saved;
    ToolbarSettings() {
      for (const auto key : {"toolbar/commands", "toolbar/configVersion", "toolbar/textBelowIcons"}) {
        saved.insert(key, QSettings().value(key)); QSettings().remove(key);
      }
    }
    ~ToolbarSettings() {
      for (auto it = saved.cbegin(); it != saved.cend(); ++it)
        if (it.value().isValid()) QSettings().setValue(it.key(), it.value()); else QSettings().remove(it.key());
    }
  };
private slots:
  void visibleDiscardPinsPathsAndKeepsOtherStaging() {
    ToolbarSettings settings;
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(select(tree, "selected[1].txt"));
    auto discard = window->findChild<QAction *>("command.discard"); QVERIFY(discard);
    QTRY_VERIFY(discard->isEnabled());
    auto button = qobject_cast<QToolButton *>(window->toolBar()->widgetForAction(discard)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible()); QCOMPARE(button->text(), QString("Discard"));
    const auto head = git(directory.path(), {"rev-parse", "HEAD"});
    const auto index = read(repository.dir().filePath("index"));
    const auto selected = read(directory.filePath("selected[1].txt"));
    const auto other = read(directory.filePath("other.txt")), untracked = read(directory.filePath("untracked.bin"));
    const auto otherEntry = git(directory.path(), {"ls-files", "--stage", "--", "other.txt"});
    QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    QPointer<QMessageBox> confirmation = view->findChild<QMessageBox *>("DiscardSelectionConfirmation"); QVERIFY(confirmation);
    QVERIFY(confirmation->informativeText().contains("staged and working"));
    confirmation->button(QMessageBox::Cancel)->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(confirmation.isNull());
    QCOMPARE(read(repository.dir().filePath("index")), index);
    QCOMPARE(read(directory.filePath("selected[1].txt")), selected);
    QCOMPARE(read(directory.filePath("other.txt")), other); QCOMPARE(read(directory.filePath("untracked.bin")), untracked);
    window->activateWindow(); window->setFocus();
    QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    confirmation = view->findChild<QMessageBox *>("DiscardSelectionConfirmation"); QVERIFY(confirmation);
    QVERIFY(select(tree, "other.txt")); // The reviewed selection remains the original literal path.
    auto accept = confirmation->findChild<QPushButton *>("DiscardButton"); QVERIFY(accept); accept->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_COMPARE(read(directory.filePath("selected[1].txt")), QByteArray("committed\n"));
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QCOMPARE(read(directory.filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(git(directory.path(), {"show", ":selected[1].txt"}), QByteArray("committed\n"));
    QCOMPARE(git(directory.path(), {"ls-files", "--stage", "--", "other.txt"}), otherEntry);
    QCOMPARE(git(directory.path(), {"show", ":other.txt"}), QByteArray("other staging\n"));
    QCOMPARE(read(directory.filePath("other.txt")), other); QCOMPARE(read(directory.filePath("untracked.bin")), untracked);
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), head);
    QTRY_VERIFY(select(tree, "untracked.bin")); QTRY_VERIFY(discard->isEnabled());
    view->selectCommit(repository.head().target(), "selected[1].txt");
    QTRY_VERIFY(view->commits().size() == 1); QTRY_VERIFY(!discard->isEnabled());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) { QDir().mkpath(shots); window->grab().save(QDir(shots).filePath("discard-toolbar.png")); }
  }
  void defaultMigrationAndExplicitRemovalPersist() {
    ToolbarSettings settings;
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    const auto defaults = window->toolBar()->commandIds();
    QCOMPARE(defaults.indexOf("discard"), defaults.indexOf("unstage") + 1);
    auto previous = defaults; previous.removeOne("discard");
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QSettings().setValue("toolbar/commands", previous); QSettings().setValue("toolbar/configVersion", 4);
    window = new MainWindow(repository); window->show(); QCOMPARE(window->toolBar()->commandIds(), defaults);
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    const QStringList custom{"stage", "spacer", "search"}; window->toolBar()->applyCommands(custom, false);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repository); window->show(); QCOMPARE(window->toolBar()->commandIds(), custom);
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    QVERIFY(!window->toolBar()->commandIds().contains("discard"));
  }
  void mixedSelectionDiscardsEverySelectedFile() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    write(dir.filePath("added[1].txt"), "new staged\n");
    git(dir.path(), {"add", "--", "added[1].txt"});
    write(dir.filePath("added[1].txt"), "new working\n");
    const QString untracked = "-new\nfile.txt";
    write(dir.filePath(untracked), "selected untracked\n");
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    const auto otherEntry = git(dir.path(), {"ls-files", "--stage", "--", "other.txt"});
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt", "added[1].txt", untracked});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 3);
    const auto error = git::DiscardWorkflow::apply(snapshot);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("committed\n"));
    QVERIFY(!QFile::exists(dir.filePath("added[1].txt")));
    QVERIFY(!QFile::exists(dir.filePath(untracked)));
    QCOMPARE(git(dir.path(), {"ls-files", "--stage", "--", "other.txt"}), otherEntry);
    QCOMPARE(read(dir.filePath("other.txt")), QByteArray("other working\r\n"));
    QCOMPARE(read(dir.filePath("untracked.bin")), QByteArray("private\0bytes\r\n", 15));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
  }
  void changedAfterReviewRefusesWithoutDiscard() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    const auto index = read(repo.dir().filePath("index"));
    write(dir.filePath("selected[1].txt"), "newer draft\n");
    QVERIFY(!git::DiscardWorkflow::apply(snapshot).isEmpty());
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("newer draft\n"));
    QCOMPARE(read(repo.dir().filePath("index")), index);
  }
  void staleIndexAndHeadRefuseWithoutWrites_data() {
    QTest::addColumn<QString>("change");
    for (const auto &change : {"index", "head", "same-oid-branch"}) QTest::newRow(change) << QString(change);
  }
  void staleIndexAndHeadRefuseWithoutWrites() {
    QFETCH(QString, change);
    QTemporaryDir dir; auto repo = prepare(dir.path());
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt", "untracked.bin"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    if (change == "index") {
      write(dir.filePath("selected[1].txt"), "newer staging\n"); git(dir.path(), {"add", "--", "selected[1].txt"});
      write(dir.filePath("selected[1].txt"), "selected working\r\n");
    } else if (change == "head") {
      git(dir.path(), {"-c", "core.hooksPath=/dev/null", "commit", "--allow-empty", "-m", "New HEAD"});
    } else {
      git(dir.path(), {"branch", "same-target"}); git(dir.path(), {"symbolic-ref", "HEAD", "refs/heads/same-target"});
    }
    const auto index = read(repo.dir().filePath("index"));
    const auto selected = read(dir.filePath("selected[1].txt")), untracked = read(dir.filePath("untracked.bin"));
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    QVERIFY(!git::DiscardWorkflow::apply(snapshot).isEmpty());
    QCOMPARE(read(repo.dir().filePath("index")), index);
    QCOMPARE(read(dir.filePath("selected[1].txt")), selected); QCOMPARE(read(dir.filePath("untracked.bin")), untracked);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QVERIFY(!QFile::exists(repo.dir().filePath("index.lock")));
    QVERIFY(!QFile::exists(repo.dir().filePath("HEAD.lock")));
  }
  void lockedHeadKeepsReviewedIndexAndWorking() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt", "untracked.bin"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    const auto index = read(repo.dir().filePath("index"));
    const auto selected = read(dir.filePath("selected[1].txt")), untracked = read(dir.filePath("untracked.bin"));
    write(repo.dir().filePath("HEAD.lock"), "another branch transaction\n");
    QVERIFY(!git::DiscardWorkflow::apply(snapshot).isEmpty());
    QCOMPARE(read(repo.dir().filePath("index")), index);
    QCOMPARE(read(dir.filePath("selected[1].txt")), selected); QCOMPARE(read(dir.filePath("untracked.bin")), untracked);
    QCOMPARE(read(repo.dir().filePath("HEAD.lock")), QByteArray("another branch transaction\n"));
    QVERIFY(!QFile::exists(repo.dir().filePath("index.lock")));
  }
  void linkedWorktreePreservesBothOtherIndexes_data() {
    QTest::addColumn<bool>("split"); QTest::newRow("normal") << false; QTest::newRow("split-index") << true;
  }
  void linkedWorktreePreservesBothOtherIndexes() {
    QFETCH(bool, split);
    QTemporaryDir original, holder; auto main = prepare(original.path());
    const auto mainIndex = read(main.dir().filePath("index"));
    const auto mainWorking = read(original.filePath("selected[1].txt"));
    const auto root = holder.filePath("linked");
    git(original.path(), {"worktree", "add", "-b", "discard-linked", root});
    auto linked = git::Repository::open(root); QVERIFY(linked.isValid());
    write(QDir(root).filePath("selected[1].txt"), "linked staged\n");
    write(QDir(root).filePath("other.txt"), "linked other staged\n");
    git(root, {"add", "."}); git(root, {"update-index", "--assume-unchanged", "other.txt"});
    if (split) git(root, {"update-index", "--split-index"});
    write(QDir(root).filePath("selected[1].txt"), "linked working\r\n");
    write(QDir(root).filePath("other.txt"), "linked other working\r\n");
    const auto otherEntry = git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"});
    const auto head = git(root, {"rev-parse", "HEAD"});
    const auto snapshot = git::DiscardWorkflow::inspect(root, {"selected[1].txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    const auto error = git::DiscardWorkflow::apply(snapshot); QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(QDir(root).filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(git(root, {"show", ":selected[1].txt"}), QByteArray("committed\n"));
    QCOMPARE(git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), otherEntry);
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("linked other working\r\n"));
    QCOMPARE(read(main.dir().filePath("index")), mainIndex); QCOMPARE(read(original.filePath("selected[1].txt")), mainWorking);
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
    QVERIFY(!QFile::exists(linked.dir().filePath("index.lock")));
    QVERIFY(!QFile::exists(linked.dir().filePath("HEAD.lock")));
    QVERIFY(!QFile::exists(main.dir().filePath("refs/heads/discard-linked.lock")));
  }
  void restoreHoldsHeadGuardAndKeepsNewerUntrackedBytes() {
    QTemporaryDir dir, tools; auto repo = prepare(dir.path());
    const auto script = tools.filePath("smudge.sh");
    write(script,
        "#!/bin/sh\ncat\nprintf 'new during restore\\n' > injected.txt\n"
        "if git update-ref HEAD HEAD > /dev/null 2> ref-guard-error.txt; then\n"
        "  printf 'unguarded\\n' > ref-guard-result.txt\nelse\n"
        "  printf 'locked\\n' > ref-guard-result.txt\nfi\n");
    write(dir.filePath(".gitattributes"), "* filter=discard-test\n");
    git(dir.path(), {"config", "filter.discard-test.smudge", "sh '" + script + "'"});
    git(dir.path(), {"config", "filter.discard-test.required", "true"});
    write(dir.filePath("injected.txt"), "reviewed old bytes\n");
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    const auto other = git(dir.path(), {"ls-files", "--stage", "-z", "--", "other.txt"});
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt", "injected.txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    const auto error = git::DiscardWorkflow::apply(snapshot);
    QVERIFY(!error.isEmpty()); QVERIFY(error.contains("changed while"));
    QCOMPARE(read(dir.filePath("injected.txt")), QByteArray("new during restore\n"));
    QCOMPARE(read(dir.filePath("ref-guard-result.txt")), QByteArray("locked\n"));
    QVERIFY(read(dir.filePath("ref-guard-error.txt")).contains(".lock"));
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(git(dir.path(), {"show", ":selected[1].txt"}), QByteArray("committed\n"));
    QCOMPARE(git(dir.path(), {"ls-files", "--stage", "-z", "--", "other.txt"}), other);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QVERIFY(!QFile::exists(repo.dir().filePath("index.lock")));
    QVERIFY(!QFile::exists(repo.dir().filePath("HEAD.lock")));
  }
  void deletedDirectoryAndSelectedRename() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    git(dir.path(), {"reset", "--hard", "HEAD"});
    QVERIFY(QDir(dir.path()).mkpath("removed/sub"));
    write(dir.filePath("removed/a"), "a\n"); write(dir.filePath("removed/sub/b"), "b\n");
    git(dir.path(), {"add", "removed"}); git(dir.path(), {"commit", "-m", "Directory"});
    QVERIFY(QDir(dir.filePath("removed")).removeRecursively());
    auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"removed"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 2);
    QVERIFY(git::DiscardWorkflow::apply(snapshot).isEmpty());
    QCOMPARE(read(dir.filePath("removed/sub/b")), QByteArray("b\n"));
    git(dir.path(), {"mv", "selected[1].txt", "renamed.txt"});
    snapshot = git::DiscardWorkflow::inspect(dir.path(), {"renamed.txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 2);
    QVERIFY(git::DiscardWorkflow::apply(snapshot).isEmpty());
    QVERIFY(!QFile::exists(dir.filePath("renamed.txt")));
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("committed\n"));
  }
  void lockedIndexKeepsAllReviewedBytes() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    write(dir.filePath("new.txt"), "keep\n");
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt", "new.txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    const auto index = read(repo.dir().filePath("index"));
    write(repo.dir().filePath("index.lock"), "lock\n");
    QVERIFY(!git::DiscardWorkflow::apply(snapshot).isEmpty());
    QCOMPARE(read(repo.dir().filePath("index")), index);
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("selected working\r\n"));
    QCOMPARE(read(dir.filePath("new.txt")), QByteArray("keep\n"));
  }
  void allSelectedRowsReachDiscardConfirmationAndExecution() {
    ToolbarSettings settings;
    QTemporaryDir dir; auto repo = prepare(dir.path());
    write(dir.filePath("added.txt"), "staged\n"); git(dir.path(), {"add", "added.txt"});
    write(dir.filePath("added.txt"), "working\n");
    QPointer<MainWindow> window = new MainWindow(repo); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY(!view->isLoading());
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(select(tree, "selected[1].txt"));
    for (const auto &path : {"added.txt", "untracked.bin"}) {
      const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      QVERIFY(!found.isEmpty());
      tree->selectionModel()->select(found.first(), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 3);
    auto action = window->findChild<QAction *>("command.discard"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(window->toolBar()->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isEnabled()); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    auto dialog = view->findChild<QMessageBox *>("DiscardSelectionConfirmation");
    for (const auto &path : {"selected[1].txt", "added.txt", "untracked.bin"}) QVERIFY(dialog->detailedText().contains(path));
    QTest::mouseClick(dialog->findChild<QPushButton *>("DiscardButton"), Qt::LeftButton);
    QTRY_VERIFY(!QFile::exists(dir.filePath("added.txt")) && !QFile::exists(dir.filePath("untracked.bin")));
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(read(dir.filePath("other.txt")), QByteArray("other working\r\n"));
    QCOMPARE(git(dir.path(), {"show", ":other.txt"}), QByteArray("other staging\n"));
    QTRY_VERIFY(!view->isLoading());
  }
  void unbornDiscardPreservesUnselectedStaging() {
    QTemporaryDir dir;
    git(dir.path(), {"init", "--initial-branch=main"});
    write(dir.filePath("selected.txt"), "selected\n");
    write(dir.filePath("other.txt"), "keep\n");
    git(dir.path(), {"add", "."});
    const auto other = git(dir.path(), {"ls-files", "--stage", "--", "other.txt"});
    auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected.txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QVERIFY(!snapshot.hasHead);
    const auto error = git::DiscardWorkflow::apply(snapshot);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(!QFile::exists(dir.filePath("selected.txt")));
    QCOMPARE(git(dir.path(), {"ls-files", "--stage", "--", "other.txt"}), other);
    QCOMPARE(read(dir.filePath("other.txt")), QByteArray("keep\n"));
  }
  void recreatedStagedDeletionRestoresHead() {
    QTemporaryDir dir; auto repo = prepare(dir.path());
    git(dir.path(), {"rm", "-f", "--", "selected[1].txt"});
    write(dir.filePath("selected[1].txt"), "recreated untracked\n");
    const auto snapshot = git::DiscardWorkflow::inspect(dir.path(), {"selected[1].txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 1);
    QCOMPARE(snapshot.tracked.size(), 1);
    const auto error = git::DiscardWorkflow::apply(snapshot);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(dir.filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(git(dir.path(), {"show", ":selected[1].txt"}), QByteArray("committed\n"));
  }
};
TEST_MAIN(TestDiscardSelection)
#include "DiscardSelection.moc"
