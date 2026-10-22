// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/SelectiveStash.h"
#include "git/Config.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/MenuBar.h"
#include "ui/ReferenceView.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QSignalSpy>

class TestSelectiveStash : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_LITERAL_PATHSPECS", "1");
    env.insert("GIT_OPTIONAL_LOCKS", "0");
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
      git(root, {"config", "commit.gpgsign", "false"});
      for (const auto &name : {"selected.txt", "other.txt", "removed.txt", "assumed.txt", "skipped.txt"})
        write(QDir(root).filePath(name), QByteArray(name) + " base\n");
      git(root, {"add", "."});
      git(root, {"commit", "-m", "Base"});
    }
    QString file(const QString &path) const { return QDir(root).filePath(path); }
    QByteArray stash(const QString &message, const QByteArray &bytes) {
      write(file("selected.txt"), bytes);
      git(root, {"stash", "push", "-m", message});
      return git(root, {"rev-parse", "refs/stash"}).trimmed();
    }
  };
  static QList<QByteArray> reflogLines(const QString &root) {
    const auto path = QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "logs/refs/stash"})).trimmed();
    auto lines = read(path).split('\n');
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    return lines;
  }
  static QByteArray commitHeaders(const QString &root, const QByteArray &id) {
    return git(root, {"cat-file", "commit", QString::fromLatin1(id)}).split('\n').mid(0, 5).join('\n');
  }
  static bool hasError(RepoView *view, const QString &part) {
    for (const auto entry : view->findChildren<LogEntry *>())
      if (entry->kind() == LogEntry::Error && entry->text().contains(part, Qt::CaseInsensitive)) return true;
    return false;
  }
private slots:
  void selectedFilesPreserveOtherStagingAndWorking_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary index") << false;
    QTest::newRow("split index") << true;
  }
  void selectedFilesPreserveOtherStagingAndWorking() {
    QFETCH(bool, split);
    Fixture fixture;
    const auto head = git(fixture.root, {"rev-parse", "HEAD"});
    const QByteArray staged("selected staged\r\n");
    const QByteArray working("\xEF\xBB\xBFselected working\r\nno newline");
    const QByteArray otherStaged("other staged\n"), otherWorking("other working\r\n");
    write(fixture.file("selected.txt"), staged);
    write(fixture.file("other.txt"), otherStaged);
    git(fixture.root, {"add", "--", "selected.txt", "other.txt"});
    write(fixture.file("selected.txt"), working);
    write(fixture.file("other.txt"), otherWorking);
    git(fixture.root, {"update-index", "--assume-unchanged", "assumed.txt"});
    git(fixture.root, {"update-index", "--skip-worktree", "skipped.txt"});
    write(fixture.file("assumed.txt"), "assumed working\n");
    write(fixture.file("skipped.txt"), "skipped working\n");
    if (split) git(fixture.root, {"update-index", "--split-index"});
    const auto flags = git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"});
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto beforeIndex = read(opened.snapshot.indexPath);
    QCOMPARE(beforeIndex, opened.snapshot.indexBytes);
    const auto saved = git::SelectiveStash::save(opened.snapshot, "Selected only");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QVERIFY(saved.changed);
    QVERIFY(!saved.stashId.isEmpty());
    QCOMPARE(git(fixture.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(read(fixture.file("other.txt")), otherWorking);
    QCOMPARE(git(fixture.root, {"show", ":other.txt"}), otherStaged);
    QCOMPARE(git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"}), flags);
    QCOMPARE(read(fixture.file("assumed.txt")), QByteArray("assumed working\n"));
    QCOMPARE(read(fixture.file("skipped.txt")), QByteArray("skipped working\n"));
    const auto id = QString::fromLatin1(saved.stashId);
    QCOMPARE(git(fixture.root, {"show", id + ":selected.txt"}), working);
    QCOMPARE(git(fixture.root, {"show", id + "^2:selected.txt"}), staged);
    QCOMPARE(git(fixture.root, {"show", id + ":other.txt"}), QByteArray("other.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", id + "^2:other.txt"}), QByteArray("other.txt base\n"));
    QTemporaryDir roundtrip;
    git(fixture.root, {"worktree", "add", "--detach", roundtrip.path(), "HEAD"});
    git(roundtrip.path(), {"stash", "apply", "--index", id});
    QCOMPARE(read(QDir(roundtrip.path()).filePath("selected.txt")), working);
    QCOMPARE(git(roundtrip.path(), {"show", ":selected.txt"}), staged);
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(read(fixture.file("other.txt")), otherWorking);
    QCOMPARE(git(fixture.root, {"show", ":other.txt"}), otherStaged);
    QCOMPARE(git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"}), flags);
    QVERIFY(!QFileInfo::exists(opened.snapshot.indexPath + ".lock"));
  }
  void literalNamesUntrackedAndRemovedFiles() {
    Fixture fixture;
    const QString selected("odd\n[glob]*.txt"), untracked("-new\n[file].txt");
    write(fixture.file(selected), "literal base\n");
    write(fixture.file("oddXglobY.txt"), "neighbor base\n");
    git(fixture.root, {"add", "."});
    git(fixture.root, {"commit", "-m", "Literal paths"});
    write(fixture.file(selected), "literal working\n");
    write(fixture.file("oddXglobY.txt"), "neighbor working\n");
    write(fixture.file(untracked), QByteArray("untracked\0bytes", 15));
    write(fixture.file("unselected-new.txt"), "keep untracked\n");
    QVERIFY(QFile::remove(fixture.file("removed.txt")));
    const auto opened = git::SelectiveStash::inspect(fixture.root, {selected, untracked, "removed.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto saved = git::SelectiveStash::save(opened.snapshot, "Odd paths");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QCOMPARE(read(fixture.file(selected)), QByteArray("literal base\n"));
    QCOMPARE(read(fixture.file("removed.txt")), QByteArray("removed.txt base\n"));
    QVERIFY(!QFileInfo::exists(fixture.file(untracked)));
    QCOMPARE(read(fixture.file("oddXglobY.txt")), QByteArray("neighbor working\n"));
    QCOMPARE(read(fixture.file("unselected-new.txt")), QByteArray("keep untracked\n"));
    git(fixture.root, {"stash", "apply", "--index", QString::fromLatin1(saved.stashId)});
    QCOMPARE(read(fixture.file(selected)), QByteArray("literal working\n"));
    QCOMPARE(read(fixture.file(untracked)), QByteArray("untracked\0bytes", 15));
    QVERIFY(!QFileInfo::exists(fixture.file("removed.txt")));
    QCOMPARE(read(fixture.file("oddXglobY.txt")), QByteArray("neighbor working\n"));
  }
  void staleAndLockedSelectionLeavesAllBytes_data() {
    QTest::addColumn<QString>("change");
    QTest::newRow("working changed") << QString("working");
    QTest::newRow("index changed") << QString("index");
    QTest::newRow("HEAD changed") << QString("head");
    QTest::newRow("index locked") << QString("lock");
  }
  void staleAndLockedSelectionLeavesAllBytes() {
    QFETCH(QString, change);
    Fixture fixture;
    write(fixture.file("selected.txt"), "selected staged\n");
    git(fixture.root, {"add", "--", "selected.txt"});
    write(fixture.file("selected.txt"), "selected working\n");
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    if (change == "working") write(fixture.file("selected.txt"), "new external working\n");
    if (change == "index") git(fixture.root, {"add", "--", "selected.txt"});
    if (change == "head") git(fixture.root, {"commit", "--allow-empty", "-m", "External commit"});
    if (change == "lock") write(opened.snapshot.indexPath + ".lock", "external lock\n");
    const auto index = read(opened.snapshot.indexPath), working = read(fixture.file("selected.txt"));
    const auto result = git::SelectiveStash::save(opened.snapshot, "Must not write");
    QVERIFY(!result.ok());
    QVERIFY(!result.changed);
    QVERIFY(result.stashId.isEmpty());
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(read(fixture.file("selected.txt")), working);
    QVERIFY(fixture.repo->stashes().isEmpty());
    if (change == "lock") QCOMPARE(read(opened.snapshot.indexPath + ".lock"), QByteArray("external lock\n"));
    else QVERIFY(!QFileInfo::exists(opened.snapshot.indexPath + ".lock"));
  }
  void renameOlderOidPreservesOrderMetadataAndDirtyState() {
    Fixture fixture;
    const auto target = fixture.stash("Older", "older\n");
    fixture.stash("Middle", "middle\n");
    fixture.stash("Newest", "newest\n");
    write(fixture.file("other.txt"), "other staged\n");
    git(fixture.root, {"add", "--", "other.txt"});
    write(fixture.file("other.txt"), "other working\n");
    const auto indexPath = QString::fromUtf8(git(fixture.root, {"rev-parse", "--path-format=absolute", "--git-path", "index"})).trimmed();
    const auto index = read(indexPath), working = read(fixture.file("other.txt"));
    const auto before = reflogLines(fixture.root);
    const auto ids = git(fixture.root, {"reflog", "show", "--format=%H", "refs/stash"}).split('\n');
    const auto result = git::SelectiveStash::rename(fixture.root, target, "Перейменований stash");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.changed);
    QVERIFY(result.stashId != target);
    const auto after = reflogLines(fixture.root);
    QCOMPARE(after.size(), before.size());
    const auto nextIds = git(fixture.root, {"reflog", "show", "--format=%H", "refs/stash"}).split('\n');
    QCOMPARE(nextIds[0], ids[0]);
    QCOMPARE(nextIds[1], ids[1]);
    QCOMPARE(nextIds[2], result.stashId);
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), ids[0]);
    for (int i = 0; i < before.size(); ++i) {
      QCOMPARE(after[i].mid(82, after[i].indexOf('\t') - 82), before[i].mid(82, before[i].indexOf('\t') - 82));
      if (i != 0) QCOMPARE(after[i].mid(after[i].indexOf('\t')), before[i].mid(before[i].indexOf('\t')));
    }
    QCOMPARE(commitHeaders(fixture.root, result.stashId), commitHeaders(fixture.root, target));
    QCOMPARE(git(fixture.root, {"show", "-s", "--format=%s", QString::fromLatin1(result.stashId)}).trimmed(), QString("Перейменований stash").toUtf8());
    QCOMPARE(read(indexPath), index);
    QCOMPARE(read(fixture.file("other.txt")), working);
  }
  void renameNewestMissingAndLockedTarget() {
    Fixture fixture;
    fixture.stash("Older", "older\n");
    const auto target = fixture.stash("Newest", "newest\n");
    const auto result = git::SelectiveStash::rename(fixture.root, target, "Renamed newest");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), result.stashId);
    const auto before = reflogLines(fixture.root);
    const auto missing = git::SelectiveStash::rename(fixture.root, target, "Missing old OID");
    QVERIFY(!missing.ok());
    QCOMPARE(reflogLines(fixture.root), before);
    const auto lock = QString::fromUtf8(git(fixture.root, {"rev-parse", "--path-format=absolute", "--git-path", "refs/stash.lock"})).trimmed();
    write(lock, "external lock\n");
    const auto locked = git::SelectiveStash::rename(fixture.root, result.stashId, "Locked");
    QVERIFY(!locked.ok());
    QCOMPARE(reflogLines(fixture.root), before);
    QCOMPARE(read(lock), QByteArray("external lock\n"));
  }
  void dialogsCancelAndRejectStaleSelection() {
    Fixture fixture;
    fixture.stash("Keep", "stored\n");
    write(fixture.file("selected.txt"), "working selected\n");
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto index = read(opened.snapshot.indexPath);
    const auto log = reflogLines(fixture.root);
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, true);
    const auto tree = view->findChild<TreeView *>("Unstaged");
    QVERIFY(tree);
    const auto rows = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, QString("selected.txt"),
        1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!rows.isEmpty());
    tree->selectionModel()->setCurrentIndex(rows.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const auto local = window->menuBar()->findChild<QMenu *>("LocalMenu");
    QVERIFY(local);
    local->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    const auto stashSelection = window->menuBar()->findChild<QAction *>("command.stashSelection");
    const auto renameAction = window->menuBar()->findChild<QAction *>("command.renameStash");
    QVERIFY(stashSelection && stashSelection->isEnabled());
    QVERIFY(renameAction && !renameAction->isEnabled());
    stashSelection->trigger();
    local->hide();
    auto selection = view->findChild<QDialog *>("StashSelectionDialog");
    QVERIFY(selection);
    selection->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("working selected\n"));
    const auto stash = fixture.repo->stashes().first();
    const auto references = view->navigationWidget()->findChild<ReferenceView *>();
    QVERIFY(references);
    const auto matches = references->model()->match(references->model()->index(0, 0), ReferenceView::StashIdRole,
        stash.id().toString(), 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    references->setCurrentIndex(matches.first());
    QTRY_COMPARE(view->selectedStash().id(), stash.id());
    local->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    QVERIFY(renameAction->isEnabled());
    QVERIFY(!stashSelection->isEnabled());
    renameAction->trigger();
    local->hide();
    const auto rename = view->findChild<QInputDialog *>("RenameStashDialog");
    QVERIFY(rename);
    rename->setTextValue("Must not rename");
    rename->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    view->selectReference(fixture.repo->head());
    view->selectFirstCommit();
    Test::refresh(view, true);
    view->promptToStashSelection({"selected.txt"});
    selection = view->findChild<QDialog *>("StashSelectionDialog");
    QVERIFY(selection);
    write(fixture.file("selected.txt"), "changed after dialog\n");
    selection->accept();
    QTRY_VERIFY_WITH_TIMEOUT(hasError(view, "changed"), 10000);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("changed after dialog\n"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void renameDialogKeepsOidAfterExternalPush() {
    Fixture fixture;
    fixture.stash("Original selected stash", "old working\n");
    const auto selected = fixture.repo->stashes().first();
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, false);
    view->promptToRenameStash(selected);
    const auto dialog = view->findChild<QInputDialog *>("RenameStashDialog");
    QVERIFY(dialog);
    const auto newest = fixture.stash("New external stash", "external stash\n");
    dialog->setTextValue("Renamed older selection");
    dialog->accept();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.repo->stashes().size() == 2 &&
        fixture.repo->stashes()[1].summary() == "Renamed older selection", 10000);
    QCOMPARE(fixture.repo->stashes()[0].id().toString().toLatin1(), newest);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestSelectiveStash)
#include "SelectiveStash.moc"
