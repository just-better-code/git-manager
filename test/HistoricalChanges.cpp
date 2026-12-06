// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/HistoricalChanges.h"
#include <QFile>
#include <QProcess>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

class TestHistoricalChanges : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; auto env = QProcessEnvironment::systemEnvironment(); env.insert("GIT_LITERAL_PATHSPECS", "1"); env.insert("GIT_OPTIONAL_LOCKS", "0");
    p.setProcessEnvironment(env); p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath()); QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) { QFile f(path); if (!f.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return f.readAll(); }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root, source, base, target;
    Fixture(bool conflict = false) {
      root = repo->workdir().path();
      git(root, {"config", "commit.gpgsign", "false"}); git(root, {"config", "core.autocrlf", "false"});
      write(file("selected.txt"), "first\nanchor1\nanchor2\nanchor3\nanchor4\nlast\n");
      write(file("other.txt"), "other base\n"); git(root, {"add", "."}); git(root, {"commit", "-m", "Base"});
      base = QString::fromLatin1(git(root, {"rev-parse", "HEAD"})).trimmed();
      write(file("selected.txt"), "source first\nanchor1\nanchor2\nanchor3\nanchor4\nlast\n");
      write(file("other.txt"), "source unrelated must not transfer\n");
      git(root, {"add", "."}); git(root, {"commit", "-m", "Source"});
      source = QString::fromLatin1(git(root, {"rev-parse", "HEAD"})).trimmed();
      git(root, {"checkout", "-b", "target", base});
      write(file("selected.txt"), conflict ? "target first\nanchor1\nanchor2\nanchor3\nanchor4\nlast\n" : "first\nanchor1\nanchor2\nanchor3\nanchor4\ntarget last\n");
      git(root, {"add", "selected.txt"}); git(root, {"commit", "-m", "Target"});
      target = QString::fromLatin1(git(root, {"rev-parse", "HEAD"})).trimmed();
    }
    QString file(const QString &name) const { return QDir(root).filePath(name); }
    QString index() const { return QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "index"})).trimmed(); }
    void unrelated() {
      write(file("other.txt"), "unrelated staged-only\n"); git(root, {"add", "other.txt"});
      write(file("other.txt"), "unrelated working\r\n"); write(file("untracked.bin"), QByteArray("untracked\0bytes", 15));
    }
  };
private slots:
  void selectedDeltaMergesWithoutRestoringSourceSnapshot_data() {
    QTest::addColumn<bool>("split"); QTest::newRow("ordinary") << false; QTest::newRow("split") << true;
  }
  void selectedDeltaMergesWithoutRestoringSourceSnapshot() {
    QFETCH(bool, split); Fixture f; f.unrelated();
    if (split) git(f.root, {"update-index", "--split-index"});
    const auto prepared = git::HistoricalChanges::inspect(f.root, f.source, {"selected.txt"});
    QVERIFY2(prepared.ok(), qPrintable(prepared.error)); QCOMPARE(prepared.paths, QStringList{"selected.txt"});
    QCOMPARE(prepared.base, f.base); QVERIFY(prepared.patch.contains("source first"));
    const auto applied = git::HistoricalChanges::apply(prepared);
    QVERIFY2(applied.ok(), qPrintable(applied.error)); QCOMPARE(applied.status, git::HistoricalChangesResult::Applied);
    const QByteArray expected("source first\nanchor1\nanchor2\nanchor3\nanchor4\ntarget last\n");
    QCOMPARE(read(f.file("selected.txt")), expected); QCOMPARE(git(f.root, {"show", ":selected.txt"}), expected);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}).trimmed(), f.target.toLatin1());
    QCOMPARE(git(f.root, {"show", ":other.txt"}), QByteArray("unrelated staged-only\n"));
    QCOMPARE(read(f.file("other.txt")), QByteArray("unrelated working\r\n"));
    QCOMPARE(read(f.file("untracked.bin")), QByteArray("untracked\0bytes", 15));
    const auto pending = git::HistoricalChanges::pending(f.root); QVERIFY2(pending.ok(), qPrintable(pending.error)); QVERIFY(pending.active);
    const auto completed = git::HistoricalChanges::complete(pending); QVERIFY2(completed.ok(), qPrintable(completed.error));
    QCOMPARE(completed.status, git::HistoricalChangesResult::Completed); QVERIFY(!git::HistoricalChanges::pending(f.root).active);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}).trimmed(), f.target.toLatin1());
    QCOMPARE(git(f.root, {"show", ":selected.txt"}), expected);
  }
  void conflictReopenResolutionAndReviewedAbortKeepUnrelatedBytes() {
    Fixture f(true); f.unrelated();
    const auto original = read(f.file("selected.txt"));
    const auto prepared = git::HistoricalChanges::inspect(f.root, f.source, {"selected.txt"}); QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto applied = git::HistoricalChanges::apply(prepared); QVERIFY2(applied.ok(), qPrintable(applied.error));
    QCOMPARE(applied.status, git::HistoricalChangesResult::Conflicted);
    auto pending = git::HistoricalChanges::pending(f.root); QVERIFY(pending.active); QVERIFY(pending.hasConflicts);
    QVERIFY(!git::HistoricalChanges::complete(pending).ok());
    write(f.file("selected.txt"), "manual selected resolution\r\n"); git(f.root, {"add", "selected.txt"});
    write(f.file("other.txt"), "newer unrelated staged-only\n"); git(f.root, {"add", "other.txt"}); write(f.file("other.txt"), "newer unrelated working\n");
    const auto stale = git::HistoricalChanges::abort(pending); QVERIFY(!stale.ok());
    QCOMPARE(read(f.file("selected.txt")), QByteArray("manual selected resolution\r\n"));
    pending = git::HistoricalChanges::pending(f.root); QVERIFY2(pending.ok(), qPrintable(pending.error)); QVERIFY(!pending.hasConflicts);
    const auto aborted = git::HistoricalChanges::abort(pending); QVERIFY2(aborted.ok(), qPrintable(aborted.error));
    QCOMPARE(aborted.status, git::HistoricalChangesResult::Aborted);
    QCOMPARE(read(f.file("selected.txt")), original); QCOMPARE(git(f.root, {"show", ":selected.txt"}), original);
    QCOMPARE(git(f.root, {"show", ":other.txt"}), QByteArray("newer unrelated staged-only\n"));
    QCOMPARE(read(f.file("other.txt")), QByteArray("newer unrelated working\n"));
    QCOMPARE(read(f.file("untracked.bin")), QByteArray("untracked\0bytes", 15));
    QVERIFY(!git::HistoricalChanges::pending(f.root).active);
  }
  void staleLockDirtyAndPendingRefusals() {
    for (const auto kind : {"working", "index", "head", "lock", "native replay"}) {
      Fixture f; const auto prepared = git::HistoricalChanges::inspect(f.root, f.source, {"selected.txt"}); QVERIFY2(prepared.ok(), qPrintable(prepared.error));
      if (QString(kind) == "working") write(f.file("selected.txt"), "newer working\n");
      if (QString(kind) == "index") { write(f.file("selected.txt"), "newer staging\n"); git(f.root, {"add", "selected.txt"}); }
      if (QString(kind) == "head") git(f.root, {"commit", "--allow-empty", "-m", "External"});
      if (QString(kind) == "lock") write(f.index() + ".lock", "foreign lock");
      if (QString(kind) == "native replay") write(f.repo->dir().filePath("git-manager-native-replay.json"), "{}\n");
      const auto beforeIndex = read(f.index()), beforeWorking = read(f.file("selected.txt"));
      const auto applied = git::HistoricalChanges::apply(prepared); QVERIFY(!applied.ok()); QVERIFY(!applied.changed);
      QCOMPARE(read(f.index()), beforeIndex); QCOMPARE(read(f.file("selected.txt")), beforeWorking);
      QVERIFY(!git::HistoricalChanges::pending(f.root).active);
    }
  }
  void literalRenamePairsAndBinaryAreSelectedTogether() {
    Fixture f;
    git(f.root, {"checkout", "-b", "rename-source", f.base});
    const QString old("old [name]\n.bin"), next("new * [name]\t.bin");
    const QByteArray binary("binary\0base\xff", 12);
    write(f.file(old), binary); git(f.root, {"add", "."}); git(f.root, {"commit", "-m", "Binary base"});
    const auto base = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed();
    QVERIFY(QFile::rename(f.file(old), f.file(next))); git(f.root, {"add", "-A"}); git(f.root, {"commit", "-m", "Rename"});
    const auto source = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed();
    git(f.root, {"checkout", "-b", "rename-target", base});
    const auto prepared = git::HistoricalChanges::inspect(f.root, source, {next}); QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    QVERIFY(prepared.paths.contains(old)); QVERIFY(prepared.paths.contains(next));
    const auto applied = git::HistoricalChanges::apply(prepared); QVERIFY2(applied.ok(), qPrintable(applied.error));
    QVERIFY(!QFileInfo::exists(f.file(old))); QCOMPARE(read(f.file(next)), binary);
    const auto aborted = git::HistoricalChanges::abort(git::HistoricalChanges::pending(f.root)); QVERIFY2(aborted.ok(), qPrintable(aborted.error));
    QCOMPARE(read(f.file(old)), binary); QVERIFY(!QFileInfo::exists(f.file(next)));
  }
  void rootCommitAndMergeMainlineAreExplicit() {
    Fixture f; const auto rootSource = f.base;
    auto root = git::HistoricalChanges::inspect(f.root, rootSource, {"other.txt"}); QVERIFY2(root.ok(), qPrintable(root.error)); QVERIFY(root.parents.isEmpty()); QVERIFY(!root.patch.isEmpty());
    git(f.root, {"checkout", "-b", "merge-other", f.base}); write(f.file("added.txt"), "merge side\n");
    git(f.root, {"add", "added.txt"}); git(f.root, {"commit", "-m", "Side"});
    git(f.root, {"checkout", "target"}); git(f.root, {"merge", "--no-ff", "-m", "Merge", "merge-other"});
    const auto source = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed();
    git(f.root, {"checkout", "-b", "mainline-target", f.target});
    const auto refused = git::HistoricalChanges::inspect(f.root, source, {"added.txt"}); QVERIFY(!refused.ok()); QCOMPARE(refused.parents.size(), 2);
    const auto mainline = git::HistoricalChanges::inspect(f.root, source, {"added.txt"}, 1); QVERIFY2(mainline.ok(), qPrintable(mainline.error));
    QCOMPARE(mainline.base, f.target);
    const auto applied = git::HistoricalChanges::apply(mainline); QVERIFY2(applied.ok(), qPrintable(applied.error)); QCOMPARE(read(f.file("added.txt")), QByteArray("merge side\n"));
  }
  void addedPathNeverOverwritesUntrackedOrIgnoredCollision() {
    Fixture f; git(f.root, {"checkout", "-b", "add-source", f.base}); write(f.file("new.txt"), "source new\n");
    git(f.root, {"add", "new.txt"}); git(f.root, {"commit", "-m", "Add"});
    const auto source = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed(); git(f.root, {"checkout", "target"});
    write(f.repo->dir().filePath("info/exclude"), "new.txt\n"); write(f.file("new.txt"), "ignored private bytes\n");
    const auto prepared = git::HistoricalChanges::inspect(f.root, source, {"new.txt"}); QVERIFY(!prepared.ok());
    QCOMPARE(read(f.file("new.txt")), QByteArray("ignored private bytes\n")); QVERIFY(!git::HistoricalChanges::pending(f.root).active);
  }
  void alreadyAppliedDeltaIsNoChangeWithoutRecovery() {
    Fixture f; git(f.root, {"checkout", "-b", "already-applied", f.source});
    const auto prepared = git::HistoricalChanges::inspect(f.root, f.source, {"selected.txt"}); QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto before = read(f.file("selected.txt"));
    const auto applied = git::HistoricalChanges::apply(prepared); QVERIFY2(applied.ok(), qPrintable(applied.error));
    QCOMPARE(applied.status, git::HistoricalChangesResult::NoChanges); QVERIFY(!applied.changed);
    QCOMPARE(read(f.file("selected.txt")), before); QVERIFY(!git::HistoricalChanges::pending(f.root).active);
  }
  void symbolicLinkDeltaAndAbortKeepExactTargets() {
#ifndef Q_OS_UNIX
    QSKIP("Raw symbolic-link targets are tested on Unix.");
#else
    Fixture f; git(f.root, {"checkout", "-b", "link-source", f.base});
    const auto path = f.file("selected.link"); const auto native = QFile::encodeName(path);
    auto makeLink = [&](const QByteArray &target) { ::unlink(native.constData()); QVERIFY(::symlink(target.constData(), native.constData()) == 0); };
    auto target = [&] {
      QByteArray bytes(8192, Qt::Uninitialized); const auto n = ::readlink(native.constData(), bytes.data(), size_t(bytes.size()));
      if (n < 0) qFatal("Fixture readlink failed"); bytes.resize(n); return bytes;
    };
    QTemporaryDir outside; const auto external = outside.filePath("target"); write(external, "do not read or replace this target\n");
    const auto original = QFile::encodeName(external);
    makeLink(original); git(f.root, {"add", "selected.link"}); git(f.root, {"commit", "-m", "Base link"});
    const auto base = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed();
    const QByteArray changed("../missing-\xff\ntarget"); makeLink(changed); git(f.root, {"add", "selected.link"}); git(f.root, {"commit", "-m", "Change link"});
    const auto source = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"})).trimmed(); git(f.root, {"checkout", "-b", "link-target", base});
    const auto prepared = git::HistoricalChanges::inspect(f.root, source, {"selected.link"}); QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto applied = git::HistoricalChanges::apply(prepared); QVERIFY2(applied.ok(), qPrintable(applied.error));
    QCOMPARE(target(), changed); QCOMPARE(git(f.root, {"show", ":selected.link"}), changed);
    const auto aborted = git::HistoricalChanges::abort(git::HistoricalChanges::pending(f.root)); QVERIFY2(aborted.ok(), qPrintable(aborted.error));
    QCOMPARE(target(), original); QCOMPARE(read(external), QByteArray("do not read or replace this target\n"));
#endif
  }
};
TEST_MAIN(TestHistoricalChanges)
#include "HistoricalChanges.moc"
