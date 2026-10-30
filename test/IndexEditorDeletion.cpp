// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/IndexEditorState.h"
#include "ui/IndexEditorDialog.h"
#include "editor/TextEditor.h"
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QTimer>

class TestIndexEditorDeletion : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("GIT_LITERAL_PATHSPECS", "1");
    process.setProcessEnvironment(environment);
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
  static QByteArray text(TextEditor *editor) { return editor->get_text_range(0, editor->textLength()); }
  static void replace(TextEditor *editor, const QByteArray &bytes) {
    editor->setTargetRange(0, editor->textLength());
    editor->replaceTarget(bytes.size(), bytes.constData());
  }
private slots:
  void failedSaveShowsOperationErrorAndKeepsDraft() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path(), path = QDir(root).filePath("file.txt");
    write(path, "original\n"); git(root, {"add", "file.txt"});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    const auto snapshot = git::IndexEditorState::load(root, "file.txt").snapshot;
    const auto index = read(snapshot.indexPath);
    IndexEditorDialog dialog(repo, "file.txt"); dialog.show();
    QTRY_VERIFY(dialog.findChild<QLabel *>("IndexEditorStatus")->text().startsWith("Ready."));
    auto editor = dialog.findChild<TextEditor *>("IndexEditorIndex"); QVERIFY(editor);
    replace(editor, "unsaved draft\n");
    write(snapshot.indexPath + ".lock", "other operation\n");
    dialog.findChild<QPushButton *>("SaveIndexDraft")->click();
    QTRY_VERIFY(dialog.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = dialog.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->isVisible());
    QVERIFY(error->text().contains("Save Index"));
    QCOMPARE(text(editor), QByteArray("unsaved draft\n"));
    QVERIFY(editor->modify());
    QCOMPARE(read(snapshot.indexPath), index);
    QCOMPARE(read(path), QByteArray("original\n"));
    QCOMPARE(read(snapshot.indexPath + ".lock"), QByteArray("other operation\n"));
    QVERIFY(QFile::remove(snapshot.indexPath + ".lock"));
    error->accept();
  }
  void removalPreservesWorkingAndOtherStaging_data() {
    QTest::addColumn<QString>("kind");
    for (const auto &kind : {"tracked", "split", "linked", "added", "unborn"})
      QTest::newRow(kind) << QString(kind);
  }
  void removalPreservesWorkingAndOtherStaging() {
    QFETCH(QString, kind);
    Test::ScratchRepository repo;
    auto root = repo->workdir().path();
    const QString name("odd [file]\tline\n.txt");
    QTemporaryDir linked;
    if (kind != "unborn") {
      write(QDir(root).filePath("other.txt"), "base other\n");
      if (kind != "added") write(QDir(root).filePath(name), "HEAD\r\nlast");
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Deletion base"});
      if (kind == "linked") {
        const auto target = linked.filePath("linked");
        git(root, {"worktree", "add", "-b", "linked-test", target});
        root = target;
      }
    }
    const auto path = QDir(root).filePath(name);
    write(path, "Index\r\nlast"); git(root, {"add", "--", name});
    git(root, {"update-index", "--chmod=+x", "--", name});
    const QByteArray working = QByteArray::fromHex("efbbbf") + "Working\r\nlast";
    write(path, working);
    if (kind == "split") git(root, {"update-index", "--split-index"});
    auto result = git::IndexEditorState::load(root, name);
    QVERIFY2(result.ok(), qPrintable(result.error));
    const auto head = result.snapshot.headKey;
    write(QDir(root).filePath("other.txt"), "new unrelated staging\n");
    git(root, {"add", "other.txt"});
    git(root, {"update-index", "--assume-unchanged", "--", "other.txt"});
    git(root, {"update-index", "--skip-worktree", "--", "other.txt"});
    const auto other = git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"});
    const auto otherBytes = read(QDir(root).filePath("other.txt"));
    result = git::IndexEditorState::removeIndex(result.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!result.snapshot.indexExists);
    QVERIFY(result.snapshot.index.isEmpty());
    QVERIFY(git(root, {"ls-files", "-z", "--", name}).isEmpty());
    QCOMPARE(read(path), working);
    QCOMPARE(git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), other);
    QCOMPARE(read(QDir(root).filePath("other.txt")), otherBytes);
    QCOMPARE(git::IndexEditorState::load(root, name).snapshot.headKey, head);
    if (kind == "added" || kind == "unborn")
      QCOMPARE(git(root, {"ls-files", "--others", "--exclude-standard", "-z", "--", name}), name.toUtf8() + '\0');
    else QVERIFY(git(root, {"diff", "--cached", "--name-status", "--", name}).startsWith("D\t"));
    // Recreating an empty entry is distinct from keeping the entry absent.
    result = git::IndexEditorState::saveIndex(result.snapshot, {});
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.snapshot.indexExists);
    QVERIFY(!git(root, {"ls-files", "-z", "--", name}).isEmpty());
    QCOMPARE(git(root, {"show", ":" + name}), QByteArray());
    QCOMPARE(read(path), working);
    QCOMPARE(git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), other);
  }
  void missingIndexAndStaleGuards() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path(), path = QDir(root).filePath("new.txt");
    write(path, "working only\n");
    auto result = git::IndexEditorState::load(root, "new.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!result.snapshot.indexExists);
    result = git::IndexEditorState::removeIndex(result.snapshot);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(git(root, {"ls-files", "-z"}).isEmpty());
    QCOMPARE(read(path), QByteArray("working only\n"));
    git(root, {"add", "new.txt"});
    result = git::IndexEditorState::load(root, "new.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    auto snapshot = result.snapshot;
    const auto before = read(snapshot.indexPath);
    write(snapshot.indexPath + ".lock", "other operation");
    QVERIFY(!git::IndexEditorState::removeIndex(snapshot).ok());
    QCOMPARE(read(snapshot.indexPath), before);
    QVERIFY(QFile::remove(snapshot.indexPath + ".lock"));
    write(path, "new staged bytes\n"); git(root, {"add", "new.txt"});
    const auto externallyStaged = read(snapshot.indexPath);
    QVERIFY(!git::IndexEditorState::removeIndex(snapshot).ok());
    QCOMPARE(read(snapshot.indexPath), externallyStaged);
    QCOMPARE(read(path), QByteArray("new staged bytes\n"));
    snapshot = git::IndexEditorState::load(root, "new.txt").snapshot;
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "External commit"});
    const auto afterCommit = read(snapshot.indexPath);
    QVERIFY(!git::IndexEditorState::removeIndex(snapshot).ok());
    QCOMPARE(read(snapshot.indexPath), afterCommit);
  }
  void indexPresenceParticipatesInNativeUndoRedo_data() {
    QTest::addColumn<QString>("kind");
    QTest::newRow("initially absent entry") << QString("absent");
    QTest::newRow("existing nonempty entry") << QString("nonempty");
    QTest::newRow("existing zero-byte entry") << QString("empty");
  }
  void indexPresenceParticipatesInNativeUndoRedo() {
    QFETCH(QString, kind);
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path(), path = QDir(root).filePath("file.txt");
    const auto initial = kind == "nonempty" ? QByteArray("original content\n") : QByteArray();
    write(path, initial);
    if (kind != "absent") {
      git(root, {"add", "file.txt"});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Presence baseline"});
    }
    const auto baseline = git::IndexEditorState::load(root, "file.txt");
    QVERIFY2(baseline.ok(), qPrintable(baseline.error));
    const bool indexFileExists = QFileInfo::exists(baseline.snapshot.indexPath);
    const auto indexBytes = indexFileExists ? read(baseline.snapshot.indexPath) : QByteArray();
    IndexEditorDialog dialog(repo, "file.txt"); dialog.show();
    auto status = dialog.findChild<QLabel *>("IndexEditorStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Ready."), 10000);
    auto editor = dialog.findChild<TextEditor *>("IndexEditorIndex");
    auto remove = dialog.findChild<QPushButton *>("DeleteIndexDraft");
    auto save = dialog.findChild<QPushButton *>("SaveIndexDraft");
    QVERIFY(editor && remove && save);
    QVERIFY(!save->isEnabled());
    if (kind == "absent") {
      QVERIFY(!remove->isEnabled());
      replace(editor, "typed draft\n");
      QVERIFY(remove->isEnabled() && save->isEnabled());
      editor->undo();
      QCOMPARE(text(editor), QByteArray());
      QVERIFY(!remove->isEnabled()); QVERIFY(!save->isEnabled());
      QVERIFY(!editor->modify());
      editor->redo();
      QCOMPARE(text(editor), QByteArray("typed draft\n"));
      QVERIFY(remove->isEnabled() && save->isEnabled());
      editor->undo();
    } else {
      remove->click();
      QVERIFY(text(editor).isEmpty()); QVERIFY(!remove->isEnabled()); QVERIFY(save->isEnabled());
      QVERIFY(editor->canUndo());
      editor->undo();
      QCOMPARE(text(editor), initial);
      QVERIFY(remove->isEnabled()); QVERIFY(!save->isEnabled());
      editor->redo();
      QVERIFY(text(editor).isEmpty()); QVERIFY(!remove->isEnabled()); QVERIFY(save->isEnabled());
      editor->undo();
    }
    QCOMPARE(text(editor), initial);
    QVERIFY(!save->isEnabled());
    QCOMPARE(QFileInfo::exists(baseline.snapshot.indexPath), indexFileExists);
    if (indexFileExists) QCOMPARE(read(baseline.snapshot.indexPath), indexBytes);
    QCOMPARE(read(path), initial);
    dialog.reject();
    QVERIFY(!dialog.isVisible());
    QVERIFY(!dialog.findChild<QMessageBox *>());
  }
  void dialogDeletionAndIndependentDrafts() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path(), path = QDir(root).filePath("file.txt");
    write(path, "HEAD\r\nlast"); git(root, {"add", "."});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Editor base"});
    write(path, "Working\r\nlast");
    IndexEditorDialog dialog(repo, "file.txt"); dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    const auto status = dialog.findChild<QLabel *>("IndexEditorStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Ready."), 10000);
    const auto index = dialog.findChild<TextEditor *>("IndexEditorIndex");
    const auto working = dialog.findChild<TextEditor *>("IndexEditorWorking");
    const auto remove = dialog.findChild<QPushButton *>("DeleteIndexDraft");
    const auto saveIndex = dialog.findChild<QPushButton *>("SaveIndexDraft");
    const auto saveWorking = dialog.findChild<QPushButton *>("SaveWorkingDraft");
    const auto indexPath = git::IndexEditorState::load(root, "file.txt").snapshot.indexPath;
    const auto originalIndex = read(indexPath);
    replace(working, "Independent Working draft\r\nlast");
    remove->click(); QVERIFY(saveIndex->isEnabled()); QVERIFY(!remove->isEnabled());
    QVERIFY(text(index).isEmpty()); QCOMPARE(read(indexPath), originalIndex);
    dialog.reject();
    auto cancel = dialog.findChild<QMessageBox *>(); QVERIFY(cancel); cancel->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(dialog.isVisible()); QVERIFY(saveIndex->isEnabled());
    saveIndex->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Index saved."), 10000);
    QVERIFY(git(root, {"ls-files", "--", "file.txt"}).isEmpty());
    QCOMPARE(read(path), QByteArray("Working\r\nlast"));
    QVERIFY(working->modify()); QVERIFY(saveWorking->isEnabled()); QVERIFY(!saveIndex->isEnabled());
    dialog.findChild<QPushButton *>("UseAllHead")->click();
    QCOMPARE(text(index), QByteArray("HEAD\r\nlast"));
    QVERIFY(saveIndex->isEnabled()); QVERIFY(remove->isEnabled());
    saveIndex->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Index saved."), 10000);
    QCOMPARE(git(root, {"show", ":file.txt"}), QByteArray("HEAD\r\nlast"));
    remove->click();
    dialog.findChild<QPushButton *>("UseAllWorking")->click();
    QCOMPARE(text(index), text(working)); QVERIFY(remove->isEnabled());
    remove->click(); replace(index, "typed recreation\n"); QVERIFY(remove->isEnabled());
    remove->click();
    // Reload cancellation retains deletion and both drafts without Git writes.
    const auto beforeReload = read(indexPath);
    QTimer::singleShot(0, &dialog, [&dialog] {
      auto question = dialog.findChild<QMessageBox *>();
      if (question) question->button(QMessageBox::Cancel)->click();
    });
    dialog.findChild<QPushButton *>("IndexEditorReload")->click();
    QVERIFY(!remove->isEnabled()); QCOMPARE(read(indexPath), beforeReload);
    QCOMPARE(text(working), QByteArray("Independent Working draft\r\nlast"));
    saveWorking->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Working Tree saved."), 10000);
    QVERIFY(!remove->isEnabled()); QVERIFY(saveIndex->isEnabled());
    QCOMPARE(read(path), QByteArray("Independent Working draft\r\nlast"));
    QTimer::singleShot(0, &dialog, [&dialog] {
      auto question = dialog.findChild<QMessageBox *>();
      if (question) question->button(QMessageBox::Discard)->click();
    });
    dialog.findChild<QPushButton *>("IndexEditorReload")->click();
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Ready."), 10000);
    QVERIFY(remove->isEnabled()); QVERIFY(!saveIndex->isEnabled());
    QCOMPARE(text(index), QByteArray("HEAD\r\nlast"));
    QCOMPARE(text(working), QByteArray("Independent Working draft\r\nlast"));
    remove->click();
    dialog.reject();
    dialog.findChild<QPushButton *>("DiscardIndexEditorDrafts")->click();
  }
};
TEST_MAIN(TestIndexEditorDeletion)
#include "IndexEditorDeletion.moc"
