// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/SubtreeDiscovery.h"
#include "git/SubtreeWorkflow.h"
#include <QCryptographicHash>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>

class TestSubtreeIntegration : public QObject {
  Q_OBJECT
  using Workflow = git::SubtreeWorkflow;
  static QByteArray git(const QString &root, const QStringList &arguments) {
    QProcess process; auto env = QProcessEnvironment::systemEnvironment(); env.insert("GIT_OPTIONAL_LOCKS", "0");
    process.setProcessEnvironment(env); process.start("git", QStringList{"-C", root} + arguments); process.closeWriteChannel();
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Subtree fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Subtree fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Subtree fixture read failed"); return file.readAll();
  }
  static void init(const QString &root) {
    QDir().mkpath(root); git(root, {"init", "--initial-branch=main"});
    git(root, {"config", "user.name", "Application Author"}); git(root, {"config", "user.email", "application@example.invalid"});
    git(root, {"config", "commit.gpgsign", "false"}); git(root, {"config", "core.autocrlf", "false"});
    git(root, {"config", "core.hooksPath", QDir(root).filePath("no-hooks")});
  }
  static QString commit(const QString &root, const QString &message, bool sourceAuthor = false) {
    git(root, {"add", "--all"}); QStringList args{"commit", "-m", message};
    if (sourceAuthor) args << "--author" << "Library Author <library@example.invalid>" << "--date" << "2001-02-03T04:05:06+02:00";
    git(root, args); return QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
  }
  struct Fixture {
    QTemporaryDir storage;
    QString root, source, bare, prefix = "vendor/library", application, base;
    QByteArray rootFile = "application root file\r\nlast", outside = QByteArray("outside\0bytes\r\n", 15);
    Fixture() {
      root = storage.filePath("application"); source = storage.filePath("source"); bare = storage.filePath("library.git");
      init(root); init(source);
      write(QDir(root).filePath("lib.txt"), rootFile); write(QDir(root).filePath("outside.bin"), outside);
      application = commit(root, "Application root");
      write(QDir(source).filePath("lib.txt"), "library base\n"); write(QDir(source).filePath("base-only.txt"), "base only\n");
      base = commit(source, "Library base", true); git(storage.path(), {"clone", "--bare", source, bare});
    }
    Workflow::Options options(Workflow::Action action = Workflow::Add, const QString &target = {}, bool squash = false) const {
      Workflow::Options o; o.action = action; o.prefix = prefix; o.remote = "library"; o.repository = bare;
      o.branch = "main"; o.localBranch = "subtrees/library"; o.target = target; o.squash = squash; return o;
    }
    Workflow::Result import(bool squash) const {
      auto result = Workflow::inspect(root, options(Workflow::Add, {}, squash));
      return result.ok() ? Workflow::execute(result.snapshot) : result;
    }
    QString advance(const QByteArray &bytes = "library updated\n", const QString &name = "Source update") const {
      write(QDir(source).filePath("lib.txt"), bytes); write(QDir(source).filePath("added.txt"), "source addition\n");
      const auto target = commit(source, name, true);
      git(source, {"push", bare, "main"}); git(root, {"fetch", "library", "main:refs/remotes/library/main"}); return target;
    }
    QByteArray index() const { return read(QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"}))); }
    QByteArray config() const { return read(QDir(root).filePath(".git/config")); }
    void outsideDraft() const { write(QDir(root).filePath("untracked-outside.bin"), QByteArray("untracked\0outside\r\n", 19)); }
    bool outsideIntact() const {
      return read(QDir(root).filePath("lib.txt")) == rootFile && read(QDir(root).filePath("outside.bin")) == outside
          && read(QDir(root).filePath("untracked-outside.bin")) == QByteArray("untracked\0outside\r\n", 19);
    }
  };
private slots:
  void nativeMergeAndCherryOnlyTouchPrefix_data() {
    QTest::addColumn<bool>("squashImport"); QTest::addColumn<bool>("cherry");
    QTest::newRow("full Merge") << false << false;
    QTest::newRow("squash import Merge") << true << false;
    QTest::newRow("full Cherry Pick") << false << true;
    QTest::newRow("squash import Cherry Pick") << true << true;
  }
  void nativeMergeAndCherryOnlyTouchPrefix() {
    QFETCH(bool, squashImport); QFETCH(bool, cherry); Fixture f;
    auto result = f.import(squashImport); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    f.outsideDraft(); const auto target = f.advance();
    const auto head = git(f.root, {"rev-parse", "HEAD"}); const auto config = f.config();
    const auto sourceAuthor = git(f.source, {"show", "--no-patch", "--format=%an%n%ae%n%aI", target});
    const auto remote = git(f.bare, {"rev-parse", "main"});
    result = Workflow::inspect(f.root, f.options(cherry ? Workflow::CherryPick : Workflow::Merge, target));
    QVERIFY2(result.ok(), qPrintable(result.error)); QCOMPARE(result.snapshot.targetId, target.toLatin1());
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(result.changed && !result.pending && !result.conflicts);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD:" + f.prefix}), git(f.source, {"rev-parse", target + "^{tree}"}));
    const auto parents = git(f.root, {"show", "--no-patch", "--format=%P", "HEAD"}).split(' ');
    QCOMPARE(parents.size(), cherry ? 1 : 2); QCOMPARE(parents.first(), head);
    if (cherry) {
      QCOMPARE(git(f.root, {"show", "--no-patch", "--format=%an%n%ae%n%aI", "HEAD"}), sourceAuthor);
      QCOMPARE(git(f.root, {"show", "--no-patch", "--format=%B", "HEAD"}), QByteArray("Source update"));
    } else if (!squashImport) QCOMPARE(parents[1], target.toLatin1());
    else {
      QVERIFY(parents[1] != target.toLatin1());
      const auto message = git(f.root, {"show", "--no-patch", "--format=%B", QString::fromLatin1(parents[1])});
      QVERIFY(message.contains("git-subtree-dir: " + f.prefix.toUtf8())); QVERIFY(message.contains("git-subtree-split: " + target.toLatin1()));
      QCOMPARE(git(f.root, {"rev-parse", QString::fromLatin1(parents[1]) + "^{tree}"}), git(f.source, {"rev-parse", target + "^{tree}"}));
    }
    QVERIFY(f.outsideIntact()); QCOMPARE(f.config(), config); QCOMPARE(git(f.bare, {"rev-parse", "main"}), remote);
    QCOMPARE(git(f.root, {"status", "--porcelain", "--untracked-files=no"}), QByteArray());
    QVERIFY(!Workflow::pending(f.root).active);
  }
  void pendingNoCommitAndSquashReopenThenAbort_data() {
    QTest::addColumn<bool>("squashMerge");
    QTest::newRow("full no-commit merge") << false;
    QTest::newRow("squash import plus squash merge") << true;
  }
  void pendingNoCommitAndSquashReopenThenAbort() {
    QFETCH(bool, squashMerge); Fixture f; auto result = f.import(squashMerge); QVERIFY(result.ok());
    const auto target = f.advance(); f.outsideDraft();
    const auto head = git(f.root, {"rev-parse", "HEAD"}), tree = git(f.root, {"write-tree"}), config = f.config();
    auto options = f.options(Workflow::Merge, target); options.noCommit = !squashMerge; options.squashMerge = squashMerge;
    result = Workflow::inspect(f.root, options); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(result.pending && result.changed && !result.conflicts); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"rev-parse", ":" + f.prefix + "/lib.txt"}), git(f.source, {"rev-parse", target + ":lib.txt"}));
    const auto pending = Workflow::pending(f.root); QVERIFY2(pending.error.isEmpty(), qPrintable(pending.error));
    QVERIFY(pending.active && !pending.finished); QCOMPARE(pending.prefix, f.prefix); QCOMPARE(pending.source, target);
    QCOMPARE(pending.kind, squashMerge ? QString("squash") : QString("merge"));
    const auto reopened = Workflow::pending(f.root); QCOMPARE(reopened.marker, pending.marker);
    result = Workflow::abort(reopened); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(!Workflow::pending(f.root).active); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"write-tree"}), tree); QCOMPARE(git(f.root, {"diff", "--name-only"}), QByteArray());
    QCOMPARE(f.config(), config); QVERIFY(f.outsideIntact());
  }
  void conflictingCherryKeepsNativeStateAndAbortRestoresPrefix() {
    Fixture f; auto result = f.import(false); QVERIFY(result.ok());
    const auto target = f.advance();
    write(QDir(f.root).filePath(f.prefix + "/lib.txt"), "local conflicting content\n"); commit(f.root, "Local subtree edit"); f.outsideDraft();
    const auto head = git(f.root, {"rev-parse", "HEAD"}), tree = git(f.root, {"write-tree"});
    result = Workflow::inspect(f.root, f.options(Workflow::CherryPick, target)); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY(!result.ok()); QVERIFY(result.pending && result.conflicts && result.changed);
    QCOMPARE(git(f.root, {"rev-parse", "CHERRY_PICK_HEAD"}), target.toLatin1());
    QVERIFY(read(QDir(f.root).filePath(f.prefix + "/lib.txt")).contains("<<<<<<<"));
    const auto pending = Workflow::pending(f.root); QVERIFY(pending.active); QCOMPARE(pending.kind, QString("cherry-pick"));
    result = Workflow::abort(pending); QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(git(f.root, {"write-tree"}), tree);
    QCOMPARE(read(QDir(f.root).filePath(f.prefix + "/lib.txt")), QByteArray("local conflicting content\n")); QVERIFY(f.outsideIntact());
  }
  void abortRejectsOutsideStagingAndRenameWithoutChangingBytes_data() {
    QTest::addColumn<bool>("rename");
    QTest::newRow("staged-only outside blob with separate working draft") << false;
    QTest::newRow("outside-to-subtree staged rename") << true;
  }
  void abortRejectsOutsideStagingAndRenameWithoutChangingBytes() {
    QFETCH(bool, rename); Fixture f; auto result = f.import(false); QVERIFY(result.ok());
    if (rename) { write(QDir(f.root).filePath("outside.txt"), "rename source bytes\r\n"); commit(f.root, "Outside rename origin"); }
    const auto target = f.advance(); f.outsideDraft();
    auto options = f.options(Workflow::Merge, target); options.noCommit = true;
    result = Workflow::inspect(f.root, options); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.pending);
    if (rename) git(f.root, {"mv", "outside.txt", f.prefix + "/inside.txt"});
    else {
      write(QDir(f.root).filePath("lib.txt"), "outside staged-only bytes\r\n"); git(f.root, {"add", "lib.txt"});
      write(QDir(f.root).filePath("lib.txt"), "outside separate working draft\r\n");
      QCOMPARE(git(f.root, {"show", ":lib.txt"}), QByteArray("outside staged-only bytes"));
    }
    const auto pending = Workflow::pending(f.root); QVERIFY2(pending.error.isEmpty(), qPrintable(pending.error)); QVERIFY(pending.active);
    const auto index = f.index(), head = git(f.root, {"rev-parse", "HEAD"}), rawHead = read(QDir(f.root).filePath(".git/HEAD"));
    const auto rootBytes = read(QDir(f.root).filePath("lib.txt")), prefixBytes = read(QDir(f.root).filePath(f.prefix + "/lib.txt"));
    result = Workflow::abort(pending); QVERIFY(!result.ok() && !result.changed);
    QCOMPARE(f.index(), index); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(QDir(f.root).filePath(".git/HEAD")), rawHead);
    const auto reopened = Workflow::pending(f.root); QVERIFY(reopened.active); QCOMPARE(reopened.marker, pending.marker);
    QCOMPARE(read(QDir(f.root).filePath("lib.txt")), rootBytes); QCOMPARE(read(QDir(f.root).filePath(f.prefix + "/lib.txt")), prefixBytes);
    QCOMPARE(read(QDir(f.root).filePath("outside.bin")), f.outside);
    QCOMPARE(read(QDir(f.root).filePath("untracked-outside.bin")), QByteArray("untracked\0outside\r\n", 19));
    if (rename) { QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("outside.txt"))); QCOMPARE(read(QDir(f.root).filePath(f.prefix + "/inside.txt")), QByteArray("rename source bytes\r\n")); }
  }
  void olderSourcesAndMultipleImportsKeepExplicitIdentity() {
    Fixture f; auto result = f.import(false); QVERIFY(result.ok());
    const auto older = f.advance(); f.advance("library newest\n", "Newer source tip");
    auto recognized = git::SubtreeDiscovery::source(f.root, older); QVERIFY2(recognized.error.isEmpty(), qPrintable(recognized.error));
    QCOMPARE(recognized.records.size(), 1); QCOMPARE(recognized.records.first().prefix, f.prefix);
    const auto unrelated = git::SubtreeDiscovery::source(f.root, f.application);
    QVERIFY(unrelated.error.isEmpty() && unrelated.records.isEmpty());
    git(f.root, {"checkout", "subtrees/library"});
    recognized = git::SubtreeDiscovery::source(f.root, older); QVERIFY2(recognized.error.isEmpty(), qPrintable(recognized.error));
    QVERIFY(recognized.records.isEmpty()); git(f.root, {"checkout", "main"});
    auto another = f.options(); another.prefix = "vendor/second-library"; another.localBranch.clear();
    result = Workflow::inspect(f.root, another); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    recognized = git::SubtreeDiscovery::source(f.root, older); QVERIFY2(recognized.error.isEmpty(), qPrintable(recognized.error));
    QCOMPARE(recognized.records.size(), 2); QVERIFY(recognized.records[0].prefix != recognized.records[1].prefix);
  }
  void staleHeadConfigAndIgnoredPathsRejectBeforeIntegration() {
    Fixture f; auto result = f.import(true); QVERIFY(result.ok()); const auto target = f.advance(); f.outsideDraft();
    const auto options = f.options(Workflow::Merge, target);
    auto reviewed = Workflow::inspect(f.root, options); QVERIFY(reviewed.ok());
    git(f.root, {"commit", "--allow-empty", "-m", "External HEAD advance"});
    const auto head = git(f.root, {"rev-parse", "HEAD"}), tree = git(f.root, {"write-tree"});
    result = Workflow::execute(reviewed.snapshot); QVERIFY(!result.ok() && !result.changed);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(git(f.root, {"write-tree"}), tree);
    reviewed = Workflow::inspect(f.root, options); QVERIFY(reviewed.ok());
    git(f.root, {"config", "subtree.test-user-setting", "preserve"}); const auto config = f.config(), index = f.index();
    result = Workflow::execute(reviewed.snapshot); QVERIFY(!result.ok() && !result.changed);
    QCOMPARE(f.config(), config); QCOMPARE(f.index(), index); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    write(QDir(f.root).filePath(".git/info/exclude"), f.prefix.toUtf8() + "/private.bin\n");
    write(QDir(f.root).filePath(f.prefix + "/private.bin"), "private ignored bytes\r\n");
    result = Workflow::inspect(f.root, options); QVERIFY(!result.ok());
    QCOMPARE(read(QDir(f.root).filePath(f.prefix + "/private.bin")), QByteArray("private ignored bytes\r\n"));
    QCOMPARE(f.index(), index); QCOMPARE(f.config(), config); QVERIFY(f.outsideIntact());
  }
};
TEST_MAIN(TestSubtreeIntegration)
#include "SubtreeIntegration.moc"
