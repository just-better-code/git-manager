// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/IndexEditorState.h"
#include "git/Patch.h"
#include "git/Config.h"
#include "git/Index.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/DiffView/DiffView.h"
#include "ui/DiffView/FileWidget.h"
#include "ui/DiffView/HunkWidget.h"
#include <QProcess>
#include <QFile>

class TestIndexEditorState : public QObject {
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
  static QString prepare(Test::ScratchRepository &repo, const QString &name = "file.txt") {
    const auto path = repo->workdir().path();
    write(QDir(path).filePath(name), "HEAD\r\nno newline");
    git(path, {"add", "--", name});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Initial file"});
    write(QDir(path).filePath(name), "Index\r\nno newline");
    git(path, {"add", "--", name});
    write(QDir(path).filePath(name), "Working\r\nno newline");
    return path;
  }
private slots:
  void selectedDeltaPreservesStagedOnlyBytesAndCleanWorking_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary index") << false;
    QTest::newRow("split index") << true;
  }
  void selectedDeltaPreservesStagedOnlyBytesAndCleanWorking() {
    QFETCH(bool, split);
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    const auto file = QDir(root).filePath("file.txt");
    const QByteArray head("old first\nanchor 1\nanchor 2\nanchor 3\nanchor 4\nanchor 5\nold last");
    const QByteArray staged("old first\nanchor 1\nanchor 2\nanchor 3\nanchor 4\nanchor 5\nstaged-only last");
    const QByteArray desired("new first\nanchor 1\nanchor 2\nanchor 3\nanchor 4\nanchor 5\nold last");
    auto rawWorking = desired;
    rawWorking.replace("\n", "\r\n");
    write(QDir(root).filePath(".gitattributes"), "*.txt text eol=crlf\n");
    write(file, head); write(QDir(root).filePath("other.txt"), "other base\n");
    git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    write(file, staged); git(root, {"add", "file.txt"}); write(file, rawWorking);
    if (split) git(root, {"update-index", "--split-index"});
    const auto loaded = git::IndexEditorState::load(root, "file.txt");
    QVERIFY2(loaded.ok(), qPrintable(loaded.error));
    write(QDir(root).filePath("other.txt"), "newer unrelated staged-only\n");
    git(root, {"add", "other.txt"}); write(QDir(root).filePath("other.txt"), "unrelated working\n");
    const auto saved = git::IndexEditorState::saveSelection(loaded.snapshot, head, desired, true);
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    auto expected = desired; expected.replace("old last", "staged-only last");
    QCOMPARE(git(root, {"show", ":file.txt"}), expected);
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("newer unrelated staged-only\n"));
    QCOMPARE(read(file), rawWorking);
    // Unstage uses the reviewed canonical Index and never rewrites or requires
    // an unchanged Working draft.
    write(file, "external working draft\r\n");
    const auto unstaged = git::IndexEditorState::saveSelection(saved.snapshot, desired, head, false);
    QVERIFY2(unstaged.ok(), qPrintable(unstaged.error));
    QCOMPARE(git(root, {"show", ":file.txt"}), staged);
    QCOMPARE(read(file), QByteArray("external working draft\r\n"));
  }
  void selectedDeltaRejectsNewerSelectedEntryAndRawWorking() {
    for (const bool externalIndex : {false, true}) {
      Test::ScratchRepository repo;
      const auto root = prepare(repo);
      const auto file = QDir(root).filePath("file.txt");
      write(file, "reviewed working\r\nno newline");
      const auto loaded = git::IndexEditorState::load(root, "file.txt");
      QVERIFY2(loaded.ok(), qPrintable(loaded.error));
      write(file, "new external version\r\nno newline");
      if (externalIndex) git(root, {"add", "file.txt"});
      const auto before = read(loaded.snapshot.indexPath);
      const auto result = git::IndexEditorState::saveSelection(loaded.snapshot, loaded.snapshot.index,
          loaded.snapshot.workingClean, true);
      QVERIFY(!result.ok());
      QCOMPARE(read(loaded.snapshot.indexPath), before);
      QCOMPARE(read(file), QByteArray("new external version\r\nno newline"));
    }
  }
  void unifiedHunkRefusesExternalSelectedStaging() {
    Test::ScratchRepository repo;
    const auto root = prepare(repo);
    repo->appConfig().setValue("autofetch.enable", false);
    const auto file = QDir(root).filePath("file.txt");
    write(file, "reviewed working\r\nno newline");
    QScopedPointer<MainWindow> window(new MainWindow(repo));
    auto view = window->currentView();
    auto diffView = view->findChild<DiffView *>(); QVERIFY(diffView);
    const auto status = repo->status(repo->index());
    const int patchIndex = status.indexOf("file.txt"); QVERIFY(patchIndex >= 0);
    const auto staged = repo->stagedDiff(repo->index());
    const int stagedIndex = staged.indexOf("file.txt");
    auto widget = new FileWidget(diffView, status, status.patch(patchIndex),
        stagedIndex < 0 ? git::Patch() : staged.patch(stagedIndex), {}, "file.txt", file, false, diffView);
    QVERIFY(!widget->hunks().isEmpty());
    write(file, "new external staged-only bytes\n"); git(root, {"add", "file.txt"});
    write(file, "unrelated newer working draft\n");
    const auto indexPath = repo->dir().filePath("index");
    const auto before = read(indexPath);
    auto hunk = widget->hunks().first();
    hunk->stageSelected(0, hunk->editor()->lineCount());
    QCOMPARE(read(indexPath), before);
    QCOMPARE(git(root, {"show", ":file.txt"}), QByteArray("new external staged-only bytes\n"));
    QCOMPARE(read(file), QByteArray("unrelated newer working draft\n"));
  }
  void blockStageAndUnstagePreserveIndependentChanges_data() {
    QTest::addColumn<QByteArray>("eol");
    QTest::addColumn<QByteArray>("bom");
    QTest::addColumn<QString>("kind");
    QTest::addColumn<bool>("split");
    QTest::newRow("replacement LF") << QByteArray("\n") << QByteArray() << QString("replace") << false;
    QTest::newRow("insertion BOM CRLF split-index") << QByteArray("\r\n") << QByteArray::fromHex("efbbbf") << QString("insert") << true;
    QTest::newRow("deletion CRLF") << QByteArray("\r\n") << QByteArray() << QString("delete") << false;
  }
  void blockStageAndUnstagePreserveIndependentChanges() {
    QFETCH(QByteArray, eol);
    QFETCH(QByteArray, bom);
    QFETCH(QString, kind);
    QFETCH(bool, split);
    Test::ScratchRepository repo;
    const auto path = repo->workdir().path();
    const QString name("odd [1]\tline\n.txt");
    const auto file = QDir(path).filePath(name);
    const auto bytes = [&](const QByteArray &first, const QByteArray &middle, const QByteArray &last) {
      return bom + first + eol + "anchor one" + eol + "anchor two" + eol + middle
          + "anchor three" + eol + "anchor four" + eol + last;
    };
    const QByteArray oldMiddle = "old B" + eol;
    const QByteArray changedMiddle = kind == "insert" ? "inserted" + eol + oldMiddle
        : kind == "delete" ? QByteArray() : "working B" + eol;
    const auto head = bytes("old A", oldMiddle, "old C");
    const auto staged = bytes("staged A", oldMiddle, "old C");
    const auto working = bytes("staged A", changedMiddle, "working C");
    write(QDir(path).filePath(".gitattributes"), "*.txt -text\n");
    write(file, head);
    git(path, {"add", "."});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Block staging base"});
    write(file, staged);
    git(path, {"add", "--", name});
    git(path, {"update-index", "--chmod=+x", "--", name});
    write(file, working);
    git(path, {"update-index", "--assume-unchanged", "--", name});
    git(path, {"update-index", "--skip-worktree", "--", name});
    if (split) git(path, {"update-index", "--split-index"});
    const auto originalIndexBytes = read(repo->dir().filePath("index"));
    auto result = git::IndexEditorState::load(path, name);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY2(result.snapshot.workingCleanError.isEmpty(), qPrintable(result.snapshot.workingCleanError));
    QCOMPARE(read(result.snapshot.indexPath), originalIndexBytes);
    QCOMPARE(result.snapshot.index, staged);
    QCOMPARE(result.snapshot.workingClean, working);
    QCOMPARE(git::IndexEditorState::blocks(result.snapshot.index, result.snapshot.workingClean).size(), 2);
    // A later change to another entry must survive the selected-file transaction.
    write(QDir(path).filePath("other.txt"), "newer independent staging\n");
    git(path, {"add", "other.txt"});
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":" + name}), bytes("staged A", changedMiddle, "old C"));
    QCOMPARE(read(file), working);
    QCOMPARE(git(path, {"show", ":other.txt"}), QByteArray("newer independent staging\n"));
    QVERIFY(git(path, {"ls-files", "--stage", "-v", "--", name}).startsWith("s 100755 "));
    // Unstage operates on HEAD/index even if the working file changed since preview.
    write(file, working + eol + "a newer external working edit");
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::UnstageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    const auto expected = bytes("old A", changedMiddle, "old C");
    QCOMPARE(git(path, {"show", ":" + name}), expected);
    QCOMPARE(read(file), working + eol + "a newer external working edit");
    QVERIFY(git(path, {"ls-files", "--stage", "-v", "--", name}).startsWith("s 100755 "));
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Commit selected block only"});
    QCOMPARE(git(path, {"show", "HEAD:" + name}), expected);
    QCOMPARE(git(path, {"show", "HEAD:other.txt"}), QByteArray("newer independent staging\n"));
    QCOMPARE(read(file), working + eol + "a newer external working edit");
  }
  void blockStagingHandlesEofAnnotationsAndEntryLifecycle() {
    Test::ScratchRepository repo;
    const auto path = repo->workdir().path();
    const auto file = QDir(path).filePath("new.txt");
    const QByteArray raw("new file without final newline");
    write(file, raw);
    auto result = git::IndexEditorState::load(path, "new.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":new.txt"}), raw);
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::UnstageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!result.snapshot.indexExists);
    QVERIFY(result.snapshot.indexRecord.isEmpty());
    QVERIFY(git(path, {"ls-files", "--stage", "--", "new.txt"}).isEmpty());
    QCOMPARE(read(file), raw);
    git(path, {"add", "new.txt"});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Existing file"});
    write(file, "replacement with final newline\n");
    result = git::IndexEditorState::load(path, "new.txt");
    QVERIFY(result.ok());
    const auto changes = git::IndexEditorState::blocks(result.snapshot.index, result.snapshot.workingClean);
    QCOMPARE(changes.size(), 1);
    QCOMPARE(changes.first().indexCount, 1);
    QCOMPARE(changes.first().sourceCount, 1);
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":new.txt"}), QByteArray("replacement with final newline\n"));
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::UnstageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":new.txt"}), raw);
    QCOMPARE(read(file), QByteArray("replacement with final newline\n"));
    QVERIFY(QFile::remove(file));
    result = git::IndexEditorState::load(path, "new.txt");
    QVERIFY(result.ok());
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!result.snapshot.indexExists);
    QVERIFY(git(path, {"ls-files", "--stage", "--", "new.txt"}).isEmpty());
    QVERIFY(!QFile::exists(file));
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::UnstageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":new.txt"}), raw);
    QVERIFY(!QFile::exists(file));
  }
  void blockStagingGuardsRawWorkingHeadIndexAndLock() {
    Test::ScratchRepository repo;
    const auto path = prepare(repo);
    auto opened = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(opened.ok());
    const auto initialIndex = read(opened.snapshot.indexPath);
    const auto lock = opened.snapshot.indexPath + ".lock";
    write(lock, "owned by another process");
    QVERIFY(!git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0).ok());
    QCOMPARE(read(lock), QByteArray("owned by another process"));
    QCOMPARE(read(opened.snapshot.indexPath), initialIndex);
    QVERIFY(QFile::remove(lock));
    write(QDir(path).filePath("file.txt"), "new external bytes");
    auto result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("working file changed"));
    QCOMPARE(read(opened.snapshot.indexPath), initialIndex);
    git(path, {"add", "file.txt"});
    const auto externalIndex = read(opened.snapshot.indexPath);
    result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("index entry changed"));
    QCOMPARE(read(opened.snapshot.indexPath), externalIndex);
    write(QDir(path).filePath("file.txt"), "next working snapshot");
    opened = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(opened.ok());
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "External HEAD change"});
    result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("HEAD changed"));
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("next working snapshot"));
    write(QDir(path).filePath("file.txt"), QByteArray("binary\0bytes", 12));
    opened = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(opened.ok());
    result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("text files"));
    write(QDir(path).filePath("file.txt"), "ASCII content in a binary-marked file\n");
    write(QDir(path).filePath(".gitattributes"), "file.txt -diff\n");
    opened = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(opened.ok());
    const auto binaryIndex = read(opened.snapshot.indexPath);
    result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("binary"));
    QCOMPARE(read(opened.snapshot.indexPath), binaryIndex);
    write(QDir(path).filePath(".gitattributes"), "file.txt diff=custom-binary\n");
    git(path, {"config", "diff.custom-binary.binary", "true"});
    result = git::IndexEditorState::applyBlock(opened.snapshot, git::IndexEditorState::UnstageBlock, 0);
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("binary"));
    QCOMPARE(read(opened.snapshot.indexPath), binaryIndex);
  }
  void blockStagingCleansCrlfAndRejectsChangedFilters() {
    Test::ScratchRepository repo;
    const auto path = repo->workdir().path();
    const auto file = QDir(path).filePath("file.txt");
    const auto attrs = QDir(path).filePath(".gitattributes");
    const QByteArray bom = QByteArray::fromHex("efbbbf");
    write(attrs, "*.txt text eol=crlf\n");
    write(file, bom + "old A\r\nanchor\r\nold B");
    git(path, {"add", "."});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "CRLF filter base"});
    const auto before = git(path, {"show", ":file.txt"});
    const auto raw = bom + "new A\r\nanchor\r\nnew B";
    write(file, raw);
    auto result = git::IndexEditorState::load(path, "file.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.snapshot.workingClean, bom + "new A\nanchor\nnew B");
    write(attrs, "*.txt -text\n");
    auto rejected = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY(!rejected.ok());
    QVERIFY(rejected.error.contains("clean filters changed"));
    QCOMPARE(git(path, {"show", ":file.txt"}), before);
    write(attrs, "*.txt text eol=crlf\n");
    result = git::IndexEditorState::applyBlock(result.snapshot, git::IndexEditorState::StageBlock, 0);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":file.txt"}), bom + "new A\nanchor\nold B");
    QCOMPARE(read(file), raw);
  }
  void independentIndexAndWorkingSavesCommitExactBytes() {
    Test::ScratchRepository repo;
    const auto path = prepare(repo);
    auto result = git::IndexEditorState::load(path, "file.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.snapshot.head, QByteArray("HEAD\r\nno newline"));
    QCOMPARE(result.snapshot.index, QByteArray("Index\r\nno newline"));
    QCOMPARE(result.snapshot.working, QByteArray("Working\r\nno newline"));
    const QByteArray draft("Index-only draft\r\nnot in worktree");
    result = git::IndexEditorState::saveIndex(result.snapshot, draft);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":file.txt"}), draft);
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("Working\r\nno newline"));
    QCOMPARE(result.snapshot.working, QByteArray("Working\r\nno newline"));
    result = git::IndexEditorState::saveWorking(result.snapshot, "Working-only draft\n");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":file.txt"}), draft);
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Index editor commit"});
    QCOMPARE(git(path, {"show", "HEAD:file.txt"}), draft);
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("Working-only draft\n"));
    QVERIFY(!git(path, {"diff", "--", "file.txt"}).isEmpty());
  }
  void indexTransactionPreservesOtherEntriesModeAndFlags_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary index") << false;
    QTest::newRow("split index") << true;
  }
  void indexTransactionPreservesOtherEntriesModeAndFlags() {
    QFETCH(bool, split);
    Test::ScratchRepository repo;
    const auto path = prepare(repo);
    write(QDir(path).filePath("other.txt"), "other staged\n");
    git(path, {"add", "other.txt"});
    git(path, {"update-index", "--chmod=+x", "file.txt"});
    git(path, {"update-index", "--assume-unchanged", "file.txt"});
    git(path, {"update-index", "--skip-worktree", "file.txt"});
    if (split) git(path, {"update-index", "--split-index"});
    auto result = git::IndexEditorState::load(path, "file.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    // Stage another file after the snapshot. Saving must preserve that newer
    // entry rather than replacing the entire old index image.
    write(QDir(path).filePath("other.txt"), "newer other staging\n");
    git(path, {"add", "other.txt"});
    result = git::IndexEditorState::saveIndex(result.snapshot, "selected draft\n");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":other.txt"}), QByteArray("newer other staging\n"));
    QCOMPARE(git(path, {"show", ":file.txt"}), QByteArray("selected draft\n"));
    const auto flags = git(path, {"ls-files", "--stage", "-v", "--", "file.txt"});
    QVERIFY(flags.startsWith("s 100755 "));
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("Working\r\nno newline"));
  }
  void staleStateAndExistingLockRejectWithoutChangingData() {
    Test::ScratchRepository repo;
    const auto path = prepare(repo);
    const auto opened = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(opened.ok());
    const auto lockPath = opened.snapshot.indexPath + ".lock";
    write(lockPath, "owned elsewhere");
    auto result = git::IndexEditorState::saveIndex(opened.snapshot, "draft");
    QVERIFY(!result.ok());
    QCOMPARE(read(lockPath), QByteArray("owned elsewhere"));
    QVERIFY(QFile::remove(lockPath));
    write(QDir(path).filePath("file.txt"), "external working edit");
    result = git::IndexEditorState::saveWorking(opened.snapshot, "draft");
    QVERIFY(!result.ok());
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("external working edit"));
    git(path, {"add", "file.txt"});
    result = git::IndexEditorState::saveIndex(opened.snapshot, "draft");
    QVERIFY(!result.ok());
    QCOMPARE(git(path, {"show", ":file.txt"}), QByteArray("external working edit"));
    auto fresh = git::IndexEditorState::load(path, "file.txt");
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "External commit"});
    result = git::IndexEditorState::saveIndex(fresh.snapshot, "draft");
    QVERIFY(!result.ok());
    QVERIFY(result.error.contains("HEAD changed"));
  }
  void oddPathsAndLinkedWorktree() {
    Test::ScratchRepository repo;
    const QString name("odd [1]\tline\n.txt");
    const auto primary = prepare(repo, name);
    const auto primaryIndex = read(repo->dir().filePath("index"));
    QTemporaryDir other;
    const auto path = other.filePath("linked tree");
    git(primary, {"worktree", "add", "-b", "linked-editor", path});
    auto result = git::IndexEditorState::load(path, name);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.snapshot.indexPath.contains("worktrees"));
    result = git::IndexEditorState::saveIndex(result.snapshot, "linked draft");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":" + name}), QByteArray("linked draft"));
    QCOMPARE(read(repo->dir().filePath("index")), primaryIndex);
    QCOMPARE(read(QDir(primary).filePath(name)), QByteArray("Working\r\nno newline"));
  }
  void unbornAndUntracked() {
    Test::ScratchRepository repo;
    const auto path = repo->workdir().path();
    write(QDir(path).filePath("new.txt"), "untracked\n");
    auto result = git::IndexEditorState::load(path, "new.txt");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(!result.snapshot.headExists);
    QVERIFY(!result.snapshot.indexExists);
    result = git::IndexEditorState::saveIndex(result.snapshot, "staged draft\n");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(path, {"show", ":new.txt"}), QByteArray("staged draft\n"));
    QCOMPARE(read(QDir(path).filePath("new.txt")), QByteArray("untracked\n"));
  }
  void blockAndLineTransferKeepsRemainingDraft() {
    const QByteArray index("one\r\nold two\r\nold three\r\nfour\r\nend");
    const QByteArray source("one\r\nnew two\r\nnew three\r\nfour\r\nadded\r\nend");
    const auto blocks = git::IndexEditorState::blocks(index, source);
    QCOMPARE(blocks.size(), 2);
    QCOMPARE(git::IndexEditorState::takeBlock(index, source, blocks.first()),
             QByteArray("one\r\nnew two\r\nnew three\r\nfour\r\nend"));
    QCOMPARE(git::IndexEditorState::takeLines(index, source, 2, 1),
             QByteArray("one\r\nold two\r\nnew three\r\nfour\r\nend"));
    QCOMPARE(git::IndexEditorState::takeLines(index, source, 1, 4), source);
    const auto deleted = git::IndexEditorState::blocks(source, index);
    QCOMPARE(git::IndexEditorState::takeBlock(source, index, deleted.last()),
             QByteArray("one\r\nnew two\r\nnew three\r\nfour\r\nend"));
  }
  void workingTransferCleansCrlfBeforeStaging() {
    Test::ScratchRepository repo;
    const auto path = prepare(repo);
    write(QDir(path).filePath(".gitattributes"), "*.txt text eol=crlf\n");
    QByteArray cleaned;
    QString error;
    QVERIFY2(git::IndexEditorState::cleanWorking(path, "file.txt", "working\r\nlast", cleaned, error), qPrintable(error));
    QCOMPARE(cleaned, QByteArray("working\nlast"));
    const auto snapshot = git::IndexEditorState::load(path, "file.txt");
    QVERIFY(snapshot.ok());
    const auto saved = git::IndexEditorState::saveIndex(snapshot.snapshot, cleaned);
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QCOMPARE(git(path, {"show", ":file.txt"}), cleaned);
    QCOMPARE(read(QDir(path).filePath("file.txt")), QByteArray("Working\r\nno newline"));
  }
};
TEST_MAIN(TestIndexEditorState)
#include "IndexEditorState.moc"
