// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/UndoIndexRecovery.h"
#include "git/UndoLastCommit.h"
#include "ui/UndoIndexRecoveryDialog.h"
#include <QComboBox>
#include <QFile>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTreeWidget>

class TestUndoIndexRecovery : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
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
  static void prepare(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Saved Index Test"});
    git(path, {"config", "user.email", "saved-index@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"});
    git(path, {"config", "core.autocrlf", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    write(QDir(path).filePath("a.txt"), "base\n");
    write(QDir(path).filePath("deleted.txt"), "keep working file after staged deletion\n");
    write(QDir(path).filePath("other.txt"), "original other\n");
    git(path, {"add", "."}); git(path, {"commit", "-m", "Base"});
  }
  static QString undoWithSavedIndex(const QString &path) {
    write(QDir(path).filePath("a.txt"), "last commit\n");
    git(path, {"add", "a.txt"}); git(path, {"commit", "-m", "To undo"});
    write(QDir(path).filePath("a.txt"), "saved-only staged content\n");
    write(QDir(path).filePath("saved-new.bin"), QByteArray("saved\0binary\r\n", 14));
    write(QDir(path).filePath("folder"), "saved file replacing future folder\n");
    git(path, {"add", "a.txt", "saved-new.bin", "folder"});
    git(path, {"rm", "--cached", "deleted.txt"});
    git(path, {"update-index", "--assume-unchanged", "a.txt"});
    git(path, {"update-index", "--skip-worktree", "a.txt"});
    write(QDir(path).filePath("a.txt"), "working bytes stay different\r\n");
    write(QDir(path).filePath("untracked.txt"), "untracked unchanged\n");
    const auto inspected = git::UndoLastCommit::inspect(path);
    if (!inspected.ok()) qFatal("Undo inspect: %s", qPrintable(inspected.error));
    const auto result = git::UndoLastCommit::apply(inspected.snapshot);
    if (!result.ok() || result.recoveryPath.isEmpty()) qFatal("Undo backup: %s", qPrintable(result.error));
    return result.recoveryPath;
  }
  static const git::UndoIndexRecoveryEntry *entry(const git::UndoIndexRecoverySnapshot &snapshot, const QString &path) {
    for (const auto &item : snapshot.entries) if (item.path == path) return &item;
    return nullptr;
  }
  static QMap<QString, QByteArray> working(const QString &path) {
    QMap<QString, QByteArray> bytes;
    for (const auto name : {"a.txt", "deleted.txt", "other.txt", "saved-new.bin", "untracked.txt", "folder"})
      if (QFileInfo(QDir(path).filePath(name)).isFile()) bytes[name] = read(QDir(path).filePath(name));
    return bytes;
  }
private slots:
  void restoresSelectedEntriesAndPreservesNewerOtherStaging_data() {
    QTest::addColumn<QString>("layout");
    QTest::newRow("ordinary index") << QString("ordinary");
    QTest::newRow("split index") << QString("split");
    QTest::newRow("linked worktree") << QString("linked");
  }
  void restoresSelectedEntriesAndPreservesNewerOtherStaging() {
    QFETCH(QString, layout);
    QTemporaryDir main, linked;
    prepare(main.path());
    QString path = main.path();
    if (layout == "linked") {
      git(main.path(), {"worktree", "add", "-b", "topic", linked.path(), "HEAD"});
      path = linked.path();
    }
    const auto mainIndex = read(main.filePath(".git/index"));
    const auto mainHead = git(main.path(), {"rev-parse", "HEAD"});
    const auto backup = undoWithSavedIndex(path);
    const auto backupBefore = read(backup);
    write(QDir(path).filePath("current-added.txt"), "current addition stays on disk\n");
    git(path, {"add", "current-added.txt"});
    if (layout == "split") git(path, {"update-index", "--split-index"});
    const auto listing = git::UndoIndexRecovery::list(path);
    QVERIFY2(listing.ok(), qPrintable(listing.error));
    QCOMPARE(listing.backups.size(), 1);
    QCOMPARE(listing.backups.first().path, backup);
    const auto inspected = git::UndoIndexRecovery::inspect(path, backup);
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    const auto &snapshot = inspected.snapshot;
    QVERIFY(entry(snapshot, "a.txt") && entry(snapshot, "deleted.txt") && entry(snapshot, "current-added.txt"));
    QVERIFY(!entry(snapshot, "deleted.txt")->savedExists);
    QVERIFY(entry(snapshot, "current-added.txt")->currentExists && !entry(snapshot, "current-added.txt")->savedExists);
    const auto indexBeforePreview = read(snapshot.indexPath);
    const auto preview = git::UndoIndexRecovery::preview(snapshot, "a.txt");
    QVERIFY2(preview.ok(), qPrintable(preview.error));
    QVERIFY(preview.preview.contains("+saved-only staged content"));
    QCOMPARE(read(snapshot.indexPath), indexBeforePreview);
    write(QDir(path).filePath("other.txt"), "newer unrelated staging\n");
    git(path, {"add", "other.txt"});
    git(path, {"update-index", "--assume-unchanged", "other.txt"});
    git(path, {"update-index", "--skip-worktree", "other.txt"});
    write(QDir(path).filePath("other.txt"), "newer unrelated working bytes\n");
    const auto otherBefore = git(path, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"});
    const auto refs = git(path, {"show-ref"}), head = git(path, {"rev-parse", "HEAD"});
    const auto bytes = working(path);
    const auto result = git::UndoIndexRecovery::restore(snapshot,
        {"a.txt", "deleted.txt", "saved-new.bin", "current-added.txt"});
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.changed);
    QCOMPARE(git(path, {"show", ":a.txt"}), QByteArray("saved-only staged content\n"));
    QCOMPARE(git(path, {"show", ":saved-new.bin"}), QByteArray("saved\0binary\r\n", 14));
    QVERIFY(git(path, {"ls-files", "--", "deleted.txt", "current-added.txt"}).isEmpty());
    QCOMPARE(read(QDir(path).filePath("current-added.txt")), QByteArray("current addition stays on disk\n"));
    QCOMPARE(git(path, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), otherBefore);
    QCOMPARE(git(path, {"ls-files", "-v", "--", "a.txt"}), QByteArray("s a.txt\n"));
    QCOMPARE(working(path), bytes);
    QCOMPARE(git(path, {"show-ref"}), refs);
    QCOMPARE(git(path, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(backup), backupBefore);
    QVERIFY(!QFileInfo::exists(snapshot.indexPath + ".lock"));
    if (layout == "linked") {
      QCOMPARE(read(main.filePath(".git/index")), mainIndex);
      QCOMPARE(git(main.path(), {"rev-parse", "HEAD"}), mainHead);
      QVERIFY(git::UndoIndexRecovery::list(main.path()).backups.isEmpty());
      QVERIFY(!git::UndoIndexRecovery::inspect(main.path(), backup).ok());
    }
  }
  void guardsChangedOrInvalidInputs_data() {
    QTest::addColumn<QString>("kind");
    for (const auto name : {"selected entry", "selected flags", "HEAD", "branch", "backup changed",
                            "backup missing", "lock", "pending", "path collision", "missing blob", "nested symbolic HEAD"})
      QTest::newRow(name) << QString::fromLatin1(name);
  }
  void guardsChangedOrInvalidInputs() {
    QFETCH(QString, kind);
    QTemporaryDir dir;
    prepare(dir.path());
    const auto backup = undoWithSavedIndex(dir.path());
    if (kind == "nested symbolic HEAD") {
      const auto branch = QString::fromUtf8(git(dir.path(), {"symbolic-ref", "HEAD"})).trimmed();
      git(dir.path(), {"symbolic-ref", "refs/heads/alias", branch});
      git(dir.path(), {"symbolic-ref", "HEAD", "refs/heads/alias"});
      const auto index = read(dir.filePath(".git/index"));
      const auto rejected = git::UndoIndexRecovery::inspect(dir.path(), backup);
      QVERIFY(!rejected.ok());
      QVERIFY(rejected.error.contains("direct branch"));
      QCOMPARE(read(dir.filePath(".git/index")), index);
      return;
    }
    const auto inspected = git::UndoIndexRecovery::inspect(dir.path(), backup);
    QVERIFY2(inspected.ok(), qPrintable(inspected.error));
    auto paths = QStringList{"a.txt"};
    if (kind == "selected entry") {
      write(dir.filePath("a.txt"), "new selected staging\n"); git(dir.path(), {"add", "a.txt"});
    }
    if (kind == "selected flags") git(dir.path(), {"update-index", "--skip-worktree", "a.txt"});
    if (kind == "HEAD") {
      const auto tree = git(dir.path(), {"rev-parse", "HEAD^{tree}"}).trimmed();
      const auto commit = git(dir.path(), {"commit-tree", QString::fromLatin1(tree), "-p", "HEAD", "-m", "External"}).trimmed();
      git(dir.path(), {"update-ref", "HEAD", QString::fromLatin1(commit)});
    }
    if (kind == "branch") git(dir.path(), {"checkout", "-b", "other"});
    if (kind == "backup changed") write(backup, "invalid index bytes\n");
    if (kind == "backup missing") QVERIFY(QFile::remove(backup));
    if (kind == "lock") write(inspected.snapshot.indexPath + ".lock", "foreign lock\n");
    if (kind == "pending") write(dir.filePath(".git/MERGE_HEAD"), git(dir.path(), {"rev-parse", "HEAD"}));
    if (kind == "path collision") {
      QVERIFY(QFile::remove(dir.filePath("folder")));
      QVERIFY(QDir().mkpath(dir.filePath("folder")));
      write(dir.filePath("folder/child"), "other staged descendant\n");
      git(dir.path(), {"add", "folder/child"});
      paths = {"folder"};
    }
    if (kind == "missing blob") {
      const auto saved = entry(inspected.snapshot, "a.txt")->savedId;
      QVERIFY(QFile::remove(dir.filePath(".git/objects/" + saved.left(2) + '/' + saved.mid(2))));
    }
    const auto index = read(inspected.snapshot.indexPath);
    const auto refs = git(dir.path(), {"show-ref"}), head = read(dir.filePath(".git/HEAD"));
    const auto bytes = working(dir.path());
    const auto result = git::UndoIndexRecovery::restore(inspected.snapshot, paths);
    QVERIFY(!result.ok()); QVERIFY(!result.changed);
    QCOMPARE(read(inspected.snapshot.indexPath), index);
    QCOMPARE(git(dir.path(), {"show-ref"}), refs);
    QCOMPARE(read(dir.filePath(".git/HEAD")), head);
    QCOMPARE(working(dir.path()), bytes);
    if (kind == "lock") QCOMPARE(read(inspected.snapshot.indexPath + ".lock"), QByteArray("foreign lock\n"));
    else QVERIFY(!QFileInfo::exists(inspected.snapshot.indexPath + ".lock"));
    if (kind == "backup changed") QVERIFY(!git::UndoIndexRecovery::inspect(dir.path(), backup).ok());
  }
  void uiCancelThenRestoreIsExplicitAndReadOnlyUntilAccepted() {
    QTemporaryDir dir;
    prepare(dir.path());
    const auto backup = undoWithSavedIndex(dir.path());
    const auto indexPath = QFileInfo(backup).dir().filePath("index");
    const auto index = read(indexPath), backupBytes = read(backup), refs = git(dir.path(), {"show-ref"});
    const auto bytes = working(dir.path());
    QPointer<UndoIndexRecoveryDialog> dialog = new UndoIndexRecoveryDialog(git::Repository::open(dir.path()));
    dialog->show();
    auto paths = dialog->findChild<QTreeWidget *>("UndoIndexPaths");
    auto restore = dialog->findChild<QPushButton *>("RestoreUndoIndexPaths");
    auto preview = dialog->findChild<QPlainTextEdit *>("UndoIndexPreview");
    QVERIFY(paths && restore && preview);
    QTRY_VERIFY_WITH_TIMEOUT(paths->isEnabled() && paths->topLevelItemCount() > 0, 15000);
    QVERIFY(!restore->isEnabled());
    QTreeWidgetItem *selected = nullptr;
    for (int i = 0; i < paths->topLevelItemCount(); ++i)
      if (paths->topLevelItem(i)->data(0, Qt::UserRole).toString() == "a.txt") selected = paths->topLevelItem(i);
    QVERIFY(selected);
    paths->setCurrentItem(selected);
    QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains("+saved-only staged content"), 15000);
    QCOMPARE(read(indexPath), index);
    selected->setCheckState(0, Qt::Checked);
    QVERIFY(restore->isEnabled());
    restore->click();
    auto confirm = dialog->findChild<QMessageBox *>("UndoIndexRecoveryConfirmation");
    QVERIFY(confirm);
    confirm->button(QMessageBox::Cancel)->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(restore->isEnabled());
    QCOMPARE(read(indexPath), index); QCOMPARE(read(backup), backupBytes);
    QCOMPARE(git(dir.path(), {"show-ref"}), refs); QCOMPARE(working(dir.path()), bytes);
    const auto screenshot = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshot.isEmpty()) {
      QVERIFY(QDir().mkpath(screenshot));
      QVERIFY(dialog->grab().save(QDir(screenshot).filePath("recover-saved-staging.png")));
    }
    QSignalSpy restored(dialog, &UndoIndexRecoveryDialog::stagingRestored);
    restore->click();
    confirm = dialog->findChild<QMessageBox *>("UndoIndexRecoveryConfirmation");
    QVERIFY(confirm);
    confirm->findChild<QPushButton *>("ConfirmUndoIndexRecovery")->click();
    QTRY_COMPARE_WITH_TIMEOUT(restored.size(), 1, 15000);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(dialog.isNull());
    QCOMPARE(git(dir.path(), {"show", ":a.txt"}), QByteArray("saved-only staged content\n"));
    QCOMPARE(read(backup), backupBytes); QCOMPARE(git(dir.path(), {"show-ref"}), refs);
    QCOMPARE(working(dir.path()), bytes);
    QVERIFY(!git(dir.path(), {"ls-files", "--", "deleted.txt"}).isEmpty());
  }
};
TEST_MAIN(TestUndoIndexRecovery)
#include "UndoIndexRecovery.moc"
