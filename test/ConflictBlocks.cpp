// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/ConflictSolverState.h"
#include "git/NativeReplay.h"
#include "git/HistoricalChanges.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QProcess>

class TestConflictBlocks : public QObject {
  Q_OBJECT
  static QVector<git::ConflictBlock> parse(const QByteArray &bytes) {
    return git::ConflictSolverState::conflictBlocks(bytes);
  }
  static QByteArray command(const QString &root, const QStringList &args, bool failure = false) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || (!failure && process.exitCode()))
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static void write(const QString &root, const QByteArray &bytes) {
    QFile file(QDir(root).filePath("conflict.txt"));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
private slots:
  void nativeNoCommitReplayUsesOwnedSourceLabels_data() {
    QTest::addColumn<bool>("batch"); QTest::newRow("single-without-head-marker") << false; QTest::newRow("batch-sequencer") << true;
  }
  void nativeNoCommitReplayUsesOwnedSourceLabels() {
    QFETCH(bool, batch);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    command(root, {"config", "commit.gpgsign", "false"});
    auto commit = [&](const QString &message) { command(root, {"add", "."}); command(root, {"commit", "-m", message}); return QString::fromLatin1(command(root, {"rev-parse", "HEAD"}).trimmed()); };
    write(root, "base\n"); const auto base = commit("base");
    command(root, {"checkout", "-b", "incoming-source"}); write(root, "incoming bytes\n"); const auto incoming = commit("Incoming replay identity");
    QString later;
    if (batch) {
      QFile another(QDir(root).filePath("later.txt")); QVERIFY(another.open(QIODevice::WriteOnly)); another.write("later\n"); another.close(); later = commit("later replay step");
    }
    command(root, {"checkout", "-b", "target-source", base}); write(root, "target bytes\n"); const auto target = commit("Current target identity");
    auto ids = QStringList{incoming}; if (batch) ids << later;
    const auto review = git::NativeReplay::inspect(root, false, ids);
    const auto result = git::NativeReplay::start(review, ids, 0, true); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts);
    if (batch) {
      // The active source may be a singleton middle segment rather than the
      // final source in the complete reviewed batch.
      QFile owner(QDir(result.state.gitdir).filePath("git-manager-native-replay.json"));
      QVERIFY(owner.open(QIODevice::ReadOnly)); auto object = QJsonDocument::fromJson(owner.readAll()).object(); owner.close();
      object["segmented"] = true; object["segment"] = QJsonArray{incoming}; object["remaining"] = QJsonArray{later};
      object["segmentHead"] = target; object["segmentPhase"] = "paused";
      object["noCommitConflict"] = true; object["noCommitSingleSource"] = incoming;
      QVERIFY(owner.open(QIODevice::WriteOnly | QIODevice::Truncate)); owner.write(QJsonDocument(object).toJson()); owner.close();
    }
    const auto headMarker = QDir(result.state.gitdir).filePath("CHERRY_PICK_HEAD");
    if (QFileInfo::exists(headMarker)) QVERIFY(QFile::remove(headMarker));
    git::ConflictSolverSnapshot snapshot; QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QVERIFY(snapshot.oursLabel.contains("target-source")); QVERIFY(snapshot.oursLabel.contains(target.left(7)));
    QFile message(QDir(result.state.gitdir).filePath("MERGE_MSG")); const auto mergeMessage = message.open(QIODevice::ReadOnly) ? message.readAll() : QByteArray();
    const auto diagnostic = QString("Incoming label: %1\nWorking:\n%2\nMERGE_MSG:\n%3").arg(snapshot.theirsLabel, QString::fromUtf8(snapshot.working.bytes), QString::fromUtf8(mergeMessage));
    QVERIFY2(snapshot.theirsLabel.contains(incoming.left(7)), qPrintable(diagnostic)); QVERIFY(snapshot.theirsLabel.contains("Incoming replay identity"));
    QVERIFY(snapshot.operationLabel.startsWith("Cherry-pick"));
    // A stale record must not give an unrelated conflict the queued source.
    const auto marker = QDir(result.state.gitdir).filePath("CHERRY_PICK_HEAD");
    if (QFileInfo::exists(marker)) QVERIFY(QFile::remove(marker));
    QFile owner(QDir(result.state.gitdir).filePath("git-manager-native-replay.json")); QVERIFY(owner.open(QIODevice::ReadOnly)); auto object = QJsonDocument::fromJson(owner.readAll()).object(); owner.close();
    object["head"] = base; QVERIFY(owner.open(QIODevice::WriteOnly | QIODevice::Truncate)); owner.write(QJsonDocument(object).toJson()); owner.close();
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QCOMPARE(snapshot.operationLabel, QString("Conflict resolution")); QCOMPARE(snapshot.theirsLabel, QString("Incoming version"));
  }
  void historicalChangesUsesVerifiedSourceAndBaseLabels() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    command(root, {"config", "commit.gpgsign", "false"});
    auto commit = [&](const QString &message) { command(root, {"add", "."}); command(root, {"commit", "-m", message}); return QString::fromLatin1(command(root, {"rev-parse", "HEAD"}).trimmed()); };
    write(root, "base\n"); const auto base = commit("Selected historical base");
    command(root, {"checkout", "-b", "historical-source"}); write(root, "incoming\n"); const auto source = commit("Historical source identity");
    command(root, {"checkout", "-b", "historical-target", base}); write(root, "target\n"); commit("Current target identity");
    const auto review = git::HistoricalChanges::inspect(root, source, {"conflict.txt"});
    QVERIFY2(review.ok(), qPrintable(review.error));
    const auto applied = git::HistoricalChanges::apply(review);
    QVERIFY2(applied.ok(), qPrintable(applied.error));
    QVERIFY(!command(root, {"ls-files", "--unmerged"}).isEmpty());
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QCOMPARE(snapshot.operationLabel, QString("Apply Historical Changes"));
    QVERIFY(snapshot.oursLabel.contains("historical-target"));
    QVERIFY(snapshot.theirsLabel.contains(source.left(7)));
    QVERIFY(snapshot.theirsLabel.contains("Historical source identity"));
    QVERIFY(snapshot.baseLabel.contains(base.left(7)));
    QFile marker(QDir(review.gitdir).filePath("git-manager-historical-changes.json"));
    QVERIFY(marker.open(QIODevice::ReadOnly)); auto object = QJsonDocument::fromJson(marker.readAll()).object(); marker.close();
    object["targetHead"] = base;
    QVERIFY(marker.open(QIODevice::WriteOnly | QIODevice::Truncate)); marker.write(QJsonDocument(object).toJson()); marker.close();
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QCOMPARE(snapshot.operationLabel, QString("Conflict resolution"));
  }
  void mixedChoicesPreserveCleanContextAndExactBytes() {
    const auto bom = QByteArray::fromHex("efbbbf");
    QByteArray draft = bom + "manual before\r\n<<<<<<< current\r\nours\r\n=======\r\ntheirs\r\n>>>>>>> incoming\r\n"
                            "manual between\r\n<<<<<<< current\r\n||||||| ancestor\r\nbase\r\n=======\r\nincoming\r\n>>>>>>> other\r\nmanual tail";
    auto blocks = parse(draft);
    QCOMPARE(blocks.size(), 2);
    QCOMPARE(blocks[0].ours, QByteArray("ours\r\n"));
    QCOMPARE(blocks[0].theirs, QByteArray("theirs\r\n"));
    QVERIFY(!blocks[0].hasBase);
    QVERIFY(blocks[1].hasBase);
    QVERIFY(blocks[1].ours.isEmpty());
    QCOMPARE(blocks[1].base, QByteArray("base\r\n"));
    draft.replace(blocks[0].start, blocks[0].length, blocks[0].theirs);
    // Reparse after every decision, preserving previously resolved and manual bytes.
    blocks = parse(draft);
    QCOMPARE(blocks.size(), 1);
    draft.replace(blocks[0].start, blocks[0].length, blocks[0].ours);
    QCOMPARE(draft, bom + "manual before\r\ntheirs\r\nmanual between\r\nmanual tail");
    QVERIFY(parse(draft).isEmpty());
  }
  void customWidthDiff3AndMarkerAtEof() {
    const auto bom = QByteArray::fromHex("efbbbf");
    const QByteArray draft = bom + "<<<<<<<<<<< ours\nleft\n||||||||||| base\noriginal\n===========\nright\n>>>>>>>>>>> theirs";
    const auto blocks = parse(draft);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks[0].start, 3);
    QCOMPARE(blocks[0].length, int(draft.size()) - 3);
    QCOMPARE(blocks[0].ours, QByteArray("left\n"));
    QCOMPARE(blocks[0].base, QByteArray("original\n"));
    QCOMPARE(blocks[0].theirs, QByteArray("right\n"));
    auto result = draft;
    result.replace(blocks[0].start, blocks[0].length, blocks[0].base);
    QCOMPARE(result, bom + "original\n");
  }
  void zdiff3PreservesSharedContext() {
    QByteArray draft = "common prefix\n<<<<<<< target\nleft\n||||||| original\nbase\n=======\nright\n>>>>>>> replay\ncommon suffix\n";
    const auto blocks = parse(draft);
    QCOMPARE(blocks.size(), 1);
    draft.replace(blocks[0].start, blocks[0].length, blocks[0].ours + blocks[0].theirs);
    QCOMPARE(draft, QByteArray("common prefix\nleft\nright\ncommon suffix\n"));
  }
  void customShortMarkerWidths_data() {
    QTest::addColumn<int>("width");
    QTest::newRow("one") << 1;
    QTest::newRow("three") << 3;
    QTest::newRow("seven") << 7;
    QTest::newRow("thirty-two") << 32;
  }
  void customShortMarkerWidths() {
    QFETCH(int, width);
    const auto draft = QByteArray(width, '<') + " current\nours\n" + QByteArray(width, '|') + " base\nbase\n" +
                       QByteArray(width, '=') + "\ntheirs\n" + QByteArray(width, '>') + " incoming\n";
    const auto blocks = git::ConflictSolverState::conflictBlocks(draft, width);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks[0].length, int(draft.size()));
    QCOMPARE(blocks[0].ours, QByteArray("ours\n"));
    QCOMPARE(blocks[0].base, QByteArray("base\n"));
    QCOMPARE(blocks[0].theirs, QByteArray("theirs\n"));
  }
  void exactWidthAndMalformedSaveGate() {
    const QByteArray ordinary = "< note\n=\n> note\n=======\n";
    QVERIFY(parse(ordinary).isEmpty());
    QVERIFY(!git::ConflictSolverState::hasConflictMarkers(ordinary, 7));
    const QByteArray malformed = "<<<<<<< current\nleft\n========\nright\n>>>>>>> incoming\n";
    QVERIFY(parse(malformed).isEmpty());
    QVERIFY(git::ConflictSolverState::hasConflictMarkers(malformed, 7));
    QVERIFY(git::ConflictSolverState::hasConflictMarkers("<<<<<<<broken\n", 7));
    const QByteArray otherWidth = "<<<<<<<<<<< ours\na\n===========\nb\n>>>>>>>>>>> theirs\n";
    QVERIFY(git::ConflictSolverState::conflictBlocks(otherWidth, 7).isEmpty());
    QVERIFY(git::ConflictSolverState::hasConflictMarkers(otherWidth, 7));
  }
  void finalSourceEofRequiresAnExactSuffix() {
    git::ConflictSolverSnapshot snapshot;
    snapshot.ours = {"original context\nleft", "100644", true};
    snapshot.base = {"original context\nbase", "100644", true};
    snapshot.theirs = {"original context\nright\n", "100644", true};
    const QByteArray draft = "edited context\n<<<<<<< ours\nleft\n||||||| base\nbase\n=======\nright\n>>>>>>> theirs\n";
    auto blocks = git::ConflictSolverState::conflictBlocks(draft, snapshot);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks[0].ours, QByteArray("left"));
    QCOMPARE(blocks[0].base, QByteArray("base"));
    QCOMPARE(blocks[0].theirs, QByteArray("right\n"));
    auto edited = draft;
    edited.replace("\nleft\n", "\nmanual\n");
    blocks = git::ConflictSolverState::conflictBlocks(edited, snapshot);
    QCOMPARE(blocks[0].ours, QByteArray("manual\n"));
    blocks = git::ConflictSolverState::conflictBlocks(draft + "clean tail", snapshot);
    QCOMPARE(blocks[0].ours, QByteArray("left\n"));
    snapshot.ours.bytes = "original context\r\nleft";
    auto crlf = draft;
    crlf.replace("\n", "\r\n");
    blocks = git::ConflictSolverState::conflictBlocks(crlf, snapshot);
    QCOMPARE(blocks[0].ours, QByteArray("left"));
    // A real source CR before Git's added LF remains a source byte.
    snapshot.ours.bytes = "original context\nleft\r";
    blocks = git::ConflictSolverState::conflictBlocks(crlf, snapshot);
    QCOMPARE(blocks[0].ours, QByteArray("left\r"));
  }
  void conservativeMarkers_data() {
    QTest::addColumn<QByteArray>("draft");
    QTest::newRow("plain") << QByteArray("manually resolved\n=======\n");
    QTest::newRow("unterminated") << QByteArray("<<<<<<< ours\nleft\n=======\nright\n");
    QTest::newRow("different-width") << QByteArray("<<<<<<< ours\nleft\n========\nright\n>>>>>>> theirs\n");
    QTest::newRow("different-close-width") << QByteArray("<<<<<<< ours\nleft\n=======\nright\n>>>>>>>> theirs\n");
    QTest::newRow("nested") << QByteArray("<<<<<<< outer\n<<<<<<< inner\na\n=======\nb\n>>>>>>> inner\n=======\nc\n>>>>>>> outer\n");
    QTest::newRow("duplicate-separator") << QByteArray("<<<<<<< ours\na\n=======\nb\n=======\nc\n>>>>>>> theirs\n");
    QTest::newRow("base-after-separator") << QByteArray("<<<<<<< ours\na\n=======\nb\n||||||| late\nc\n>>>>>>> theirs\n");
    QTest::newRow("binary") << (QByteArray(1, '\0') + "<<<<<<< ours\na\n=======\nb\n>>>>>>> theirs\n");
    QTest::newRow("short-mismatch") << QByteArray("<<<< ours\na\n===\nb\n>>>> theirs\n");
  }
  void conservativeMarkers() { QFETCH(QByteArray, draft); QVERIFY(parse(draft).isEmpty()); }
  void falseSeparatorStaysSourceAndInvalidBlockDoesNotHideLaterBlock() {
    const QByteArray draft = "<<<<<<< invalid\na\n=======\nb\n========\nc\n>>>>>>> end\n"
                             "<<<<<<< valid\n======= example\n=======\nright\n>>>>>>> end\n";
    const auto blocks = parse(draft);
    QCOMPARE(blocks.size(), 1);
    QCOMPARE(blocks[0].ours, QByteArray("======= example\n"));
    QCOMPARE(blocks[0].theirs, QByteArray("right\n"));
  }
  void operationLabelsFollowActualRebaseSides() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    QFile attributes(QDir(root).filePath(".gitattributes"));
    QVERIFY(attributes.open(QIODevice::WriteOnly));
    QVERIFY(attributes.write("conflict.txt conflict-marker-size=3\n") > 0);
    attributes.close();
    write(root, "base\n"); command(root, {"add", "."});
    command(root, {"-c", "commit.gpgsign=false", "commit", "-m", "base"});
    const auto initial = QString::fromUtf8(command(root, {"symbolic-ref", "--short", "HEAD"}).trimmed());
    command(root, {"checkout", "-b", "incoming-topic"});
    write(root, "incoming\n"); command(root, {"add", "."});
    command(root, {"-c", "commit.gpgsign=false", "commit", "-m", "replayed change"});
    command(root, {"checkout", initial});
    write(root, "target\n"); command(root, {"add", "."});
    command(root, {"-c", "commit.gpgsign=false", "commit", "-m", "target change"});
    command(root, {"merge", "incoming-topic"}, true);
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QCOMPARE(snapshot.markerSize, 3);
    QCOMPARE(git::ConflictSolverState::conflictBlocks(snapshot.working.bytes, snapshot.markerSize).size(), 1);
    QCOMPARE(snapshot.operationLabel, QString("Merge"));
    QVERIFY(snapshot.oursLabel.contains(initial));
    QVERIFY(snapshot.oursLabel.contains("target change"));
    QVERIFY(snapshot.theirsLabel.contains("incoming-topic"));
    QVERIFY(snapshot.theirsLabel.contains("replayed change"));
    command(root, {"merge", "--abort"});
    command(root, {"checkout", "incoming-topic"});
    command(root, {"rebase", initial}, true);
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    QCOMPARE(snapshot.operationLabel, QString("Rebase"));
    QVERIFY(snapshot.oursLabel.contains("target change"));
    QVERIFY(snapshot.theirsLabel.contains("replayed change"));
    QCOMPARE(snapshot.ours.bytes, QByteArray("target\n"));
    QCOMPARE(snapshot.theirs.bytes, QByteArray("incoming\n"));
  }
};
TEST_MAIN(TestConflictBlocks)
#include "ConflictBlocks.moc"
