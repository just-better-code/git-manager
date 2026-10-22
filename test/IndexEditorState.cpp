// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/IndexEditorState.h"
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
