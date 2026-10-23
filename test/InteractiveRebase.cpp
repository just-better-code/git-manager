// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/InteractiveRebase.h"
#include "ui/InteractiveRebaseDialog.h"
#include <QComboBox>
#include <QFile>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTreeWidget>
#include <QUrl>

class TestInteractiveRebase : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", root} + args); process.closeWriteChannel();
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &root, const QString &name, const QByteArray &bytes) {
    QFile file(QDir(root).filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &root, const QString &name) {
    QFile file(QDir(root).filePath(name)); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static QString commit(const QString &root, const QString &name, const QByteArray &bytes, const QString &message) {
    write(root, name, bytes); git(root, {"add", name}); git(root, {"commit", "-m", message});
    return QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
  }
  static QString init(const QString &root) {
    QDir().mkpath(root); git(root, {"init", "-b", "main"});
    git(root, {"config", "user.name", "Interactive Test"}); git(root, {"config", "user.email", "interactive@example.invalid"});
    git(root, {"config", "commit.gpgsign", "false"}); git(root, {"config", "core.autocrlf", "false"});
    return commit(root, "base.txt", "base\n", "Root");
  }
private slots:
  void rootRewordReorderSquashFixupDropPreserveExactTreesAndNeverExecuteMessages() {
    QTemporaryDir directory; const auto root = directory.filePath("space ' repository");
    const auto first = init(root);
    commit(root, "alpha", "alpha\n", "Alpha"); commit(root, "beta", "beta\n", "Beta");
    commit(root, "gamma", "gamma\n", "Gamma"); commit(root, "delta", "delta\n", "Delta");
    commit(root, "epsilon", "epsilon\n", "Epsilon");
    const auto originalHead = git(root, {"rev-parse", "HEAD"});
    git(root, {"update-ref", "refs/remotes/offline/main", QString::fromLatin1(originalHead)});
    write(root, "untracked", QByteArray("untracked\0bytes\r\n", 17));
    const auto plan = git::InteractiveRebase::inspect(root, first);
    QVERIFY2(plan.ok(), qPrintable(plan.error)); QVERIFY(plan.plan.root && plan.plan.published);
    QCOMPARE(plan.plan.entries.size(), 6);
    auto entries = plan.plan.entries;
    entries[0].action = "reword"; entries[0].message = "Root $(touch should-not-exist)";
    entries[2].action = "squash"; entries[2].message = "Alpha Beta Epsilon combined";
    entries[4].action = "drop"; entries[5].action = "fixup";
    entries.move(3, 1); // Gamma before the Alpha/Beta group.
    entries.move(5, 4); // Epsilon is fixed up into the same group, before Drop.
    auto denied = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY(!denied.ok()); QCOMPARE(git(root, {"rev-parse", "HEAD"}), originalHead);
    const auto result = git::InteractiveRebase::start(plan.plan, entries, false, true);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(root, {"log", "--reverse", "--format=%s"}), QByteArray("Root $(touch should-not-exist)\nGamma\nAlpha Beta Epsilon combined"));
    for (const auto name : {"alpha", "beta", "gamma", "epsilon"}) QCOMPARE(read(root, name), QByteArray(name) + '\n');
    QVERIFY(!QFileInfo::exists(QDir(root).filePath("delta")));
    QVERIFY(!QFileInfo::exists(QDir(root).filePath("should-not-exist")));
    QCOMPARE(read(root, "untracked"), QByteArray("untracked\0bytes\r\n", 17));
    QCOMPARE(git(root, {"rev-parse", "refs/remotes/offline/main"}), originalHead);
    QVERIFY(!QFileInfo::exists(QDir(root).filePath(".git/git-manager/interactive-rebase")));
  }
  void editPauseIsGuiAmendableAndReopensBeforeContinue() {
    QTemporaryDir dir; init(dir.path());
    const auto one = commit(dir.path(), "one", "one\n", "One");
    commit(dir.path(), "two", "two\n", "Two");
    QPointer<InteractiveRebaseDialog> dialog = new InteractiveRebaseDialog(git::Repository::open(dir.path()), one);
    dialog->show(); QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto start = dialog->findChild<QPushButton *>("StartInteractiveRebase");
    QTRY_VERIFY_WITH_TIMEOUT(start->isVisible() && start->isEnabled(), 15000);
    auto tree = dialog->findChild<QTreeWidget *>("InteractiveRebasePlan");
    QCOMPARE(tree->topLevelItemCount(), 2);
    tree->setCurrentItem(tree->topLevelItem(1));
    dialog->findChild<QPushButton *>("InteractiveRebaseUp")->click();
    QCOMPARE(tree->topLevelItem(0)->text(1), QString("Two"));
    dialog->findChild<QPushButton *>("InteractiveRebaseDown")->click();
    tree->setCurrentItem(tree->topLevelItem(0));
    auto action = dialog->findChild<QComboBox *>("InteractiveRebaseAction"); action->setCurrentIndex(action->findData("edit"));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) { QVERIFY(QDir().mkpath(shots)); QVERIFY(dialog->grab().save(QDir(shots).filePath("interactive-rebase-plan.png"))); }
    start->click();
    auto amend = dialog->findChild<QPushButton *>("AmendInteractiveRebase");
    QTRY_VERIFY_WITH_TIMEOUT(amend->isVisible() && amend->isEnabled(), 15000);
    QVERIFY(git::InteractiveRebase::isActive(dir.path()));
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    write(dir.path(), "one", "one amended\n"); git(dir.path(), {"add", "one"});
    const auto paused = git::InteractiveRebase::status(dir.path());
    QVERIFY(paused.ok() && paused.state.active && paused.state.owned && paused.state.editPaused);
    dialog = new InteractiveRebaseDialog(git::Repository::open(dir.path())); dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    amend = dialog->findChild<QPushButton *>("AmendInteractiveRebase");
    QTRY_VERIFY_WITH_TIMEOUT(amend->isEnabled(), 15000);
    dialog->findChild<QPlainTextEdit *>("InteractiveRebaseMessage")->setPlainText("One amended");
    QSignalSpy changed(dialog, &InteractiveRebaseDialog::repositoryChanged);
    amend->click(); QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 15000);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("One amended"));
    QVERIFY(git::InteractiveRebase::isActive(dir.path()));
    const auto stale = git::InteractiveRebase::resume(paused.state, git::InteractiveRebase::Continue);
    QVERIFY(!stale.ok());
    if (!shots.isEmpty()) { QVERIFY(QDir().mkpath(shots)); QVERIFY(dialog->grab().save(QDir(shots).filePath("interactive-rebase-edit-pause.png"))); }
    auto next = dialog->findChild<QPushButton *>("ContinueInteractiveRebase"); QTRY_VERIFY(next->isEnabled()); next->click();
    QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 2, 15000);
    QVERIFY(!git::InteractiveRebase::isActive(dir.path()));
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), QByteArray("Root\nOne amended\nTwo"));
    QCOMPARE(read(dir.path(), "one"), QByteArray("one amended\n")); QCOMPARE(read(dir.path(), "two"), QByteArray("two\n"));
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void conflictResume_data() {
    QTest::addColumn<int>("operation");
    QTest::newRow("continue twice") << int(git::InteractiveRebase::Continue);
    QTest::newRow("skip") << int(git::InteractiveRebase::Skip);
    QTest::newRow("abort") << int(git::InteractiveRebase::Abort);
  }
  void conflictResume() {
    QFETCH(int, operation); QTemporaryDir dir; const auto base = init(dir.path());
    const auto one = commit(dir.path(), "base.txt", "one\n", "One");
    commit(dir.path(), "base.txt", "two\n", "Two");
    const auto original = git(dir.path(), {"rev-parse", "HEAD"});
    write(dir.path(), "untracked", "keep me\n");
    const auto plan = git::InteractiveRebase::inspect(dir.path(), one); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries.swapItemsAt(0, 1);
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active && result.state.conflicts);
    auto current = git::InteractiveRebase::status(dir.path()); QVERIFY(current.ok() && current.state.owned);
    if (operation == git::InteractiveRebase::Continue) {
      write(dir.path(), "base.txt", "first resolved\n"); git(dir.path(), {"add", "base.txt"});
      current = git::InteractiveRebase::status(dir.path()); QVERIFY(current.state.canEditMessage);
      result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue, "Resolved Two");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active && result.state.conflicts);
      write(dir.path(), "base.txt", "final resolved\n"); git(dir.path(), {"add", "base.txt"});
      current = git::InteractiveRebase::status(dir.path());
      result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output));
      QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s", base + "..HEAD"}), QByteArray("Resolved Two\nOne"));
      QCOMPARE(read(dir.path(), "base.txt"), QByteArray("final resolved\n"));
    } else {
      result = git::InteractiveRebase::resume(current.state, static_cast<git::InteractiveRebase::Action>(operation));
      QVERIFY2(result.ok(), qPrintable(result.error + result.output));
      if (operation == git::InteractiveRebase::Abort) { QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original); QCOMPARE(read(dir.path(), "base.txt"), QByteArray("two\n")); }
      else { QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s", base + "..HEAD"}), QByteArray("One")); QCOMPARE(read(dir.path(), "base.txt"), QByteArray("one\n")); }
    }
    QVERIFY(!git::InteractiveRebase::isActive(dir.path()));
    QCOMPARE(read(dir.path(), "untracked"), QByteArray("keep me\n")); QVERIFY(git(dir.path(), {"ls-files", "-u"}).isEmpty());
  }
  void mergeFlattenNeedsExplicitApprovalAndStaleOrDirtyPlansDoNotStart() {
    QTemporaryDir dir; const auto base = init(dir.path());
    const auto first = commit(dir.path(), "main-one", "one\n", "Main One");
    git(dir.path(), {"checkout", "-b", "side", base}); commit(dir.path(), "side", "side\n", "Side");
    git(dir.path(), {"checkout", "main"}); commit(dir.path(), "main-two", "two\n", "Main Two");
    git(dir.path(), {"merge", "--no-ff", "side", "-m", "Merge Side"});
    const auto original = git(dir.path(), {"rev-parse", "HEAD"});
    auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY2(plan.ok(), qPrintable(plan.error)); QVERIFY(plan.plan.containsMerges);
    auto denied = git::InteractiveRebase::start(plan.plan, plan.plan.entries, false, false);
    QVERIFY(!denied.ok()); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    auto invalid = plan.plan.entries; invalid[0].action = "squash";
    QVERIFY(!git::InteractiveRebase::start(plan.plan, invalid, true, false).ok());
    write(dir.path(), "main-one", "dirty\n"); QVERIFY(!git::InteractiveRebase::inspect(dir.path(), first).ok());
    QVERIFY(!git::InteractiveRebase::start(plan.plan, plan.plan.entries, true, false).ok());
    git(dir.path(), {"checkout", "--", "main-one"});
    commit(dir.path(), "tail", "tail\n", "Tail");
    QVERIFY(!git::InteractiveRebase::start(plan.plan, plan.plan.entries, true, false).ok());
    plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY(plan.ok());
    const auto result = git::InteractiveRebase::start(plan.plan, plan.plan.entries, true, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(git(dir.path(), {"rev-list", "--merges", base + "..HEAD"}).isEmpty());
    for (const auto name : {"main-one", "main-two", "side", "tail"}) QVERIFY(QFileInfo::exists(dir.filePath(name)));
  }
  void modifiedHelpersAreNotExecutedAndExternalNativeRebaseCanContinue() {
    QTemporaryDir dir; init(dir.path()); const auto one = commit(dir.path(), "one", "one\n", "One");
    commit(dir.path(), "two", "two\n", "Two"); const auto original = git(dir.path(), {"rev-parse", "HEAD"});
    const auto plan = git::InteractiveRebase::inspect(dir.path(), one); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "edit";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.editPaused);
    write(dir.path(), ".git/git-manager/interactive-rebase/message-editor", "#!/bin/sh\ntouch should-not-run\n");
    QVERIFY(!git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue).ok());
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QVERIFY(!QFileInfo::exists(dir.filePath("should-not-run"))); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY(result.ok() && result.state.editPaused);
    QVERIFY(QFile::remove(dir.filePath(".git/git-manager/interactive-rebase/manifest")));
    auto missing = git::InteractiveRebase::status(dir.path());
    QVERIFY(missing.ok() && missing.state.active && !missing.state.planWarning.isEmpty());
    QVERIFY(!git::InteractiveRebase::resume(missing.state, git::InteractiveRebase::Continue).ok());
    result = git::InteractiveRebase::resume(missing.state, git::InteractiveRebase::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    QTemporaryDir helpers;
    const auto editor = helpers.filePath("sequence-editor");
    write(helpers.path(), "sequence-editor", "#!/bin/sh\nsed -i '1s/^pick /edit /' \"$1\"\n");
    QVERIFY(QFile::setPermissions(editor, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QProcess external; auto environment = QProcessEnvironment::systemEnvironment();
    auto quotedEditor = editor;
    quotedEditor.replace('\'', "'\\''");
    environment.insert("GIT_EDITOR", "true"); environment.insert("GIT_SEQUENCE_EDITOR", '\'' + quotedEditor + '\'');
    external.setProcessEnvironment(environment); external.setWorkingDirectory(dir.path());
    external.start("git", {"rebase", "-i", "--force-rebase", "HEAD~2"}); external.closeWriteChannel();
    QVERIFY(external.waitForFinished(30000));
    const auto externalOutput = external.readAllStandardOutput() + external.readAllStandardError();
    QVERIFY2(external.exitCode() == 0, externalOutput.constData());
    auto state = git::InteractiveRebase::status(dir.path());
    QVERIFY2(state.ok(), qPrintable(state.error)); QVERIFY(state.state.active && state.state.editPaused && !state.state.owned);
    result = git::InteractiveRebase::resume(state.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), QByteArray("Root\nOne\nTwo"));
  }
  void protectsIgnoredHistoryPathsHiddenWorkingFlagsAndAbortCollisions() {
    QTemporaryDir dir; const auto first = init(dir.path());
    git(dir.path(), {"rm", "base.txt"}); git(dir.path(), {"commit", "-m", "Delete historical payload"});
    const auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY(plan.ok());
    const auto original = git(dir.path(), {"rev-parse", "HEAD"});
    const auto index = read(dir.path(), ".git/index");
    write(dir.path(), ".git/info/exclude", "base.txt\n"); write(dir.path(), "base.txt", "IRREPLACEABLE ignored bytes\n");
    QVERIFY(!git::InteractiveRebase::inspect(dir.path(), first).ok());
    const auto denied = git::InteractiveRebase::start(plan.plan, plan.plan.entries, false, false);
    QVERIFY(!denied.ok()); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    QCOMPARE(read(dir.path(), ".git/index"), index); QCOMPARE(read(dir.path(), "base.txt"), QByteArray("IRREPLACEABLE ignored bytes\n"));
    QVERIFY(QFile::remove(dir.filePath("base.txt")));
    const auto one = commit(dir.path(), "one", "one\n", "One");
    commit(dir.path(), "future", "future tracked\n", "Add future path");
    auto nextPlan = git::InteractiveRebase::inspect(dir.path(), one); QVERIFY(nextPlan.ok());
    auto entries = nextPlan.plan.entries; entries[0].action = "edit";
    auto paused = git::InteractiveRebase::start(nextPlan.plan, entries, false, false);
    QVERIFY2(paused.ok(), qPrintable(paused.error + paused.output)); QVERIFY(paused.state.editPaused);
    write(dir.path(), "future", "new ordinary untracked bytes\n");
    const auto before = read(dir.path(), ".git/index");
    for (const auto action : {git::InteractiveRebase::Continue, git::InteractiveRebase::Skip, git::InteractiveRebase::Abort})
      QVERIFY(!git::InteractiveRebase::resume(paused.state, action).ok());
    QCOMPARE(read(dir.path(), "future"), QByteArray("new ordinary untracked bytes\n"));
    QCOMPARE(read(dir.path(), ".git/index"), before); QVERIFY(git::InteractiveRebase::isActive(dir.path()));
    QVERIFY(QFile::remove(dir.filePath("future")));
    QVERIFY(git::InteractiveRebase::resume(paused.state, git::InteractiveRebase::Abort).ok());
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    for (const auto flag : {"assume-unchanged", "skip-worktree"}) {
      git(dir.path(), {"update-index", "--" + QString(flag), "one"});
      write(dir.path(), "one", "hidden bytes must survive\n");
      const auto deniedFlags = git::InteractiveRebase::inspect(dir.path(), one);
      QVERIFY(!deniedFlags.ok()); QVERIFY(deniedFlags.error.contains("clear Assume Unchanged"));
      QCOMPARE(read(dir.path(), "one"), QByteArray("hidden bytes must survive\n")); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
      write(dir.path(), "one", "one\n"); git(dir.path(), {"update-index", "--no-" + QString(flag), "one"});
    }
  }
  void shallowBoundaryRequiresFetchMoreButLaterRangeKeepsAncestry() {
    QTemporaryDir source, clone; init(source.path()); commit(source.path(), "one", "one\n", "One");
    commit(source.path(), "two", "two\n", "Two");
    git(clone.path(), {"clone", "--depth=2", QUrl::fromLocalFile(source.path()).toString(), "."});
    git(clone.path(), {"config", "user.name", "Interactive Test"}); git(clone.path(), {"config", "user.email", "interactive@example.invalid"});
    git(clone.path(), {"config", "commit.gpgsign", "false"});
    const auto head = git(clone.path(), {"rev-parse", "HEAD"});
    const auto boundary = QString::fromLatin1(git(clone.path(), {"rev-parse", "HEAD~1"}));
    const auto index = read(clone.path(), ".git/index");
    const auto denied = git::InteractiveRebase::inspect(clone.path(), boundary);
    QVERIFY(!denied.ok()); QVERIFY(denied.error.contains("Fetch More"));
    QCOMPARE(git(clone.path(), {"rev-parse", "HEAD"}), head); QCOMPARE(read(clone.path(), ".git/index"), index);
    const auto later = git::InteractiveRebase::inspect(clone.path(), QString::fromLatin1(head));
    QVERIFY2(later.ok(), qPrintable(later.error)); QVERIFY(!later.plan.root); QCOMPARE(later.plan.base, boundary);
    const auto result = git::InteractiveRebase::start(later.plan, later.plan.entries, false, true);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(clone.path(), {"rev-parse", "HEAD^"}), boundary.toLatin1());
  }
};
TEST_MAIN(TestInteractiveRebase)
#include "InteractiveRebase.moc"
