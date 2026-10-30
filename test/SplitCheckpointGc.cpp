// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/InteractiveRebase.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

class TestSplitCheckpointGc : public QObject {
  Q_OBJECT
  using Workflow = git::InteractiveRebase;
  struct Fixture {
    QString root, gitdir, original, target, anchor;
    git::InteractiveRebaseState state;
  };
  static QByteArray git(const QString &root, const QStringList &args, int *code = nullptr) {
    QProcess process; process.start("git", QStringList{"-C", root} + args); process.closeWriteChannel();
    if (!process.waitForFinished(30000)) qFatal("Fixture Git timeout");
    if (code) *code = process.exitCode();
    else if (process.exitCode()) qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &root, const QString &name, const QByteArray &bytes) {
    QFile file(QDir(root).filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &root, const QString &name) {
    QFile file(QDir(root).filePath(name)); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static void init(const QString &root) {
    git(root, {"init", "-b", "main"}); git(root, {"config", "user.name", "Split GC Fixture"});
    git(root, {"config", "user.email", "split-gc@example.invalid"}); git(root, {"config", "commit.gpgsign", "false"});
    git(root, {"config", "core.autocrlf", "false"}); git(root, {"config", "gc.auto", "0"});
    write(root, "shared", "base\n"); git(root, {"add", "."}); git(root, {"commit", "-m", "Root"});
  }
  static Fixture split(const QString &root) {
    Fixture f; f.root = root;
    write(root, "shared", "intermediate\n"); git(root, {"add", "shared"}); git(root, {"commit", "-m", "Dropped prerequisite"});
    const auto oldest = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    write(root, "shared", "source final\n"); write(root, "a", "first piece\n"); write(root, "b", "missing part\n");
    git(root, {"add", "."}); git(root, {"commit", "-m", "Source"});
    f.original = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    f.gitdir = QString::fromUtf8(git(root, {"rev-parse", "--absolute-git-dir"}));
    auto plan = Workflow::inspect(root, oldest);
    if (!plan.ok() || plan.plan.entries.size() != 2) qFatal("Split fixture inspect failed: %s", qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = "drop"; entries[1].action = "split";
    auto result = Workflow::start(plan.plan, entries, false, false);
    if (!result.ok() || !result.state.conflicts) qFatal("Expected native Split conflict: %s", qPrintable(result.error + result.output));
    write(root, "shared", "unique resolved target\n"); git(root, {"add", "shared"});
    auto current = Workflow::status(root);
    result = Workflow::resume(current.state, Workflow::Continue);
    if (!result.ok() || !result.state.splitActive) qFatal("Split prepare failed: %s", qPrintable(result.error + result.output));
    const auto checkpoint = QJsonDocument::fromJson(read(f.gitdir, "git-manager/interactive-rebase/split")).object();
    f.target = checkpoint.value("tree").toString(); f.anchor = checkpoint.value("anchor").toString();
    git(root, {"reset", "HEAD", "--", "b", "shared"});
    current = Workflow::status(root); result = Workflow::resume(current.state, Workflow::Continue, "First piece");
    if (!result.ok() || !result.state.splitMissing) qFatal("Split piece failed: %s", qPrintable(result.error + result.output));
    if (!QFile::remove(QDir(root).filePath("b"))) qFatal("Fixture missing-part cleanup failed");
    write(root, "shared", "base\n"); write(root, "private", "unrelated bytes\r\n");
    f.state = Workflow::status(root).state;
    return f;
  }
  static void gc(const QString &root) {
    git(root, {"reflog", "expire", "--expire=now", "--expire-unreachable=now", "--all"});
    git(root, {"gc", "--prune=now"});
  }
private slots:
  void aggressiveGcRecovery_data() {
    QTest::addColumn<bool>("linked"); QTest::addColumn<bool>("abort");
    QTest::newRow("main restore-continue") << false << false;
    QTest::newRow("main abort") << false << true;
    QTest::newRow("linked restore-continue") << true << false;
    QTest::newRow("linked abort") << true << true;
  }
  void aggressiveGcRecovery() {
    QFETCH(bool, linked); QFETCH(bool, abort);
    QTemporaryDir primary, storage; init(primary.path());
    QString root = primary.path();
    if (linked) { root = storage.filePath("linked"); git(primary.path(), {"worktree", "add", "-b", "linked-split", root}); }
    const auto primaryIndex = read(primary.path(), ".git/index");
    auto f = split(root);
    const auto worktree = QCryptographicHash::hash(QFileInfo(f.gitdir).canonicalFilePath().toUtf8(), QCryptographicHash::Sha256).toHex();
    QVERIFY(f.anchor.startsWith("refs/git-manager/rebase-split-trees/" + QString::fromLatin1(worktree) + '/' + f.state.ownerNonce + '/'));
    QCOMPARE(git(root, {"rev-parse", "--verify", f.anchor}), f.target.toLatin1());
    gc(root); QCOMPARE(git(root, {"cat-file", "-t", f.target}), QByteArray("tree"));
    auto current = Workflow::status(root); QVERIFY2(current.ok(), qPrintable(current.error));
    QVERIFY(current.state.planWarning.isEmpty()); QVERIFY(current.state.splitMissing);
    if (abort) {
      const auto result = Workflow::resume(current.state, Workflow::Abort);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(root, {"rev-parse", "HEAD"}), f.original.toLatin1());
    } else {
      auto result = Workflow::resume(current.state, Workflow::RestoreSplit);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.canEditMessage);
      QCOMPARE(read(root, "shared"), QByteArray("unique resolved target\n")); QCOMPARE(read(root, "b"), QByteArray("missing part\n"));
      result = Workflow::resume(result.state, Workflow::Continue, "Recovered missing parts");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.splitMissing);
      result = Workflow::resume(result.state, Workflow::Continue);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(root, {"rev-parse", "HEAD^{tree}"}), f.target.toLatin1());
      QCOMPARE(git(root, {"write-tree"}), f.target.toLatin1());
    }
    QCOMPARE(read(root, "private"), QByteArray("unrelated bytes\r\n"));
    QVERIFY(git(root, {"for-each-ref", "--format=%(refname)", "refs/git-manager/rebase-split-trees/"}).isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(f.gitdir).filePath("git-manager/interactive-rebase")));
    if (linked) QCOMPARE(read(primary.path(), ".git/index"), primaryIndex);
  }
  void negativeControlPrunesUnanchoredTargetAndKeepsAbort() {
    QTemporaryDir dir; init(dir.path()); auto f = split(dir.path());
    git(f.root, {"update-ref", "--no-deref", "-d", f.anchor, f.target}); gc(f.root);
    int code = -1; git(f.root, {"cat-file", "-e", f.target}, &code); QVERIFY(code != 0);
    auto current = Workflow::status(f.root); QVERIFY2(current.ok(), qPrintable(current.error));
    QVERIFY(!current.state.planWarning.isEmpty()); QVERIFY(!current.state.canEditMessage);
    const auto result = Workflow::resume(current.state, Workflow::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.original.toLatin1());
    QCOMPARE(read(f.root, "private"), QByteArray("unrelated bytes\r\n"));
  }
  void changedAnchorRefusesRecoveryAndPreservesForeignTarget() {
    QTemporaryDir dir; init(dir.path()); auto f = split(dir.path());
    const auto otherTree = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD^{tree}"}));
    git(f.root, {"update-ref", "--no-deref", f.anchor, otherTree, f.target});
    auto current = Workflow::status(f.root); QVERIFY(current.ok()); QVERIFY(!current.state.planWarning.isEmpty());
    const auto index = read(f.gitdir, "index");
    auto result = Workflow::resume(current.state, Workflow::RestoreSplit); QVERIFY(!result.ok());
    QCOMPARE(read(f.gitdir, "index"), index);
    result = Workflow::resume(current.state, Workflow::Abort);
    QVERIFY(!result.ok()); QVERIFY(!result.state.active);
    QCOMPARE(git(f.root, {"rev-parse", f.anchor}), otherTree.toLatin1());
    QVERIFY(QFileInfo::exists(QDir(f.gitdir).filePath("git-manager/interactive-rebase/split")));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.original.toLatin1());
  }
  void failedRestoreRetainsAnchorAndCheckpointAfterGc() {
    QTemporaryDir dir; init(dir.path()); const auto f = split(dir.path()); gc(f.root);
    write(f.root, "b", "separate newer draft\n");
    const auto index = read(f.gitdir, "index");
    const auto checkpoint = read(f.gitdir, "git-manager/interactive-rebase/split");
    auto current = Workflow::status(f.root); QVERIFY(current.ok());
    const auto result = Workflow::resume(current.state, Workflow::RestoreSplit);
    QVERIFY(!result.ok()); QVERIFY(result.state.active);
    QCOMPARE(read(f.root, "b"), QByteArray("separate newer draft\n"));
    QCOMPARE(read(f.gitdir, "index"), index);
    QCOMPARE(read(f.gitdir, "git-manager/interactive-rebase/split"), checkpoint);
    QCOMPARE(git(f.root, {"rev-parse", f.anchor}), f.target.toLatin1());
    QCOMPARE(git(f.root, {"cat-file", "-t", f.target}), QByteArray("tree"));
  }
  void linkedSessionsNeverDeleteEachOthersAnchors() {
    QTemporaryDir main, one, two; init(main.path());
    const auto firstRoot = one.filePath("first"), secondRoot = two.filePath("second");
    git(main.path(), {"worktree", "add", "-b", "first", firstRoot}); git(main.path(), {"worktree", "add", "-b", "second", secondRoot});
    const auto first = split(firstRoot), second = split(secondRoot);
    QVERIFY(first.anchor != second.anchor); QVERIFY(first.state.ownerNonce != second.state.ownerNonce);
    gc(main.path());
    auto current = Workflow::status(firstRoot); auto result = Workflow::resume(current.state, Workflow::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(secondRoot, {"rev-parse", second.anchor}), second.target.toLatin1());
    current = Workflow::status(secondRoot); QVERIFY(current.ok()); QVERIFY(current.state.planWarning.isEmpty());
    result = Workflow::resume(current.state, Workflow::Abort); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(git(main.path(), {"for-each-ref", "--format=%(refname)", "refs/git-manager/rebase-split-trees/"}).isEmpty());
  }
};
TEST_MAIN(TestSplitCheckpointGc)
#include "SplitCheckpointGc.moc"
