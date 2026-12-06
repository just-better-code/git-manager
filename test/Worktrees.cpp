// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "git/Worktrees.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/WorktreesDialog.h"
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QClipboard>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QLineEdit>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QTreeWidget>

class TestWorktrees : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QTemporaryDir destinations;
    QString root;
    QByteArray head;
    Fixture() {
      root = repo->workdir().path(); repo->appConfig().setValue("autofetch.enable", false);
      write(QDir(root).filePath("base.txt"), "base\n"); git(root, {"add", "base.txt"});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"}); git(root, {"branch", "topic"});
      git(root, {"tag", "v1"}); head = git(root, {"rev-parse", "HEAD"});
    }
    QString path(const QString &name) const { return QDir(destinations.path()).filePath(name); }
    QString linked() {
      auto result = git::Worktrees::create(root, path("linked worktree"), git::Worktrees::ExistingBranch, "topic", {});
      if (!result.error.isEmpty()) qFatal("Fixture worktree failed: %s", qPrintable(result.error));
      return result.path;
    }
  };
private slots:
  void hiddenIndexFlagsProtectActualWorkingBytes_data() {
    QTest::addColumn<QString>("flag"); QTest::newRow("assume") << QString("--assume-unchanged");
    QTest::newRow("skip") << QString("--skip-worktree");
  }
  void hiddenIndexFlagsProtectActualWorkingBytes() {
    QFETCH(QString, flag);
    Fixture f; const auto path = f.linked();
    const auto review = git::Worktrees::inspectRemoval(f.root, path); QVERIFY(review.error.isEmpty());
    git(path, {"update-index", flag, "--", "base.txt"});
    write(QDir(path).filePath("base.txt"), "hidden working bytes\r\n");
    QVERIFY(git(path, {"status", "--porcelain"}).isEmpty());
    const auto result = git::Worktrees::remove(f.root, review);
    QVERIFY(result.error.contains("assume-unchanged")); QVERIFY(!result.changed);
    QCOMPARE(read(QDir(path).filePath("base.txt")), QByteArray("hidden working bytes\r\n"));
  }
  void uniqueDetachedHistoryMustBeKeptBeforeRemoveOrPrune_data() {
    QTest::addColumn<bool>("obsolete"); QTest::newRow("remove") << false; QTest::newRow("prune") << true;
  }
  void uniqueDetachedHistoryMustBeKeptBeforeRemoveOrPrune() {
    QFETCH(bool, obsolete);
    Fixture f;
    const auto created = git::Worktrees::create(f.root, f.path("unique detached"), git::Worktrees::Detached, {}, "HEAD");
    QVERIFY(created.error.isEmpty());
    const auto tree = git(f.root, {"rev-parse", "HEAD^{tree}"});
    const auto unique = git(f.root, {"commit-tree", QString::fromLatin1(tree), "-p", QString::fromLatin1(f.head), "-m", "Detached work"});
    git(created.path, {"checkout", "--detach", QString::fromLatin1(unique)});
    const auto gitdir = QString::fromUtf8(git(created.path, {"rev-parse", "--path-format=absolute", "--git-dir"}));
    const auto log = read(QDir(gitdir).filePath("logs/HEAD"));
    // Also preserve unique commits retained only in this worktree's reflog.
    git(created.path, {"checkout", "--detach", QString::fromLatin1(f.head)});
    if (obsolete) QVERIFY(QDir(created.path).removeRecursively());
    const auto error = obsolete ? git::Worktrees::inspectPrune(f.root).error : git::Worktrees::inspectRemoval(f.root, created.path).error;
    QVERIFY(error.contains(QString::fromLatin1(unique))); QVERIFY(error.contains("Keep Commit as Branch"));
    QVERIFY(read(QDir(gitdir).filePath("logs/HEAD")).contains(log));
    const auto kept = git::Worktrees::keepCommit(f.root, QString::fromLatin1(unique), "saved/detached");
    QVERIFY2(kept.error.isEmpty(), qPrintable(kept.error));
    if (obsolete) {
      const auto review = git::Worktrees::inspectPrune(f.root); QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
      const auto result = git::Worktrees::prune(f.root, review); QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(result.changed);
    } else {
      const auto review = git::Worktrees::inspectRemoval(f.root, created.path); QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
      const auto result = git::Worktrees::remove(f.root, review); QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(result.changed);
    }
    git(f.root, {"reflog", "expire", "--expire=now", "--all"}); git(f.root, {"gc", "--prune=now"});
    QCOMPARE(git(f.root, {"rev-parse", "saved/detached"}), unique);
    QVERIFY(!git(f.root, {"cat-file", "-p", QString::fromLatin1(unique)}).isEmpty());
  }
  void recoveryMetadataPreventsRemovalAndPruning_data() {
    QTest::addColumn<QString>("name"); QTest::addColumn<bool>("obsolete");
    for (const auto name : {"undo-index-backup-fixture", "git-manager/pull-stash.json", "git-manager/interactive-rebase/manifest", "git-manager-subtree-pending.json", "git-manager-bisect-try"})
      for (bool obsolete : {false, true}) QTest::newRow(qPrintable(QString(name) + (obsolete ? "-prune" : "-remove"))) << QString(name) << obsolete;
  }
  void recoveryMetadataPreventsRemovalAndPruning() {
    QFETCH(QString, name); QFETCH(bool, obsolete);
    Fixture f; const auto path = f.linked();
    const auto gitdir = QString::fromUtf8(git(path, {"rev-parse", "--path-format=absolute", "--git-dir"}));
    const auto backup = QDir(gitdir).filePath(name); QVERIFY(QDir().mkpath(QFileInfo(backup).absolutePath()));
    const auto bytes = name.startsWith("undo-index") ? read(QDir(gitdir).filePath("index")) : QByteArray("unique recovery bytes\0retained", 30);
    const auto clean = git::Worktrees::inspectRemoval(f.root, path); QVERIFY(clean.error.isEmpty());
    write(backup, bytes);
    if (obsolete) {
      QVERIFY(QDir(path).removeRecursively()); QVERIFY(!git::Worktrees::inspectPrune(f.root).error.isEmpty());
    } else {
      const auto result = git::Worktrees::remove(f.root, clean); QVERIFY(!result.error.isEmpty()); QVERIFY(!result.changed); QVERIFY(QFileInfo(path).isDir());
    }
    QCOMPARE(read(backup), bytes);
  }
  void staleStagingIsNotPruned() {
    Fixture f; const auto path = f.linked();
    write(QDir(path).filePath("base.txt"), "staged only\n"); git(path, {"add", "base.txt"});
    const auto indexPath = QString::fromUtf8(git(path, {"rev-parse", "--path-format=absolute", "--git-path", "index"}));
    const auto index = read(indexPath); QVERIFY(QDir(path).removeRecursively());
    const auto review = git::Worktrees::inspectPrune(f.root); QVERIFY(review.error.contains("staging"));
    QCOMPARE(read(indexPath), index);
  }
  void managerKeepsUniqueDetachedCommitWithoutChangingWorktrees() {
    Fixture f;
    const auto created = git::Worktrees::create(f.root, f.path("keep detached"), git::Worktrees::Detached, {}, "HEAD");
    QVERIFY(created.error.isEmpty());
    const auto treeOid = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD^{tree}"}));
    const auto unique = git(f.root, {"commit-tree", treeOid, "-p", QString::fromLatin1(f.head), "-m", "Keep from manager"});
    git(created.path, {"checkout", "--detach", QString::fromLatin1(unique)});
    MainWindow window(f.repo); window.show(); Test::refresh(window.currentView(), false);
    window.currentView()->manageWorktrees();
    QPointer<WorktreesDialog> manager = window.findChild<WorktreesDialog *>(); QVERIFY(manager);
    auto list = manager->findChild<QTreeWidget *>("WorktreesList"); QTRY_COMPARE(list->topLevelItemCount(), 2);
    for (int i = 0; i < list->topLevelItemCount(); ++i) if (list->topLevelItem(i)->data(0, Qt::UserRole).toString() == created.path) list->setCurrentItem(list->topLevelItem(i));
    auto keep = manager->findChild<QPushButton *>("KeepWorktreeCommit"); QVERIFY(keep && keep->isEnabled()); QTest::mouseClick(keep, Qt::LeftButton);
    auto dialog = manager->findChild<QDialog *>("KeepWorktreeCommitDialog"); QVERIFY(dialog);
    QCOMPARE(dialog->findChild<QLineEdit *>("KeepWorktreeCommitId")->text(), QString::fromLatin1(unique));
    dialog->findChild<QLineEdit *>("KeepWorktreeBranchName")->setText("saved/from-ui");
    QTest::mouseClick(dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(f.repo->lookupBranch("saved/from-ui", GIT_BRANCH_LOCAL).isValid(), 10000);
    QTRY_VERIFY(keep->isEnabled());
    QCOMPARE(git(f.root, {"rev-parse", "saved/from-ui"}), unique);
    QCOMPARE(git(created.path, {"rev-parse", "HEAD"}), unique);
    QVERIFY(QFileInfo(created.path).isDir());
    manager->reject(); QTRY_VERIFY(manager.isNull());
  }
  void creationModesAndRemovalPreserveSourceAndBranches() {
    Fixture f;
    const auto index = read(f.repo->dir().filePath("index"));
    write(QDir(f.root).filePath("base.txt"), "source working bytes\r\n");
    const auto linked = f.linked();
    QCOMPARE(read(QDir(linked).filePath("base.txt")), QByteArray("base\n"));
    QVERIFY(!git::Worktrees::create(f.root, f.path("occupied"), git::Worktrees::ExistingBranch, "main", {}).error.isEmpty());
    QVERIFY(!QFileInfo::exists(f.path("occupied")));
    auto fresh = git::Worktrees::create(f.root, f.path("new branch"), git::Worktrees::NewBranch, "feature/worktree", "v1");
    QVERIFY2(fresh.error.isEmpty(), qPrintable(fresh.error));
    QCOMPARE(git(fresh.path, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/feature/worktree"));
    auto detached = git::Worktrees::create(f.root, f.path("detached"), git::Worktrees::Detached, {}, "v1");
    QVERIFY2(detached.error.isEmpty(), qPrintable(detached.error));
    QCOMPARE(git(detached.path, {"rev-parse", "HEAD"}), f.head);
    const auto headFile = QString::fromUtf8(git(detached.path, {"rev-parse", "--path-format=absolute", "--git-path", "HEAD"}));
    QCOMPARE(read(headFile).trimmed(), f.head);
    auto reviewed = git::Worktrees::inspectRemoval(f.root, linked);
    QVERIFY2(reviewed.error.isEmpty(), qPrintable(reviewed.error));
    auto removed = git::Worktrees::remove(f.root, reviewed);
    QVERIFY2(removed.error.isEmpty(), qPrintable(removed.error)); QVERIFY(removed.changed);
    QVERIFY(!QFileInfo::exists(linked)); QCOMPARE(git(f.root, {"rev-parse", "topic"}), f.head);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.head);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath("base.txt")), QByteArray("source working bytes\r\n"));
    const auto listing = git::Worktrees::list(f.root);
    QVERIFY(listing.error.isEmpty()); QCOMPARE(listing.entries.size(), 3);
  }
  void removalProtectsWorktrees_data() {
    QTest::addColumn<QString>("kind");
    for (const auto kind : {"main", "current", "locked", "tracked", "untracked", "ignored", "pending", "changed-head"})
      QTest::newRow(kind) << QString(kind);
  }
  void removalProtectsWorktrees() {
    QFETCH(QString, kind);
    Fixture f; const auto path = f.linked();
    const auto clean = git::Worktrees::inspectRemoval(f.root, path);
    QVERIFY(clean.error.isEmpty());
    if (kind == "main") { QVERIFY(!git::Worktrees::inspectRemoval(f.root, f.root).error.isEmpty()); return; }
    if (kind == "current") { QVERIFY(!git::Worktrees::inspectRemoval(path, path).error.isEmpty()); return; }
    if (kind == "locked") git(f.root, {"worktree", "lock", "--reason", "Keep this checkout", path});
    if (kind == "tracked") write(QDir(path).filePath("base.txt"), "dirty\n");
    if (kind == "untracked") write(QDir(path).filePath("new.txt"), "untracked\n");
    if (kind == "ignored") {
      write(f.repo->dir().filePath("info/exclude"), "ignored.bin\n");
      write(QDir(path).filePath("ignored.bin"), "ignored bytes\n");
    }
    if (kind == "pending") write(QString::fromUtf8(git(path, {"rev-parse", "--path-format=absolute", "--git-path", "CHERRY_PICK_HEAD"})), f.head + '\n');
    if (kind == "changed-head") git(path, {"checkout", "--detach"});
    const auto result = git::Worktrees::remove(f.root, clean);
    QVERIFY(!result.error.isEmpty()); QVERIFY(!result.changed); QVERIFY(QFileInfo(path).isDir());
    QCOMPARE(git(f.root, {"rev-parse", "topic"}), f.head);
    if (kind == "tracked") QCOMPARE(read(QDir(path).filePath("base.txt")), QByteArray("dirty\n"));
    if (kind == "untracked") QCOMPARE(read(QDir(path).filePath("new.txt")), QByteArray("untracked\n"));
    if (kind == "ignored") QCOMPARE(read(QDir(path).filePath("ignored.bin")), QByteArray("ignored bytes\n"));
  }
  void pruneObsoleteKeepsBranchesLockedAndLiveWorktrees() {
    Fixture f; const auto stale = f.linked();
    auto locked = git::Worktrees::create(f.root, f.path("locked"), git::Worktrees::NewBranch, "locked", "HEAD");
    QVERIFY(locked.error.isEmpty()); git(f.root, {"worktree", "lock", locked.path});
    QVERIFY(QDir(stale).removeRecursively()); QVERIFY(QDir(locked.path).removeRecursively());
    const auto review = git::Worktrees::inspectPrune(f.root);
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error)); QVERIFY(!review.preview.isEmpty());
    const auto result = git::Worktrees::prune(f.root, review);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(result.changed);
    const auto list = git::Worktrees::list(f.root); QVERIFY(list.error.isEmpty()); QCOMPARE(list.entries.size(), 2);
    QCOMPARE(git(f.root, {"rev-parse", "topic"}), f.head); QCOMPARE(git(f.root, {"rev-parse", "locked"}), f.head);
    QVERIFY(QFileInfo(f.root).isDir());
  }
  void pendingObsoleteMetadataAndStaleReviewAreProtected() {
    Fixture f; const auto stale = f.linked();
    const auto marker = QString::fromUtf8(git(stale, {"rev-parse", "--path-format=absolute", "--git-path", "BISECT_START"}));
    write(marker, "topic\n"); QVERIFY(QDir(stale).removeRecursively());
    QVERIFY(!git::Worktrees::inspectPrune(f.root).error.isEmpty());
    QVERIFY(QFile::remove(marker));
    const auto review = git::Worktrees::inspectPrune(f.root); QVERIFY(review.error.isEmpty());
    const auto fresh = git::Worktrees::create(f.root, f.path("fresh"), git::Worktrees::Detached, {}, "HEAD"); QVERIFY(fresh.error.isEmpty());
    QVERIFY(!git::Worktrees::prune(f.root, review).error.isEmpty());
    QCOMPARE(git::Worktrees::list(f.root).entries.size(), 3);
  }
  void invalidCreationNeverOverwritesExistingFiles() {
    Fixture f; const auto file = f.path("existing"); write(file, "keep\n");
    QVERIFY(!git::Worktrees::create(f.root, file, git::Worktrees::Detached, {}, "HEAD").error.isEmpty());
    QCOMPARE(read(file), QByteArray("keep\n"));
    QVERIFY(!git::Worktrees::create(f.root, f.repo->dir().filePath("unsafe"), git::Worktrees::Detached, {}, "HEAD").error.isEmpty());
    QVERIFY(!QFileInfo::exists(f.repo->dir().filePath("unsafe")));
    QVERIFY(!git::Worktrees::create(f.root, f.path("invalid"), git::Worktrees::NewBranch, "feature", "missing-start").error.isEmpty());
    QVERIFY(!f.repo->lookupBranch("feature", GIT_BRANCH_LOCAL).isValid());
  }
  void managerRoutesCreateOpenRemoveAndCancel_data() {
    QTest::addColumn<bool>("history"); QTest::newRow("Main") << false; QTest::newRow("History") << true;
  }
  void managerRoutesCreateOpenRemoveAndCancel() {
    QFETCH(bool, history);
    Fixture f;
    auto settings = Settings::instance(); const auto previous = settings->value(Setting::Id::OpenAllReposInTabs);
    settings->setValue(Setting::Id::OpenAllReposInTabs, false);
    MainWindow window(f.repo); window.show(); Test::refresh(window.currentView(), false);
    window.currentView()->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    auto action = window.findChild<QAction *>("command.worktrees"); QVERIFY(action && action->isEnabled()); action->trigger();
    QPointer<WorktreesDialog> dialog = window.findChild<WorktreesDialog *>(); QVERIFY(dialog);
    auto tree = dialog->findChild<QTreeWidget *>("WorktreesList"); QVERIFY(tree);
    QTRY_COMPARE(tree->topLevelItemCount(), 1);
    auto mode = dialog->findChild<QComboBox *>("WorktreeCreateMode"); mode->setCurrentIndex(git::Worktrees::NewBranch);
    dialog->findChild<QComboBox *>("WorktreeBranch")->setEditText("ui/worktree");
    const auto path = f.path("UI worktree"); dialog->findChild<QLineEdit *>("WorktreePath")->setText(path);
    auto create = dialog->findChild<QPushButton *>("CreateWorktree"); QTRY_VERIFY(create->isEnabled()); QTest::mouseClick(create, Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 2, 10000);
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QVERIFY(QDir().mkpath(screenshots));
      QVERIFY(dialog->grab().save(QDir(screenshots).filePath(history ? "worktrees-history.png" : "worktrees-main.png")));
    }
    QCOMPARE(git(path, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/ui/worktree"));
    auto open = dialog->findChild<QPushButton *>("OpenWorktree"); QTRY_VERIFY(open->isEnabled());
    tree->setFocus(); QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier); QCOMPARE(QApplication::clipboard()->text(), path);
    QTest::keyClick(tree, Qt::Key_A, Qt::ControlModifier); QCOMPARE(tree->selectedItems().size(), 2);
    QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier); QCOMPARE(QApplication::clipboard()->text(), f.root + '\n' + path);
    QVERIFY(!open->isEnabled()); QVERIFY(!dialog->findChild<QPushButton *>("RemoveWorktree")->isEnabled());
    tree->clearSelection();
    for (int i = 0; i < tree->topLevelItemCount(); ++i) if (tree->topLevelItem(i)->data(0, Qt::UserRole).toString() == path) { tree->setCurrentItem(tree->topLevelItem(i)); tree->topLevelItem(i)->setSelected(true); }
    tree->setFocus(); QTest::keyClick(tree, Qt::Key_Return);
    MainWindow *opened = nullptr;
    for (auto widget : QApplication::topLevelWidgets()) if (auto candidate = qobject_cast<MainWindow *>(widget); candidate && candidate != &window && candidate->currentView() && candidate->currentView()->repo().workdir().path() == path) opened = candidate;
    QVERIFY(opened); opened->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog->activateWindow(); tree->setFocus();
    auto remove = dialog->findChild<QPushButton *>("RemoveWorktree"); QTRY_VERIFY(remove->isEnabled()); QTest::keyClick(tree, Qt::Key_Delete);
    QTRY_VERIFY(dialog->findChild<QMessageBox *>());
    auto confirm = dialog->findChild<QMessageBox *>(); QTest::mouseClick(confirm->button(QMessageBox::Cancel), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(QFileInfo(path).isDir());
    tree->setFocus(); QTest::keyClick(tree, Qt::Key_Delete); QTRY_VERIFY(dialog->findChild<QMessageBox *>());
    confirm = dialog->findChild<QMessageBox *>(); QTest::mouseClick(confirm->button(QMessageBox::Yes), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 1, 10000);
    QVERIFY(!QFileInfo::exists(path)); QCOMPARE(git(f.root, {"rev-parse", "ui/worktree"}), f.head);
    dialog->reject(); QTRY_VERIFY(dialog.isNull()); settings->setValue(Setting::Id::OpenAllReposInTabs, previous);
  }
};

TEST_MAIN(TestWorktrees)
#include "Worktrees.moc"
