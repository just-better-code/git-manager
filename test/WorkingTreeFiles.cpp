// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/WorkingTreeFiles.h"
#include <QFile>
#include <QProcess>

class TestWorkingTreeFiles : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &dir, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", dir} + args);
    if (!process.waitForFinished(10000) || process.exitCode() != 0) {
      QTest::qFail(process.readAllStandardError().constData(), __FILE__, __LINE__);
      return {};
    }
    return process.readAllStandardOutput();
  }
  static bool write(const QString &dir, const QString &name, const QByteArray &data) {
    const auto path = QDir(dir).filePath(name);
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
  }
  static void prepare(const QString &dir) {
    git(dir, {"config", "user.name", "Test"});
    git(dir, {"config", "user.email", "test@example.invalid"});
    QVERIFY(write(dir, ".gitignore", "ignored/\n*.cache\n"));
    for (const auto &name : {"clean.txt", "assumed.txt", "skipped.txt", "--odd[1]\nfile.txt"})
      QVERIFY(write(dir, name, "original\n"));
    git(dir, {"add", "--all"});
    git(dir, {"commit", "-m", "Inventory fixture"});
  }
  static git::WorkingTreeFile file(const git::WorkingTreeInventory &inventory, const QString &path) {
    for (const auto &entry : inventory.files) if (entry.path == path) return entry;
    return {};
  }
private slots:
  void inventoryAndFlagsPreserveContent() {
    Test::ScratchRepository repo;
    const auto dir = repo->workdir().path();
    prepare(dir);
    QVERIFY(write(dir, "ignored/a\n--b.txt", "ignored\n"));
    QVERIFY(write(dir, "new.txt", "untracked\n"));
    const auto indexBefore = git(dir, {"ls-files", "--stage", "-z"});
    auto inventory = git::WorkingTreeFiles::scan(dir, false);
    QVERIFY2(inventory.error.isEmpty(), qPrintable(inventory.error));
    QCOMPARE(inventory.files.size(), 5);
    QVERIFY(file(inventory, "--odd[1]\nfile.txt").tracked);
    QVERIFY(!file(inventory, "ignored/a\n--b.txt").ignored);
    inventory = git::WorkingTreeFiles::scan(dir, true);
    QVERIFY(inventory.error.isEmpty());
    QVERIFY(file(inventory, "ignored/a\n--b.txt").ignored);
    QVERIFY(file(inventory, "new.txt").path.isEmpty());
    using Files = git::WorkingTreeFiles;
    QVERIFY(Files::setFlag(dir, {"assumed.txt", "--odd[1]\nfile.txt"}, Files::AssumeUnchanged, true).isEmpty());
    QVERIFY(Files::setFlag(dir, {"skipped.txt", "--odd[1]\nfile.txt"}, Files::SkipWorktree, true).isEmpty());
    QVERIFY(write(dir, "assumed.txt", "changed but assumed\n"));
    QVERIFY(QFile::remove(QDir(dir).filePath("skipped.txt")));
    inventory = Files::scan(dir, true);
    QVERIFY(file(inventory, "assumed.txt").assumeUnchanged);
    QVERIFY(file(inventory, "skipped.txt").skipWorktree);
    QVERIFY(file(inventory, "--odd[1]\nfile.txt").assumeUnchanged);
    QVERIFY(file(inventory, "--odd[1]\nfile.txt").skipWorktree);
    QCOMPARE(git(dir, {"ls-files", "--stage", "-z"}), indexBefore);
    repo->index().read();
    QVERIFY(repo->index().assumeUnchanged("assumed.txt"));
    QVERIFY(repo->index().skipWorktree("skipped.txt"));
    const auto flaggedStatus = repo->status(repo->index(), nullptr);
    QVERIFY(flaggedStatus.indexOf("assumed.txt") < 0);
    QVERIFY(flaggedStatus.indexOf("skipped.txt") < 0);
    repo->index().setStaged({"assumed.txt", "skipped.txt"}, true);
    QCOMPARE(git(dir, {"ls-files", "--stage", "-z"}), indexBefore);
    QVERIFY(Files::setFlag(dir, {"--odd[1]\nfile.txt"}, Files::AssumeUnchanged, false).isEmpty());
    inventory = Files::scan(dir, false);
    QVERIFY(!file(inventory, "--odd[1]\nfile.txt").assumeUnchanged);
    QVERIFY(file(inventory, "--odd[1]\nfile.txt").skipWorktree);
    QVERIFY(Files::setFlag(dir, {"assumed.txt"}, Files::AssumeUnchanged, false).isEmpty());
    QVERIFY(Files::setFlag(dir, {"skipped.txt"}, Files::SkipWorktree, false).isEmpty());
    repo->index().read();
    const auto status = repo->status(repo->index(), nullptr);
    QVERIFY(status.indexOf("assumed.txt") >= 0);
    QVERIFY(status.indexOf("skipped.txt") >= 0);
  }
  void unstagingKeepsIndexFlags() {
    Test::ScratchRepository repo;
    const auto dir = repo->workdir().path();
    prepare(dir);
    QVERIFY(write(dir, "assumed.txt", "staged change\n"));
    git(dir, {"add", "assumed.txt"});
    using Files = git::WorkingTreeFiles;
    QVERIFY(Files::setFlag(dir, {"assumed.txt"}, Files::AssumeUnchanged, true).isEmpty());
    QVERIFY(Files::setFlag(dir, {"assumed.txt"}, Files::SkipWorktree, true).isEmpty());
    repo->index().read();
    QCOMPARE(repo->index().isStaged("assumed.txt"), git::Index::Staged);
    repo->index().setStaged({"assumed.txt"}, false);
    QCOMPARE(git(dir, {"show", ":assumed.txt"}), QByteArray("original\n"));
    const auto entry = file(Files::scan(dir, false), "assumed.txt");
    QVERIFY(entry.assumeUnchanged && entry.skipWorktree);
    QFile working(QDir(dir).filePath("assumed.txt"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("staged change\n"));
  }
  void rejectsUntrackedAndUnmergedBeforeChangingAnyFlag() {
    Test::ScratchRepository repo;
    const auto dir = repo->workdir().path();
    prepare(dir);
    using Files = git::WorkingTreeFiles;
    const auto before = git(dir, {"ls-files", "-v", "-z"});
    QVERIFY(!Files::setFlag(dir, {"clean.txt", "unknown.txt"}, Files::AssumeUnchanged, true).isEmpty());
    QCOMPARE(git(dir, {"ls-files", "-v", "-z"}), before);
    QVERIFY(!Files::setFlag(dir, {"../clean.txt"}, Files::SkipWorktree, true).isEmpty());
    const auto blob = git(dir, {"rev-parse", "HEAD:clean.txt"}).trimmed();
    git(dir, {"update-index", "--force-remove", "clean.txt"});
    QProcess process;
    process.start("git", {"-C", dir, "update-index", "--index-info"});
    QVERIFY(process.waitForStarted());
    process.write("100644 " + blob + " 1\tclean.txt\n100644 " + blob + " 2\tclean.txt\n");
    process.closeWriteChannel();
    QVERIFY(process.waitForFinished());
    QCOMPARE(process.exitCode(), 0);
    const auto conflicted = git(dir, {"ls-files", "--stage", "-z"});
    QVERIFY(!Files::setFlag(dir, {"clean.txt"}, Files::SkipWorktree, true).isEmpty());
    QCOMPARE(git(dir, {"ls-files", "--stage", "-z"}), conflicted);
  }
};
TEST_MAIN(TestWorkingTreeFiles)
#include "WorkingTreeFiles.moc"
