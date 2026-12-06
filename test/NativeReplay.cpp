// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/NativeReplay.h"
#include "git/ConflictSolverState.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/NativeReplayDialog.h"
#include <QCheckBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QPointer>
#include <QTimer>
#include <QMessageBox>
#include <QClipboard>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScopeGuard>
#include <QMap>
#include <QSet>
#include <QJsonDocument>
#include <QJsonObject>

class TestNativeReplay : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args, bool failure = false) {
    QProcess p; p.start("git", QStringList{"-C", root} + args); if (!p.waitForFinished(30000) || (!failure && p.exitCode())) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData()); return p.readAllStandardOutput();
  }
  static void write(const QString &root, const QString &name, const QByteArray &bytes) { QFile f(QDir(root).filePath(name)); if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) qFatal("Fixture write failed"); }
  static QString commit(const QString &root, const QString &message, const QString &author = {}, const QString &date = {}) {
    git(root, {"add", "."}); QStringList args{"-C", root, "-c", "commit.gpgsign=false", "commit", "-m", message}; if (!author.isEmpty()) args << "--author" << author;
    QProcess p; auto env = QProcessEnvironment::systemEnvironment(); if (!date.isEmpty()) env.insert("GIT_COMMITTER_DATE", date); p.setProcessEnvironment(env); p.start("git", args);
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture commit failed: %s", p.readAllStandardError().constData());
    return QString::fromLatin1(git(root, {"rev-parse", "HEAD"}).trimmed());
  }
  static QStringList ids(const git::NativeReplayState &s) { QStringList result; for (const auto &entry : s.entries) result << entry.id; return result; }
  struct Fixture { QString root, base, one, two, three, target; };
  struct MixedFixture { QString root, base, ordinary, merge, tail, secondParent; };
  static MixedFixture mixedFixture(Test::ScratchRepository &repo) {
    MixedFixture f; f.root = repo->workdir().path(); git(f.root, {"config", "commit.gpgsign", "false"});
    write(f.root, "base.txt", "base\n"); f.base = commit(f.root, "mixed base");
    write(f.root, "first.txt", "first\n"); f.ordinary = commit(f.root, "ordinary before merge");
    git(f.root, {"checkout", "-b", "mixed-left"}); write(f.root, "merge.txt", "merge source\n"); commit(f.root, "left parent");
    git(f.root, {"checkout", "-b", "mixed-right", f.ordinary}); write(f.root, "right.txt", "right parent\n"); f.secondParent = commit(f.root, "right parent");
    git(f.root, {"checkout", "mixed-left"}); git(f.root, {"merge", "--no-ff", "--no-edit", "mixed-right"}); f.merge = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed());
    write(f.root, "tail.txt", "tail source\n"); f.tail = commit(f.root, "ordinary after merge");
    git(f.root, {"checkout", "-b", "mixed-target", f.base}); return f;
  }
  static Fixture sequence(Test::ScratchRepository &repo, bool conflict) {
    Fixture f; f.root = repo->workdir().path();
    git(f.root, {"config", "commit.gpgsign", "false"}); git(f.root, {"config", "user.name", "Current User"}); git(f.root, {"config", "user.email", "current@example.invalid"});
    write(f.root, "conflict.txt", "base\n"); f.base = commit(f.root, "base");
    git(f.root, {"checkout", "-b", "source"});
    write(f.root, "first.txt", "first\n"); f.one = commit(f.root, "first", "Source Author <source@example.invalid>", "2003-01-01T12:00:00+0000");
    write(f.root, "conflict.txt", "source change\n"); f.two = commit(f.root, "second", "Source Author <source@example.invalid>", "2001-01-01T12:00:00+0000");
    write(f.root, "third.txt", "third\n"); f.three = commit(f.root, "third", "Source Author <source@example.invalid>", "2002-01-01T12:00:00+0000");
    git(f.root, {"checkout", "-b", "target", f.base});
    if (conflict) { write(f.root, "conflict.txt", "target change\n"); f.target = commit(f.root, "target"); } else f.target = f.base;
    // Source timestamps deliberately run backwards: ordering must use topology.
    git(f.root, {"config", "push.default", "current"});
    return f;
  }
private slots:
  void mixedMainlineTwoRunsExactPerEntryChoices_data() {
    QTest::addColumn<bool>("noCommit"); QTest::addColumn<bool>("linked"); QTest::addColumn<bool>("reverting");
    QTest::newRow("normal") << false << false << false; QTest::newRow("no-commit") << true << false << false;
    QTest::newRow("linked-normal") << false << true << false; QTest::newRow("linked-no-commit") << true << true << false;
    QTest::newRow("revert") << false << false << true; QTest::newRow("linked-revert") << false << true << true;
  }
  void mixedMainlineTwoRunsExactPerEntryChoices() {
    QFETCH(bool, noCommit); QFETCH(bool, linked); QFETCH(bool, reverting); Test::ScratchRepository repo; const auto f = mixedFixture(repo);
    QString root = f.root; QTemporaryDir linkedDir;
    if (linked) { git(root, {"worktree", "add", "-b", "mixed-linked", linkedDir.path(), reverting ? f.tail : f.base}); root = linkedDir.path(); }
    else if (reverting) git(root, {"checkout", "mixed-left"});
    const auto before = git(root, {"rev-parse", "HEAD"});
    const auto review = git::NativeReplay::inspect(root, reverting, {f.tail, f.merge, f.ordinary}); QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    auto result = git::NativeReplay::start(review, ids(review), 2, noCommit); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    const QString source = noCommit ? ":" : "HEAD:";
    if (reverting) { QCOMPARE(git(root, {"show", source + "right.txt"}), QByteArray("right parent\n")); QVERIFY(!QFileInfo::exists(QDir(root).filePath("first.txt"))); QVERIFY(!QFileInfo::exists(QDir(root).filePath("merge.txt"))); QVERIFY(!QFileInfo::exists(QDir(root).filePath("tail.txt"))); }
    else { QCOMPARE(git(root, {"show", source + "first.txt"}), QByteArray("first\n")); QCOMPARE(git(root, {"show", source + "merge.txt"}), QByteArray("merge source\n")); QCOMPARE(git(root, {"show", source + "tail.txt"}), QByteArray("tail source\n")); QVERIFY(!QFileInfo::exists(QDir(root).filePath("right.txt"))); }
    if (noCommit) { QCOMPARE(git(root, {"rev-parse", "HEAD"}), before); QVERIFY(!git(root, {"diff", "--cached", "--name-only"}).isEmpty()); }
    QVERIFY(git(root, {"diff", "--name-only"}).isEmpty());
  }
  void mixedSegmentsRecoverRepeatedConflicts_data() {
    QTest::addColumn<bool>("noCommit"); QTest::addColumn<bool>("abort"); QTest::addColumn<bool>("linked");
    QTest::newRow("normal-continue") << false << false << false; QTest::newRow("normal-abort") << false << true << false;
    QTest::newRow("no-commit-continue") << true << false << false; QTest::newRow("no-commit-abort") << true << true << false;
    QTest::newRow("linked-continue") << false << false << true; QTest::newRow("linked-no-commit-abort") << true << true << true;
  }
  void mixedSegmentsRecoverRepeatedConflicts() {
    QFETCH(bool, noCommit); QFETCH(bool, abort); QFETCH(bool, linked); Test::ScratchRepository repo; const auto f = mixedFixture(repo);
    QString root = f.root; QTemporaryDir linkedDir;
    if (linked) { git(root, {"worktree", "add", "-b", "mixed-conflict-linked", linkedDir.path(), f.base}); root = linkedDir.path(); }
    write(root, "merge.txt", "target merge\n"); write(root, "tail.txt", "target tail\n"); const auto original = commit(root, "two target conflicts");
    auto review = git::NativeReplay::inspect(root, false, {f.ordinary, f.merge, f.tail}); auto result = git::NativeReplay::start(review, ids(review), 2, noCommit);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts); QVERIFY(result.state.segmented); QCOMPARE(result.state.segment, QStringList{f.merge}); QCOMPARE(result.state.remaining, QStringList{f.tail}); QCOMPARE(result.state.segmentMainline, 2);
    auto reopened = git::NativeReplay::inspect(root); QCOMPARE(reopened.originalHead, original); QCOMPARE(reopened.entries[0].mainline, 0); QCOMPARE(reopened.entries[1].mainline, 2); QCOMPARE(reopened.entries[2].mainline, 0);
    git::ConflictSolverSnapshot sources; QVERIFY(git::ConflictSolverState::load(root, "merge.txt", sources).isEmpty()); QVERIFY2(sources.theirsLabel.contains(f.merge.left(7)), qPrintable(sources.theirsLabel));
    write(root, "merge.txt", "resolved merge\n"); git(root, {"add", "merge.txt"}); result = git::NativeReplay::resume(git::NativeReplay::inspect(root), git::NativeReplay::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts); QCOMPARE(result.state.segment, QStringList{f.tail}); QCOMPARE(result.state.originalHead, original);
    QVERIFY(git::ConflictSolverState::load(root, "tail.txt", sources).isEmpty()); QVERIFY2(sources.theirsLabel.contains(f.tail.left(7)), qPrintable(sources.theirsLabel));
    if (!abort) { write(root, "tail.txt", "resolved tail\n"); git(root, {"add", "tail.txt"}); }
    result = git::NativeReplay::resume(git::NativeReplay::inspect(root), abort ? git::NativeReplay::Abort : git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    if (abort) { QCOMPARE(QString::fromLatin1(git(root, {"rev-parse", "HEAD"}).trimmed()), original); QVERIFY(!QFileInfo::exists(QDir(root).filePath("first.txt"))); QCOMPARE(git(root, {"show", ":merge.txt"}), QByteArray("target merge\n")); QCOMPARE(git(root, {"show", ":tail.txt"}), QByteArray("target tail\n")); }
    else { const QString source = noCommit ? ":" : "HEAD:"; QCOMPARE(git(root, {"show", source + "first.txt"}), QByteArray("first\n")); QCOMPARE(git(root, {"show", source + "merge.txt"}), QByteArray("resolved merge\n")); QCOMPARE(git(root, {"show", source + "tail.txt"}), QByteArray("resolved tail\n")); if (noCommit) QCOMPARE(QString::fromLatin1(git(root, {"rev-parse", "HEAD"}).trimmed()), original); }
  }
  void mixedSegmentSkipProtectsEarlierNewStaging_data() { QTest::addColumn<bool>("linked"); QTest::newRow("current") << false; QTest::newRow("linked") << true; }
  void mixedSegmentSkipProtectsEarlierNewStaging() {
    QFETCH(bool, linked); Test::ScratchRepository repo; const auto f = mixedFixture(repo); QString root = f.root; QTemporaryDir linkedDir;
    if (linked) { git(root, {"worktree", "add", "-b", "mixed-skip-linked", linkedDir.path(), f.base}); root = linkedDir.path(); }
    write(root, "merge.txt", "target merge\n"); commit(root, "target merge collision");
    const auto review = git::NativeReplay::inspect(root, false, {f.ordinary, f.merge, f.tail}); auto result = git::NativeReplay::start(review, ids(review), 2, false); QVERIFY(result.state.conflicts);
    write(root, "merge.txt", "staged current resolution\n"); write(root, "first.txt", "new staged previous-segment edit\n"); git(root, {"add", "merge.txt", "first.txt"});
    auto readFile = [&](const QString &path) { QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll(); };
    const auto indexPath = QDir(result.state.gitdir).filePath("index"); const auto rawIndex = readFile(indexPath), firstBytes = readFile(QDir(root).filePath("first.txt")), head = git(root, {"rev-parse", "HEAD"});
    for (auto action : {git::NativeReplay::Continue, git::NativeReplay::Skip, git::NativeReplay::Abort}) {
      result = git::NativeReplay::resume(git::NativeReplay::inspect(root), action); QVERIFY(!result.ok()); QCOMPARE(readFile(indexPath), rawIndex); QCOMPARE(readFile(QDir(root).filePath("first.txt")), firstBytes); QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
    }
    write(root, "preserved-first", firstBytes); git(root, {"reset", "HEAD", "--", "first.txt"}); write(root, "first.txt", "first\n");
    result = git::NativeReplay::resume(git::NativeReplay::inspect(root), git::NativeReplay::Skip); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(root, {"show", "HEAD:first.txt"}), QByteArray("first\n")); QCOMPARE(git(root, {"show", "HEAD:merge.txt"}), QByteArray("target merge\n")); QCOMPARE(git(root, {"show", "HEAD:tail.txt"}), QByteArray("tail source\n")); QCOMPARE(readFile(QDir(root).filePath("preserved-first")), firstBytes);
  }
  void mixedEmptyCurrentStepCanSkip_data() {
    QTest::addColumn<bool>("emptyMerge"); QTest::addColumn<bool>("reverting"); QTest::addColumn<bool>("noCommit");
    QTest::newRow("ordinary-empty") << false << false << false; QTest::newRow("merge-empty") << true << false << false;
    QTest::newRow("revert-ordinary-empty") << false << true << false; QTest::newRow("revert-merge-empty") << true << true << false;
    QTest::newRow("no-commit-ordinary-empty") << false << false << true; QTest::newRow("no-commit-merge-empty") << true << false << true;
  }
  void mixedEmptyCurrentStepCanSkip() {
    QFETCH(bool, emptyMerge); QFETCH(bool, reverting); QFETCH(bool, noCommit); Test::ScratchRepository repo; const auto f = mixedFixture(repo);
    if (reverting) { git(f.root, {"checkout", "mixed-left"}); git(f.root, {"revert", "--no-edit", "--mainline", emptyMerge ? "2" : "1", emptyMerge ? f.merge : f.tail}); }
    else { write(f.root, emptyMerge ? "merge.txt" : "first.txt", emptyMerge ? "merge source\n" : "first\n"); commit(f.root, "already applied chosen step"); }
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    const auto review = git::NativeReplay::inspect(f.root, reverting, {f.ordinary, f.merge, f.tail}); auto result = git::NativeReplay::start(review, ids(review), 2, noCommit);
    if (noCommit) { QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); }
    else {
      QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(!result.state.conflicts);
      if (reverting) {
        QCOMPARE(result.state.segmentPhase, QString("empty")); QVERIFY(!result.state.canKeepCurrent);
        QFile index(QDir(result.state.gitdir).filePath("index")); QVERIFY(index.open(QIODevice::ReadOnly)); const auto beforeIndex = index.readAll(); index.close(); const auto beforeHead = git(f.root, {"rev-parse", "HEAD"});
        result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY(!result.ok()); QCOMPARE(result.state.segmentPhase, QString("empty"));
        QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), beforeIndex); index.close(); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), beforeHead);
      }
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Skip); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    }
    if (reverting) { QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("first.txt"))); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("merge.txt"))); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("tail.txt"))); QCOMPARE(git(f.root, {"show", "HEAD:right.txt"}), QByteArray("right parent\n")); }
    else { const QString source = noCommit ? ":" : "HEAD:"; QCOMPARE(git(f.root, {"show", source + "first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", source + "merge.txt"}), QByteArray("merge source\n")); QCOMPARE(git(f.root, {"show", source + "tail.txt"}), QByteArray("tail source\n")); }
  }
  void mixedSegmentPreparedRetryAndAmbiguousCompletion_data() { QTest::addColumn<bool>("ambiguous"); QTest::newRow("retry-unstarted-next-segment") << false; QTest::newRow("do-not-repeat-applied-segment") << true; }
  void mixedSegmentPreparedRetryAndAmbiguousCompletion() {
    QFETCH(bool, ambiguous); Test::ScratchRepository repo; const auto f = mixedFixture(repo); QTemporaryDir hooks;
    QFile hook(hooks.filePath("post-commit")); QVERIFY(hook.open(QIODevice::WriteOnly)); hook.write("#!/bin/sh\nif test \"$(git log -1 --format=%s)\" = 'ordinary before merge'; then\n  lock=$(git rev-parse --git-path index.lock) || exit 1\n  printf 'external test lock\\n' > \"$lock\"\nfi\n"); hook.close(); QVERIFY(hook.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::ExeOther));
    git(f.root, {"config", "core.hooksPath", hooks.path()});
    const auto review = git::NativeReplay::inspect(f.root, false, {f.ordinary, f.merge, f.tail}); auto result = git::NativeReplay::start(review, ids(review), 2, false);
    QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(result.state.segmented); QCOMPARE(result.state.segmentPhase, QString("ready")); QCOMPARE(result.state.segment, QStringList{f.merge});
    QVERIFY(QFile::remove(QDir(result.state.gitdir).filePath("index.lock"))); git(f.root, {"config", "--unset", "core.hooksPath"});
    if (ambiguous) {
      QFile owner(QDir(result.state.gitdir).filePath("git-manager-native-replay.json")); QVERIFY(owner.open(QIODevice::ReadOnly)); auto object = QJsonDocument::fromJson(owner.readAll()).object(); owner.close(); object["segmentPhase"] = "running";
      QVERIFY(owner.open(QIODevice::WriteOnly | QIODevice::Truncate)); owner.write(QJsonDocument(object).toJson()); owner.close();
      git(f.root, {"cherry-pick", "--no-edit", "--mainline", "2", f.merge});
      const auto head = git(f.root, {"rev-parse", "HEAD"}), index = git(f.root, {"ls-files", "--stage", "-z"}), refs = git(f.root, {"show-ref"});
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(result.state.canKeepCurrent);
      QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), index); QCOMPARE(git(f.root, {"show-ref"}), refs);
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::KeepCurrent); QVERIFY(result.ok()); QVERIFY(!result.state.active); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("tail.txt"))); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    } else {
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(f.root, {"show", "HEAD:first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", "HEAD:merge.txt"}), QByteArray("merge source\n")); QCOMPARE(git(f.root, {"show", "HEAD:tail.txt"}), QByteArray("tail source\n"));
    }
  }
  void mixedRevertConflictUsesReviewedSecondParentAndWholeAbort() {
    Test::ScratchRepository repo; const auto f = mixedFixture(repo); git(f.root, {"checkout", "mixed-left"}); write(f.root, "merge.txt", "later target merge edit\n"); const auto original = commit(f.root, "revert target edit");
    const auto review = git::NativeReplay::inspect(f.root, true, {f.ordinary, f.merge, f.tail}); auto result = git::NativeReplay::start(review, ids(review), 2, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts); QCOMPARE(result.state.segment, QStringList{f.merge});
    git::ConflictSolverSnapshot sources; QVERIFY(git::ConflictSolverState::load(f.root, "merge.txt", sources).isEmpty()); QVERIFY2(sources.theirsLabel.contains(f.secondParent.left(7)), qPrintable(sources.theirsLabel)); QVERIFY(sources.baseLabel.contains(f.merge.left(7)));
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active); QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), original); QCOMPARE(git(f.root, {"show", ":tail.txt"}), QByteArray("tail source\n")); QCOMPARE(git(f.root, {"show", ":merge.txt"}), QByteArray("later target merge edit\n"));
  }
  void unsentReviewFollowsExplicitNewSelection() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    repo->appConfig().setValue("autofetch.enable", false);
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = git(f.root, {"ls-files", "--stage", "-z"});
    QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView();
    auto review = view->openNativeReplay(false, {f.one});
    auto tree = review->findChild<QTreeWidget *>("ReplayCommits"); QCOMPARE(tree->topLevelItemCount(), 1); QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole).toString(), f.one);
    QCOMPARE(view->openNativeReplay(false, {f.two}), review);
    QCOMPARE(tree->topLevelItemCount(), 1); QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole).toString(), f.two);
    QCOMPARE(view->openNativeReplay(true, {f.two, f.three}), review);
    QCOMPARE(tree->topLevelItemCount(), 2); QCOMPARE(tree->topLevelItem(0)->data(0, Qt::UserRole).toString(), f.three); QCOMPARE(tree->topLevelItem(1)->data(0, Qt::UserRole).toString(), f.two);
    QVERIFY(review->windowTitle().contains("Revert"));
    review->activateWindow(); QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualItemRect(tree->topLevelItem(0)).center());
    tree->setFocus(); QTRY_VERIFY(tree->hasFocus());
    QTest::keyClick(tree, Qt::Key_A, Qt::ControlModifier); QCOMPARE(tree->selectedItems().size(), 2);
    QTest::keyClick(tree, Qt::Key_C, Qt::ControlModifier); QCOMPARE(QApplication::clipboard()->text(), f.three + '\n' + f.two);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), index); QVERIFY(!view->nativeReplayActive());
    QVERIFY(review->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void noCommitConflictReopensThroughRecoveryBarWithoutPush() {
    Test::ScratchRepository repo; const auto f = sequence(repo, true);
    QTemporaryDir remote; git(f.root, {"init", "--bare", remote.path()}); git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "--set-upstream", "origin", "target"}); const auto remoteBefore = git(remote.path(), {"show-ref"});
    repo->appConfig().setValue("autofetch.enable", false); repo->appConfig().setValue("autopush.enable", true);
    QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView();
    auto review = view->openNativeReplay(false, {f.one, f.two, f.three});
    QTest::mouseClick(review->findChild<QCheckBox *>("ReplayNoCommit"), Qt::LeftButton);
    QVERIFY(review->findChild<QCheckBox *>("ReplayNoCommit")->isChecked());
    QTest::mouseClick(review->findChild<QPushButton *>("ReplayStart"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(review->findChild<QPushButton *>("ReplayContinue")->isEnabled(), 30000);
    QVERIFY(git::NativeReplay::inspect(f.root).conflicts);
    // An active durable owner must never be rebound to another selection.
    QCOMPARE(view->openNativeReplay(false, {f.three}), review);
    QCOMPARE(review->findChild<QTreeWidget *>("ReplayCommits")->topLevelItemCount(), 3);
    QVERIFY(review->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); if (window) delete window;
    window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window)); view = window->currentView();
    QSignalSpy transfers(view, &RepoView::remoteOperationFinished);
    auto bar = view->findChild<QWidget *>("WorkspaceRecovery"); auto proceed = view->findChild<QPushButton *>("WorkspaceContinue"); auto abort = view->findChild<QPushButton *>("WorkspaceAbort");
    QVERIFY(bar && proceed && abort); QTRY_VERIFY(bar->isVisible()); QVERIFY(proceed->isVisible()); QVERIFY(!proceed->isEnabled()); QVERIFY(abort->isVisible() && abort->isEnabled());
    write(f.root, "conflict.txt", "UI resumed no-commit resolution\n"); git(f.root, {"add", "conflict.txt"}); Test::refresh(view, true);
    QTRY_VERIFY(proceed->isEnabled()); QTest::mouseClick(proceed, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(!view->nativeReplayActive(), 30000); QTRY_VERIFY(!bar->isVisible());
    QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.target);
    QCOMPARE(git(f.root, {"show", ":first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", ":third.txt"}), QByteArray("third\n")); QCOMPARE(git(f.root, {"show", ":conflict.txt"}), QByteArray("UI resumed no-commit resolution\n"));
    QVERIFY(git(f.root, {"diff", "--name-only"}).isEmpty()); QVERIFY(!git(f.root, {"diff", "--cached", "--name-only"}).isEmpty()); QCOMPARE(transfers.count(), 0); QCOMPARE(git(remote.path(), {"show-ref"}), remoteBefore);
  }
  void orderAndDistinctRevertAuthor() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    QTemporaryDir remote; git(f.root, {"init", "--bare", remote.path()}); git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "--set-upstream", "origin", "target"});
    const auto remoteBefore = git(remote.path(), {"show-ref"});
    auto review = git::NativeReplay::inspect(f.root, false, {f.three, f.one, f.two}); QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    QCOMPARE(ids(review), (QStringList{f.one, f.two, f.three}));
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(f.root, {"log", "--reverse", "--format=%s", f.base + "..HEAD"}), QByteArray("first\nsecond\nthird\n"));
    QCOMPARE(git(f.root, {"log", "-1", "--format=%an <%ae>"}), QByteArray("Source Author <source@example.invalid>\n"));
    const auto picked = QString::fromLatin1(git(f.root, {"rev-list", "HEAD", "^" + f.base}).trimmed()).split('\n');
    review = git::NativeReplay::inspect(f.root, true, picked); QCOMPARE(ids(review), picked);
    result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(f.root, {"log", "-1", "--format=%an <%ae>"}), QByteArray("Current User <current@example.invalid>\n"));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD^{tree}"}), git(f.root, {"rev-parse", f.base + "^{tree}"}));
    QCOMPARE(git(remote.path(), {"show-ref"}), remoteBefore);
  }
  void middleConflictContinueOrAbort_data() { QTest::addColumn<bool>("abort"); QTest::newRow("continue") << false; QTest::newRow("abort") << true; }
  void middleConflictContinueOrAbort() {
    QFETCH(bool, abort); Test::ScratchRepository repo; const auto f = sequence(repo, true);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active); QVERIFY(result.state.conflicts); QVERIFY(result.state.sequencer);
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("third.txt")));
    // Reopen reconstructs ownership from durable state, without GUI handles.
    auto reopened = git::NativeReplay::inspect(f.root); QVERIFY(reopened.active); QCOMPARE(reopened.originalHead, f.target);
    if (!abort) { write(f.root, "conflict.txt", "resolved\n"); git(f.root, {"add", "conflict.txt"}); reopened = git::NativeReplay::inspect(f.root); }
    result = git::NativeReplay::resume(reopened, abort ? git::NativeReplay::Abort : git::NativeReplay::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    if (abort) { QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.target); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("first.txt"))); }
    else { QCOMPARE(git(f.root, {"show", "HEAD:conflict.txt"}), QByteArray("resolved\n")); QCOMPARE(git(f.root, {"show", "HEAD:third.txt"}), QByteArray("third\n")); QCOMPARE(git(f.root, {"log", "--reverse", "--format=%s", f.target + "..HEAD"}), QByteArray("first\nsecond\nthird\n")); }
  }
  void noCommitPreservesHeadAndIndex_data() { QTest::addColumn<bool>("conflict"); QTest::newRow("clean") << false; QTest::newRow("conflict-continue") << true; }
  void noCommitPreservesHeadAndIndex() {
    QFETCH(bool, conflict); Test::ScratchRepository repo; const auto f = sequence(repo, conflict);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, true); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    if (conflict) {
      QVERIFY(result.state.active); QVERIFY(result.state.noCommit); QVERIFY(result.state.conflicts);
      write(f.root, "conflict.txt", "resolved no commit\n"); git(f.root, {"add", "conflict.txt"});
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    }
    QVERIFY(!result.state.active); QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.target);
    QCOMPARE(git(f.root, {"show", ":first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", ":third.txt"}), QByteArray("third\n"));
    QVERIFY(!git(f.root, {"diff", "--cached", "--name-only"}).isEmpty()); QVERIFY(git(f.root, {"diff", "--name-only"}).isEmpty());
  }
  void revertMiddleConflictKeepsRemainingSteps() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    git(f.root, {"checkout", "source"}); write(f.root, "conflict.txt", "newer local edit\n"); commit(f.root, "later edit");
    auto review = git::NativeReplay::inspect(f.root, true, {f.one, f.three, f.two});
    QCOMPARE(ids(review), (QStringList{f.three, f.two, f.one}));
    auto result = git::NativeReplay::start(review, ids(review), 0, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active); QVERIFY(result.state.conflicts);
    QVERIFY(QFileInfo::exists(QDir(f.root).filePath("first.txt")));
    write(f.root, "conflict.txt", "chosen reverted content\n"); git(f.root, {"add", "conflict.txt"});
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("first.txt"))); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("third.txt")));
    QCOMPARE(git(f.root, {"show", "HEAD:conflict.txt"}), QByteArray("chosen reverted content\n"));
    QCOMPARE(git(f.root, {"log", "-1", "--format=%an <%ae>"}), QByteArray("Current User <current@example.invalid>\n"));
  }
  void noCommitAbortRestoresOriginalBatch() {
    Test::ScratchRepository repo; const auto f = sequence(repo, true);
    const auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, true); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts);
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.target);
    QVERIFY(git(f.root, {"status", "--porcelain=v1", "--untracked-files=no"}).isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("first.txt")));
  }
  void noCommitPreparedContinuationReopensSafely_data() {
    QTest::addColumn<bool>("ambiguous"); QTest::newRow("failed-remaining-start-retry") << false; QTest::newRow("applied-before-checkpoint-update-refuses-repeat") << true;
  }
  void noCommitSecondPortionConflictRetainsWholeOwner_data() { QTest::addColumn<bool>("abort"); QTest::newRow("continue-last-conflict") << false; QTest::newRow("abort-whole-batch") << true; }
  void noCommitSecondPortionConflictRetainsWholeOwner() {
    QFETCH(bool, abort); Test::ScratchRepository repo; const auto f = sequence(repo, true);
    write(f.root, "third.txt", "target third\n"); const auto original = commit(f.root, "target third collision");
    const auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, true); QVERIFY(result.state.conflicts);
    write(f.root, "conflict.txt", "first chosen resolution\n"); git(f.root, {"add", "conflict.txt"});
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts); QVERIFY(result.state.active); QCOMPARE(result.state.originalHead, original);
    git::ConflictSolverSnapshot sources; QVERIFY(git::ConflictSolverState::load(f.root, "third.txt", sources).isEmpty()); QVERIFY2(sources.theirsLabel.contains(f.three.left(7)), qPrintable(sources.theirsLabel));
    if (!abort) { write(f.root, "third.txt", "second chosen resolution\n"); git(f.root, {"add", "third.txt"}); }
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), abort ? git::NativeReplay::Abort : git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), original);
    if (abort) { QVERIFY(git(f.root, {"status", "--porcelain=v1", "--untracked-files=no"}).isEmpty()); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("first.txt"))); }
    else { QCOMPARE(git(f.root, {"show", ":first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", ":conflict.txt"}), QByteArray("first chosen resolution\n")); QCOMPARE(git(f.root, {"show", ":third.txt"}), QByteArray("second chosen resolution\n")); }
  }
  void emptyCommitCanSkipAndFinishBatch_data() {
    QTest::addColumn<bool>("reverting"); QTest::addColumn<bool>("middle");
    QTest::newRow("cherry-pick-empty-first") << false << false; QTest::newRow("cherry-pick-empty-middle") << false << true;
    QTest::newRow("revert-empty-first") << true << false; QTest::newRow("revert-empty-middle") << true << true;
  }
  void emptyCommitCanSkipAndFinishBatch() {
    QFETCH(bool, reverting); QFETCH(bool, middle); Test::ScratchRepository repo; const auto f = sequence(repo, false);
    if (reverting) git(f.root, {"checkout", "source"});
    const auto empty = middle ? f.two : reverting ? f.three : f.one;
    git(f.root, {reverting ? "revert" : "cherry-pick", "--no-edit", empty});
    const auto review = git::NativeReplay::inspect(f.root, reverting, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false);
    QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(!result.state.conflicts);
    const auto reopened = git::NativeReplay::inspect(f.root); QVERIFY(reopened.active);
    if (!reverting && !middle) {
      repo->appConfig().setValue("autofetch.enable", false);
      QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
      const auto cleanup = qScopeGuard([&] { if (window) delete window; });
      auto dialog = window->currentView()->openNativeReplay(); auto skip = dialog->findChild<QPushButton *>("ReplaySkip"); QVERIFY(skip->isVisible() && skip->isEnabled());
      auto answer = [](QMessageBox::StandardButton button) { QTimer::singleShot(0, [button] { auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()); if (box && box->button(button)) box->button(button)->click(); }); };
      const auto before = git(f.root, {"rev-parse", "HEAD"}); answer(QMessageBox::Cancel); QTest::mouseClick(skip, Qt::LeftButton); QVERIFY(window->currentView()->nativeReplayActive()); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), before);
      answer(QMessageBox::Yes); QTest::mouseClick(skip, Qt::LeftButton); QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->nativeReplayActive(), 30000);
    } else {
      result = git::NativeReplay::resume(reopened, git::NativeReplay::Skip); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    }
    QCOMPARE(git(f.root, {"rev-parse", "HEAD^{tree}"}), git(f.root, {"rev-parse", (reverting ? f.base : f.three) + "^{tree}"}));
  }
  void noCommitPreparedContinuationReopensSafely() {
    QFETCH(bool, ambiguous); Test::ScratchRepository repo; const auto f = sequence(repo, true);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, true); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts);
    write(f.root, "conflict.txt", "durable chosen resolution\n"); git(f.root, {"add", "conflict.txt"});
    QFile lock(QDir(result.state.gitdir).filePath("index.lock")); QVERIFY(lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)); lock.write("external lock"); lock.close();
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue);
    QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(!result.state.sequencer);
    QCOMPARE(git(f.root, {"show", ":first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", ":conflict.txt"}), QByteArray("durable chosen resolution\n"));
    QVERIFY(lock.remove());
    if (ambiguous) {
      // Model process interruption after Git applied the pending command but
      // before the application's successful completion checkpoint was saved.
      git(f.root, {"cherry-pick", "--no-commit", f.three});
      const auto staged = git(f.root, {"ls-files", "--stage", "-z"});
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY(!result.ok()); QVERIFY(result.state.active);
      QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), staged);
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QVERIFY(git(f.root, {"status", "--porcelain=v1", "--untracked-files=no"}).isEmpty());
    } else {
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(f.root, {"show", ":first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", ":conflict.txt"}), QByteArray("durable chosen resolution\n")); QCOMPARE(git(f.root, {"show", ":third.txt"}), QByteArray("third\n"));
      QVERIFY(git(f.root, {"diff", "--name-only"}).isEmpty());
    }
    QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.target);
  }
  void protectsHiddenFilesAndIgnoredCollisions() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    git(f.root, {"update-index", "--assume-unchanged", "conflict.txt"}); write(f.root, "conflict.txt", "hidden bytes\n");
    review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(!result.ok());
    QCOMPARE(git(f.root, {"show", ":conflict.txt"}), QByteArray("base\n")); QVERIFY(!git::NativeReplay::isActive(f.root));
    git(f.root, {"update-index", "--no-assume-unchanged", "conflict.txt"});
    git(f.root, {"update-index", "--skip-worktree", "conflict.txt"});
    review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(!result.ok()); QVERIFY(!git::NativeReplay::isActive(f.root));
    QFile hidden(QDir(f.root).filePath("conflict.txt")); QVERIFY(hidden.open(QIODevice::ReadOnly)); QCOMPARE(hidden.readAll(), QByteArray("hidden bytes\n")); hidden.close();
    git(f.root, {"update-index", "--no-skip-worktree", "conflict.txt"}); write(f.root, "conflict.txt", "base\n");
    write(f.root, ".git/info/exclude", "first.txt\nbuild/\n"); write(f.root, "first.txt", "ignored private bytes\n");
    review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(!result.ok()); QVERIFY(!git::NativeReplay::isActive(f.root));
    QFile file(QDir(f.root).filePath("first.txt")); QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("ignored private bytes\n")); file.close(); QVERIFY(file.remove());
    QVERIFY(QDir(f.root).mkpath("build")); write(f.root, "build/cache", "unrelated ignored cache\n");
    review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QFile cache(QDir(f.root).filePath("build/cache")); QVERIFY(cache.open(QIODevice::ReadOnly)); QCOMPARE(cache.readAll(), QByteArray("unrelated ignored cache\n"));
  }
  void abortRefusesNewUnrelatedStaging() {
    Test::ScratchRepository repo; const auto f = sequence(repo, true);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(result.state.conflicts);
    write(f.root, "outside.txt", "new unrelated staged contents\n"); git(f.root, {"add", "outside.txt"});
    const auto index = git(f.root, {"ls-files", "--stage", "-z"}); const auto head = git(f.root, {"rev-parse", "HEAD"});
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort); QVERIFY(!result.ok());
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), index); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"show", ":outside.txt"}), QByteArray("new unrelated staged contents\n"));
    git(f.root, {"reset", "HEAD", "--", "outside.txt"});
    // Its preserved untracked Working file is unrelated to the Abort tree.
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QFile outside(QDir(f.root).filePath("outside.txt")); QVERIFY(outside.open(QIODevice::ReadOnly)); QCOMPARE(outside.readAll(), QByteArray("new unrelated staged contents\n"));
  }
  void normalRecoveryProtectsNewStagingOnEarlierCompletedPath() {
    Test::ScratchRepository repo; const auto f = sequence(repo, true);
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(result.state.conflicts);
    // A is already committed. B is the current conflict, and C remains queued.
    write(f.root, "conflict.txt", "chosen B resolution\n"); git(f.root, {"add", "conflict.txt"});
    write(f.root, "first.txt", "new staged edit to completed A\n"); git(f.root, {"add", "first.txt"});
    auto readFile = [&](const QString &name) { QFile file(QDir(f.root).filePath(name)); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll(); };
    const auto rawIndex = readFile(".git/index"), working = readFile("first.txt"), head = git(f.root, {"rev-parse", "HEAD"});
    for (auto action : {git::NativeReplay::Continue, git::NativeReplay::Skip, git::NativeReplay::Abort}) {
      result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), action); QVERIFY(!result.ok()); QVERIFY(result.state.active);
      QCOMPARE(readFile(".git/index"), rawIndex); QCOMPARE(readFile("first.txt"), working); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    }
    // Preserve the new content explicitly, then remove only that extra delta.
    write(f.root, "preserved-first.txt", working); git(f.root, {"reset", "HEAD", "--", "first.txt"});
    const auto unstagedIndex = readFile(".git/index");
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Skip); QVERIFY(!result.ok()); QVERIFY(result.state.active);
    QCOMPARE(readFile(".git/index"), unstagedIndex); QCOMPARE(readFile("first.txt"), working); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    write(f.root, "first.txt", "first\n");
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Skip); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(f.root, {"show", "HEAD:first.txt"}), QByteArray("first\n")); QCOMPARE(git(f.root, {"show", "HEAD:third.txt"}), QByteArray("third\n")); QCOMPARE(git(f.root, {"show", "HEAD:conflict.txt"}), QByteArray("target change\n"));
    QCOMPARE(readFile("preserved-first.txt"), working);
  }
  void externalNativeCompletionCanCloseOnlyRecoveryRecord_data() {
    QTest::addColumn<bool>("externalAbort"); QTest::addColumn<bool>("clearViaAbort");
    QTest::newRow("external-abort-explicit-keep") << true << false;
    QTest::newRow("external-abort-checked-abort-clear") << true << true;
    QTest::newRow("external-continue-explicit-keep") << false << false;
  }
  void externalNativeCompletionCanCloseOnlyRecoveryRecord() {
    QFETCH(bool, externalAbort); QFETCH(bool, clearViaAbort); Test::ScratchRepository repo; const auto f = sequence(repo, true);
    const auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(result.state.conflicts);
    if (externalAbort) git(f.root, {"cherry-pick", "--abort"});
    else { write(f.root, "conflict.txt", "externally resolved\n"); git(f.root, {"add", "conflict.txt"}); git(f.root, {"-c", "core.editor=true", "cherry-pick", "--continue"}); }
    auto readFile = [&](const QString &name) { QFile file(QDir(f.root).filePath(name)); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll(); };
    write(f.root, "untracked-kept", "private untracked bytes\n");
    auto rawIndex = readFile(".git/index"); const auto working = readFile("conflict.txt"), refs = git(f.root, {"show-ref"}), head = git(f.root, {"rev-parse", "HEAD"});
    auto reopened = git::NativeReplay::inspect(f.root); QVERIFY(reopened.active); QVERIFY(reopened.canKeepCurrent); QVERIFY(!reopened.conflicts && !reopened.sequencer);
    if (!externalAbort) {
      repo->appConfig().setValue("autofetch.enable", false);
      QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window)); const auto cleanup = qScopeGuard([&] { if (window) delete window; });
      QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000); rawIndex = readFile(".git/index");
      auto dialog = window->currentView()->openNativeReplay(); auto keep = dialog->findChild<QPushButton *>("ReplayKeepCurrent"); QVERIFY(keep->isVisible() && keep->isEnabled());
      auto answer = [](QMessageBox::StandardButton button) { QTimer::singleShot(0, [button] { auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()); if (box && box->button(button)) box->button(button)->click(); }); };
      answer(QMessageBox::Cancel); QTest::mouseClick(keep, Qt::LeftButton); QVERIFY(window->currentView()->nativeReplayActive());
      answer(QMessageBox::Yes); QTest::mouseClick(keep, Qt::LeftButton); QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->nativeReplayActive(), 30000);
    } else { result = git::NativeReplay::resume(reopened, clearViaAbort ? git::NativeReplay::Abort : git::NativeReplay::KeepCurrent); QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY(!result.state.active); }
    QCOMPARE(readFile(".git/index"), rawIndex); QCOMPARE(readFile("conflict.txt"), working); QCOMPARE(readFile("untracked-kept"), QByteArray("private untracked bytes\n")); QCOMPARE(git(f.root, {"show-ref"}), refs); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
  }
  void keepCurrentRefusesNativeAndPreparedCheckpoints() {
    Test::ScratchRepository repo; const auto f = sequence(repo, true); auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three});
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(result.state.conflicts);
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::KeepCurrent); QVERIFY(!result.ok()); QVERIFY(git::NativeReplay::isActive(f.root));
    write(f.root, "conflict.txt", "staged native resolution\n"); git(f.root, {"add", "conflict.txt"});
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::KeepCurrent); QVERIFY(!result.ok()); QVERIFY(git::NativeReplay::isActive(f.root));
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Abort); QVERIFY(result.ok());
    review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); result = git::NativeReplay::start(review, ids(review), 0, true); QVERIFY(result.state.conflicts);
    write(f.root, "conflict.txt", "prepared native resolution\n"); git(f.root, {"add", "conflict.txt"}); QFile lock(QDir(result.state.gitdir).filePath("index.lock")); QVERIFY(lock.open(QIODevice::WriteOnly | QIODevice::NewOnly)); lock.close();
    result = git::NativeReplay::resume(git::NativeReplay::inspect(f.root), git::NativeReplay::Continue); QVERIFY(!result.ok()); QVERIFY(result.state.active); QVERIFY(!result.state.sequencer); QVERIFY(lock.remove());
    const auto prepared = git::NativeReplay::inspect(f.root); QVERIFY(!prepared.canKeepCurrent);
    result = git::NativeReplay::resume(prepared, git::NativeReplay::KeepCurrent); QVERIFY(!result.ok()); QVERIFY(git::NativeReplay::isActive(f.root));
  }
  void ignoresForeignGitEnvironmentAndSeparatesDiagnostics() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    Test::ScratchRepository other; const auto otherRoot = other->workdir().path(); write(otherRoot, "sentinel.txt", "other repository\n"); const auto otherHead = commit(otherRoot, "other");
    const QByteArray keys[]{"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE", "GIT_PREFIX", "GIT_TRACE"};
    QMap<QByteArray, QByteArray> saved; QSet<QByteArray> present;
    for (const auto &key : keys) { saved[key] = qgetenv(key); if (qEnvironmentVariableIsSet(key.constData())) present.insert(key); }
    auto restore = [&] { for (const auto &key : keys) { if (present.contains(key)) qputenv(key.constData(), saved[key]); else qunsetenv(key.constData()); } };
    const auto cleanup = qScopeGuard(restore);
    qputenv("GIT_DIR", QDir(otherRoot).filePath(".git").toUtf8()); qputenv("GIT_COMMON_DIR", QDir(otherRoot).filePath(".git").toUtf8());
    qputenv("GIT_WORK_TREE", otherRoot.toUtf8()); qputenv("GIT_INDEX_FILE", QDir(otherRoot).filePath(".git/index").toUtf8()); qputenv("GIT_PREFIX", "foreign-prefix/"); qputenv("GIT_TRACE", "1");
    auto review = git::NativeReplay::inspect(f.root, false, {f.one, f.two, f.three}); QVERIFY2(review.error.isEmpty(), qPrintable(review.error)); QCOMPARE(ids(review), (QStringList{f.one, f.two, f.three}));
    auto result = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    restore();
    QCOMPARE(QString::fromLatin1(git(otherRoot, {"rev-parse", "HEAD"}).trimmed()), otherHead);
    QCOMPARE(git(f.root, {"show", "HEAD:third.txt"}), QByteArray("third\n"));
  }
  void mergeMainlineAndPreflight() {
    Test::ScratchRepository repo; const auto f = sequence(repo, false);
    git(f.root, {"checkout", "source"}); git(f.root, {"checkout", "-b", "side", f.base}); write(f.root, "side.txt", "side\n"); commit(f.root, "side");
    git(f.root, {"checkout", "source"}); git(f.root, {"merge", "--no-ff", "--no-edit", "side"}); const auto merge = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed());
    git(f.root, {"checkout", "target"});
    auto review = git::NativeReplay::inspect(f.root, false, {merge}); QCOMPARE(review.entries.first().parents.size(), 2);
    auto rejected = git::NativeReplay::start(review, ids(review), 0, false); QVERIFY(!rejected.ok()); QCOMPARE(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}).trimmed()), f.base);
    auto result = git::NativeReplay::start(review, ids(review), 2, false); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(f.root, {"show", "HEAD:first.txt"}), QByteArray("first\n")); QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("side.txt")));
  }
};
TEST_MAIN(TestNativeReplay)
#include "NativeReplay.moc"
