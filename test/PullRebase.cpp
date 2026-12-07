// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "git/PullRebase.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QMessageBox>
#include <QFile>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>

namespace {
QByteArray runGit(const QString &root, const QStringList &args) {
  QProcess process;
  process.start("git", QStringList{"-C", root, "-c", "user.name=Pull Test", "-c",
      "user.email=pull@example.invalid", "-c", "commit.gpgsign=false"} + args);
  if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git: %s", process.readAllStandardError().constData());
  return process.readAllStandardOutput().trimmed();
}
void write(const QString &root, const QString &name, const QByteArray &bytes) {
  QFile file(QDir(root).filePath(name));
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
}
struct Fixture {
  QTemporaryDir temporary;
  QString bare, local, server;
  QByteArray base, old, target;
  Fixture(bool unique = false, bool conflict = false) {
    bare = temporary.filePath("remote.git"); local = temporary.filePath("local"); server = temporary.filePath("server");
    runGit(temporary.path(), {"init", "--bare", bare});
    runGit(temporary.path(), {"clone", bare, local});
    runGit(local, {"config", "user.name", "Pull Test"});
    runGit(local, {"config", "user.email", "pull@example.invalid"});
    runGit(local, {"config", "commit.gpgsign", "false"});
    runGit(local, {"checkout", "-b", "main"});
    write(local, "base.txt", "base\n"); runGit(local, {"add", "."}); runGit(local, {"commit", "-m", "Base"});
    base = runGit(local, {"rev-parse", "HEAD"});
    write(local, "patch.txt", "published patch\n"); runGit(local, {"add", "."}); runGit(local, {"commit", "-m", "Old publication"});
    old = runGit(local, {"rev-parse", "HEAD"});
    runGit(local, {"push", "-u", "origin", "main"});
    runGit(temporary.path(), {"clone", "--branch", "main", bare, server});
    if (unique) {
      write(local, conflict ? "conflict.txt" : "unique.txt", "local bytes\n");
      runGit(local, {"add", "."}); runGit(local, {"commit", "-m", "Unique local"});
    }
    runGit(server, {"reset", "--hard", QString::fromLatin1(base)});
    write(server, "server.txt", "server bytes\n"); runGit(server, {"add", "."}); runGit(server, {"commit", "-m", "Server addition"});
    runGit(server, {"cherry-pick", QString::fromLatin1(old)});
    runGit(server, {"commit", "--amend", "-m", "Different message and identity are irrelevant"});
    if (conflict) {
      write(server, "conflict.txt", "remote bytes\n"); runGit(server, {"add", "."}); runGit(server, {"commit", "-m", "Remote collision"});
    }
    runGit(server, {"push", "--force", "origin", "main"});
    runGit(local, {"fetch", "origin"}); target = runGit(server, {"rev-parse", "HEAD"});
  }
};

void clickSynchronizeAnyway(RepoView *view) {
  QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("PullRewrittenHistory"), 15000);
  auto dialog = view->findChild<QMessageBox *>("PullRewrittenHistory");
  auto proceed = dialog->findChild<QPushButton *>("PullSynchronizeAnyway");
  QVERIFY(proceed);
  QCOMPARE(dialog->buttons().size(), 2);
  QVERIFY(dialog->button(QMessageBox::Cancel));
  QCOMPARE(dialog->defaultButton(), proceed);
  QTest::mouseClick(proceed, Qt::LeftButton);
}
}
class TestPullRebase : public QObject {
  Q_OBJECT
private slots:
  void allEquivalentSynchronizesWithoutMergeOrPush() {
    Fixture f;
    const auto plan = git::PullRebase::inspect(f.local);
    QVERIFY2(plan.offered(), qPrintable(plan.error + plan.fallback));
    QCOMPARE(plan.equivalent.size(), 1); QVERIFY(plan.unique.isEmpty());
    const auto result = git::PullRebase::start(plan);
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(!result.state.active);
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), f.target);
    QCOMPARE(runGit(f.local, {"rev-parse", plan.recoveryRef}), f.old);
    QCOMPARE(runGit(f.bare, {"rev-parse", "refs/heads/main"}), f.target);
    QCOMPARE(runGit(f.local, {"status", "--porcelain"}), QByteArray());
  }
  void synchronizeAnywayReplaysRewrittenHistoryWithoutPush() {
    Fixture f;
    auto repo = git::Repository::open(f.local);
    repo.appConfig().setValue("autofetch.enable", false);
    repo.appConfig().setValue("index.enable", false);
    MainWindow window(repo); window.resize(1400, 900); window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto view = window.currentView(); Test::refresh(view, false);
    bool continuedToPush = false;
    view->pull(RepoView::Default, {}, false, false, [&] { continuedToPush = true; });
    clickSynchronizeAnyway(view);
    QTRY_COMPARE_WITH_TIMEOUT(runGit(f.local, {"rev-parse", "HEAD"}), f.target, 15000);
    QTRY_VERIFY(!QApplication::activeModalWidget());
    QTRY_VERIFY(!view->findChild<QObject *>("PullNativeRebaseWorker"));
    QTRY_VERIFY(!view->isLoading());
    QVERIFY(!continuedToPush);
    QCOMPARE(runGit(f.local, {"for-each-ref", "--format=%(objectname)", "refs/git-manager/pull-recovery/"}), f.old);
    QCOMPARE(runGit(f.bare, {"rev-parse", "refs/heads/main"}), f.target);
  }
  void uniqueCommitsAreReplayedWithExactContent() {
    Fixture f(true);
    const auto original = runGit(f.local, {"rev-parse", "HEAD"});
    const auto plan = git::PullRebase::inspect(f.local);
    QVERIFY2(plan.offered(), qPrintable(plan.error + plan.fallback)); QCOMPARE(plan.unique.size(), 1);
    const auto result = git::PullRebase::start(plan);
    QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(!result.state.active);
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD^"}), f.target);
    QCOMPARE(runGit(f.local, {"show", "HEAD:unique.txt"}), QByteArray("local bytes"));
    QCOMPARE(runGit(f.local, {"show", "HEAD:server.txt"}), QByteArray("server bytes"));
    QCOMPARE(runGit(f.local, {"rev-parse", plan.recoveryRef}), original);
    QCOMPARE(runGit(f.bare, {"rev-parse", "refs/heads/main"}), f.target);
  }
  void conflictsKeepNativeContinueAndAbort_data() {
    QTest::addColumn<bool>("abort"); QTest::newRow("abort") << true; QTest::newRow("continue") << false;
  }
  void conflictsKeepNativeContinueAndAbort() {
    QFETCH(bool, abort);
    Fixture f(true, true);
    const auto original = runGit(f.local, {"rev-parse", "HEAD"});
    const auto plan = git::PullRebase::inspect(f.local);
    QVERIFY2(plan.offered(), qPrintable(plan.error + plan.fallback));
    const auto started = git::PullRebase::start(plan);
    QVERIFY2(started.ok(), qPrintable(started.error)); QVERIFY(started.state.active); QVERIFY(started.state.conflicts); QVERIFY(started.state.owned);
    if (!abort) { write(f.local, "conflict.txt", "resolved bytes\n"); runGit(f.local, {"add", "conflict.txt"}); }
    const auto state = git::InteractiveRebase::status(f.local);
    QVERIFY2(state.ok(), qPrintable(state.error));
    const auto finished = git::InteractiveRebase::resume(state.state, abort ? git::InteractiveRebase::Abort : git::InteractiveRebase::Continue);
    QVERIFY2(finished.ok(), qPrintable(finished.error)); QVERIFY(!finished.state.active);
    if (abort) QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), original);
    else {
      QCOMPARE(runGit(f.local, {"rev-parse", "HEAD^"}), f.target);
      QCOMPARE(runGit(f.local, {"show", "HEAD:conflict.txt"}), QByteArray("resolved bytes"));
    }
    QCOMPARE(runGit(f.bare, {"rev-parse", "refs/heads/main"}), f.target);
  }
  void dirtyAndStalePlansRefuseWithoutChangingFiles_data() {
    QTest::addColumn<QString>("change");
    for (const auto name : {"working", "index", "head", "upstream", "config"}) QTest::newRow(name) << QString(name);
  }
  void dirtyAndStalePlansRefuseWithoutChangingFiles() {
    QFETCH(QString, change);
    Fixture f(true); const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.offered());
    if (change == "working" || change == "index") {
      write(f.local, "base.txt", "draft bytes\n"); if (change == "index") runGit(f.local, {"add", "base.txt"});
    } else if (change == "head") runGit(f.local, {"commit", "--allow-empty", "-m", "New head"});
    else if (change == "upstream") runGit(f.local, {"update-ref", "refs/remotes/origin/main", QString::fromLatin1(f.base)});
    else runGit(f.local, {"config", "branch.main.merge", "refs/heads/other"});
    const auto head = runGit(f.local, {"rev-parse", "HEAD"});
    const auto index = runGit(f.local, {"diff", "--cached", "--binary"});
    const auto work = runGit(f.local, {"diff", "--binary"});
    const auto result = git::PullRebase::start(plan); QVERIFY(!result.ok());
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), head);
    QCOMPARE(runGit(f.local, {"diff", "--cached", "--binary"}), index);
    QCOMPARE(runGit(f.local, {"diff", "--binary"}), work);
    QVERIFY(!git::InteractiveRebase::isActive(f.local));
  }
  void ignoredCollisionIsPreserved() {
    Fixture f;
    write(f.local, ".git/info/exclude", "server.txt\n"); write(f.local, "server.txt", "private draft\n");
    const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.offered());
    const auto result = git::PullRebase::start(plan); QVERIFY(!result.ok());
    QFile file(QDir(f.local).filePath("server.txt")); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("private draft\n"));
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), f.old);
  }
  void sameMessagesDoNotMatchDifferentPatches() {
    Fixture f;
    runGit(f.server, {"reset", "--hard", QString::fromLatin1(f.base)});
    write(f.server, "different.txt", "unrelated\n"); runGit(f.server, {"add", "."}); runGit(f.server, {"commit", "-m", "Old publication"});
    runGit(f.server, {"push", "--force", "origin", "main"}); runGit(f.local, {"fetch", "origin"});
    const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.diverged); QVERIFY(!plan.offered()); QVERIFY(plan.fallback.isEmpty());
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), f.old);
  }
  void shallowHistoryDoesNotOfferRewrite() {
    Fixture f;
    write(f.local, ".git/shallow", f.base + '\n');
    const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.diverged); QVERIFY(!plan.offered()); QVERIFY(plan.fallback.contains("Shallow"));
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), f.old);
  }
  void synchronizeAnywayMergesDivergentMergeHistory() {
    Fixture f;
    runGit(f.local, {"checkout", "-b", "side", QString::fromLatin1(f.base)});
    write(f.local, "side.txt", "side bytes\n"); runGit(f.local, {"add", "."}); runGit(f.local, {"commit", "-m", "Side"});
    runGit(f.local, {"checkout", "main"}); runGit(f.local, {"merge", "--no-ff", "side", "-m", "Local merge"});
    const auto head = runGit(f.local, {"rev-parse", "HEAD"});
    const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.diverged); QVERIFY(!plan.offered()); QVERIFY(plan.fallback.contains("merges"));
    runGit(f.local, {"config", "branch.main.rebase", "false"});
    auto settings = Settings::instance();
    const auto prompt = settings->prompt(Prompt::Kind::Merge);
    const auto restore = qScopeGuard([&] { settings->setPrompt(Prompt::Kind::Merge, prompt); });
    settings->setPrompt(Prompt::Kind::Merge, true);
    auto repo = git::Repository::open(f.local);
    repo.appConfig().setValue("autofetch.enable", false);
    repo.appConfig().setValue("index.enable", false);
    int completions = 0;
    MainWindow window(repo);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto view = window.currentView();
    Test::refresh(view, false);
    view->pull(RepoView::Default, {}, false, false, [&] { ++completions; });
    clickSynchronizeAnyway(view);
    QTRY_COMPARE_WITH_TIMEOUT(completions, 1, 15000);
    QTRY_VERIFY(!QApplication::activeModalWidget());
    QTRY_VERIFY(!view->isCommitJobRunning() && !view->findChild<QProcess *>("WorkspaceCommitJob"));
    QTRY_VERIFY(!view->isLoading());
    QCOMPARE(runGit(f.local, {"show", "-s", "--format=%P", "HEAD"}), head + ' ' + f.target);
    QCOMPARE(runGit(f.local, {"show", "HEAD:side.txt"}), QByteArray("side bytes"));
    QCOMPARE(runGit(f.local, {"show", "HEAD:server.txt"}), QByteArray("server bytes"));
    QCOMPARE(runGit(f.local, {"status", "--porcelain"}), QByteArray());
    QCOMPARE(runGit(f.bare, {"rev-parse", "refs/heads/main"}), f.target);
  }
  void repeatedPatchIsAmbiguous() {
    Fixture f;
    runGit(f.server, {"revert", "--no-edit", "HEAD"});
    runGit(f.server, {"cherry-pick", QString::fromLatin1(f.old)});
    runGit(f.server, {"push", "--force", "origin", "main"}); runGit(f.local, {"fetch", "origin"});
    const auto plan = git::PullRebase::inspect(f.local); QVERIFY(plan.diverged); QVERIFY(!plan.offered()); QVERIFY(plan.fallback.contains("ambiguous"));
    QCOMPARE(runGit(f.local, {"rev-parse", "HEAD"}), f.old);
  }
};
TEST_MAIN(TestPullRebase)
#include "PullRebase.moc"
