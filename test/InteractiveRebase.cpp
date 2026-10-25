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
#include <QJsonDocument>
#include <QJsonObject>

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
  void historicalAuthorPreservesOtherIdentitiesAndHandlesEmptyCommits_data() {
    QTest::addColumn<bool>("empty");
    QTest::newRow("normal preserve author date") << false;
    QTest::newRow("empty custom author date") << true;
  }
  void historicalAuthorPreservesOtherIdentitiesAndHandlesEmptyCommits() {
    QFETCH(bool, empty); QTemporaryDir dir; init(dir.path());
    if (empty) git(dir.path(), {"commit", "--allow-empty", "-m", "Selected"});
    else commit(dir.path(), "selected", "selected bytes\n", "Selected");
    git(dir.path(), {"commit", "--amend", "--allow-empty", "--no-edit", "--author", "Original Author <original@example.invalid>", "--date", "2001-02-03T04:05:06+02:00"});
    const auto selected = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
    const auto originalDate = QString::fromUtf8(git(dir.path(), {"show", "-s", "--format=%aI", "HEAD"}));
    commit(dir.path(), "tail", "tail bytes\n", "Tail");
    const auto tailAuthor = git(dir.path(), {"show", "-s", "--format=%an%n%ae%n%aI", "HEAD"});
    const auto originalTree = git(dir.path(), {"rev-parse", "HEAD^{tree}"});
    write(dir.path(), "private", "private bytes\n");
    git(dir.path(), {"config", "core.hooksPath", ".git/hooks"});
    write(dir.path(), ".git/hooks/pre-commit", "#!/bin/sh\nprintf hook >> .git/author-hook-ran\n");
    QVERIFY(QFile::setPermissions(dir.filePath(".git/hooks/pre-commit"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = "author";
    entries[0].authorName = "Renamed Author"; entries[0].authorEmail = "renamed@example.invalid";
    const auto desiredDate = empty ? QString("1999-01-02T03:04:05-04:00") : originalDate;
    entries[0].authorDate = desiredDate;
    const auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%an%n%ae%n%aI", "HEAD^"}),
             ("Renamed Author\nrenamed@example.invalid\n" + desiredDate).toUtf8());
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%an%n%ae%n%aI", "HEAD"}), tailAuthor);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD^"}), QByteArray("Selected"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), originalTree);
    QCOMPARE(read(dir.path(), "private"), QByteArray("private bytes\n"));
    QVERIFY(read(dir.path(), ".git/author-hook-ran").contains("hook"));
  }
  void splitPiecesRecoverMissingPartsOrAbortExactOriginal_data() {
    QTest::addColumn<bool>("rootCommit"); QTest::addColumn<bool>("abortSplit"); QTest::addColumn<bool>("linkedLayout");
    QTest::newRow("ordinary finish") << false << false << false;
    QTest::newRow("ordinary abort") << false << true << false;
    QTest::newRow("root finish") << true << false << false;
    QTest::newRow("root abort") << true << true << false;
    QTest::newRow("linked finish") << false << false << true;
  }
  void splitPiecesRecoverMissingPartsOrAbortExactOriginal() {
    QFETCH(bool, rootCommit); QFETCH(bool, abortSplit); QFETCH(bool, linkedLayout);
    QTemporaryDir storage, linked; QDir dir(storage.path()); init(dir.path());
    write(dir.path(), "a", "a bytes\n"); write(dir.path(), "b", "b bytes\n"); git(dir.path(), {"add", "a", "b"});
    git(dir.path(), rootCommit ? QStringList{"commit", "--amend", "-m", "Selected"} : QStringList{"commit", "-m", "Selected"});
    const auto selected = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
    commit(dir.path(), "tail", "tail bytes\n", "Tail");
    const auto original = git(dir.path(), {"rev-parse", "HEAD"}), tree = git(dir.path(), {"rev-parse", "HEAD^{tree}"});
    if (linkedLayout) { git(dir.path(), {"worktree", "add", "-b", "topic", linked.path(), "HEAD"}); dir = QDir(linked.path()); }
    const auto branch = linkedLayout ? QString("topic") : QString("main");
    const auto gitdir = QString::fromUtf8(git(dir.path(), {"rev-parse", "--absolute-git-dir"}));
    const auto primaryIndex = read(storage.path(), ".git/index");
    write(dir.path(), "private", "private untracked bytes\n");
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "split";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active && result.state.splitActive && !result.state.editPaused);
    QCOMPARE(git(dir.path(), {"rev-parse", "refs/heads/" + branch}), original);
    if (rootCommit) QVERIFY(result.state.head.isEmpty());
    if (rootCommit && !abortSplit) {
      const auto before = read(gitdir, "index");
      QPointer<InteractiveRebaseDialog> dialog = new InteractiveRebaseDialog(git::Repository::open(dir.path()));
      dialog->show(); QVERIFY(QTest::qWaitForWindowExposed(dialog));
      auto commitPiece = dialog->findChild<QPushButton *>("ContinueInteractiveRebase");
      QTRY_VERIFY_WITH_TIMEOUT(commitPiece->isVisible() && commitPiece->isEnabled() && commitPiece->text() == "Commit Staged Piece", 15000);
      QVERIFY(dialog->findChild<QPushButton *>("AmendInteractiveRebase")->isHidden());
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) { QVERIFY(QDir().mkpath(shots)); QVERIFY(dialog->grab().save(QDir(shots).filePath("interactive-rebase-root-split.png"))); }
      dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      QVERIFY(dialog.isNull()); QCOMPARE(read(gitdir, "index"), before);
    }
    // Emulate interrupted preparation before its HEAD reset, then reopen.
    auto checkpoint = QJsonDocument::fromJson(read(gitdir, "git-manager/interactive-rebase/split")).object();
    git(dir.path(), {"update-ref", "--no-deref", "HEAD", checkpoint.value("replay").toString()});
    checkpoint["phase"] = "preparing";
    write(gitdir, "git-manager/interactive-rebase/split", QJsonDocument(checkpoint).toJson(QJsonDocument::Compact));
    auto current = git::InteractiveRebase::status(dir.path()); QVERIFY(current.ok());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && result.state.canEditMessage);
    if (rootCommit) {
      QVERIFY(result.state.head.isEmpty());
      checkpoint = QJsonDocument::fromJson(read(gitdir, "git-manager/interactive-rebase/split")).object(); checkpoint["phase"] = "preparing";
      write(gitdir, "git-manager/interactive-rebase/split", QJsonDocument(checkpoint).toJson(QJsonDocument::Compact));
      current = git::InteractiveRebase::status(dir.path());
      result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
      QVERIFY(result.ok() && result.state.splitActive && result.state.head.isEmpty());
    }
    git(dir.path(), {"update-index", "--force-remove", "b"});
    if (rootCommit) git(dir.path(), {"update-index", "--force-remove", "base.txt"});
    current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue, "First piece");
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && result.state.splitMissing);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("First piece"));
    checkpoint = QJsonDocument::fromJson(read(gitdir, "git-manager/interactive-rebase/split")).object();
    const auto anchor = checkpoint.value("anchor").toString();
    QVERIFY(anchor.startsWith("refs/git-manager/rebase-split-trees/"));
    QVERIFY(anchor.contains('/' + checkpoint.value("owner").toString() + '/'));
    QVERIFY(anchor.endsWith('/' + checkpoint.value("source").toString()));
    QCOMPARE(git(dir.path(), {"rev-parse", "--verify", anchor}), checkpoint.value("tree").toString().toLatin1());
    QVERIFY(git(dir.path(), {"for-each-ref", "--format=%(refname)", "refs/git-manager/rebase-split-" + checkpoint.value("owner").toString()}).isEmpty());
    current = git::InteractiveRebase::status(dir.path());
    const auto firstPiece = git(dir.path(), {"rev-parse", "HEAD"});
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
    QVERIFY(result.ok() && result.state.splitMissing); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), firstPiece);
    if (abortSplit) {
      current = git::InteractiveRebase::status(dir.path()); result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Abort);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    } else {
      write(dir.path(), "b", "separate draft\n"); current = git::InteractiveRebase::status(dir.path());
      const auto before = read(gitdir, "index");
      auto refused = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::RestoreSplit);
      QVERIFY(!refused.ok()); QCOMPARE(read(dir.path(), "b"), QByteArray("separate draft\n")); QCOMPARE(read(gitdir, "index"), before);
      write(dir.path(), "b", "b bytes\n");
      write(dir.path(), "outside", "unrelated staged bytes\n"); git(dir.path(), {"add", "outside"});
      const auto outside = git(dir.path(), {"ls-files", "--stage", "-z", "outside"});
      current = git::InteractiveRebase::status(dir.path()); result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::RestoreSplit);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QCOMPARE(git(dir.path(), {"ls-files", "--stage", "-z", "outside"}), outside);
      git(dir.path(), {"update-index", "--force-remove", "outside"});
      current = git::InteractiveRebase::status(dir.path()); result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue, "Second piece");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && !result.state.splitMissing);
      current = git::InteractiveRebase::status(dir.path()); result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output));
      QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), tree);
      const auto subjects = git(dir.path(), {"log", "--reverse", "--format=%s"});
      QVERIFY(subjects.endsWith("First piece\nSecond piece\nTail"));
      QCOMPARE(read(dir.path(), "outside"), QByteArray("unrelated staged bytes\n"));
    }
    QVERIFY(!git::InteractiveRebase::isActive(dir.path()));
    QCOMPARE(git(dir.path(), {"symbolic-ref", "--short", "HEAD"}), branch.toUtf8());
    QCOMPARE(read(dir.path(), "private"), QByteArray("private untracked bytes\n"));
    QCOMPARE(read(dir.path(), "a"), QByteArray("a bytes\n")); QCOMPARE(read(dir.path(), "b"), QByteArray("b bytes\n"));
    QCOMPARE(read(dir.path(), "tail"), QByteArray("tail bytes\n"));
    if (linkedLayout) { QCOMPARE(read(storage.path(), ".git/index"), primaryIndex); QCOMPARE(git(storage.path(), {"rev-parse", "HEAD"}), original); }
  }
  void emptyRootSplitAndMissingCheckpointAbortRemainRecoverable() {
    QTemporaryDir dir; init(dir.path()); git(dir.path(), {"rm", "base.txt"});
    git(dir.path(), {"commit", "--amend", "--allow-empty", "-m", "Empty selected root"});
    const auto selected = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
    commit(dir.path(), "tail", "tail\n", "Tail");
    const auto original = git(dir.path(), {"rev-parse", "HEAD"}), tree = git(dir.path(), {"rev-parse", "HEAD^{tree}"});
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "split";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && result.state.head.isEmpty() && result.state.canEditMessage);
    QVERIFY(QFile::remove(dir.filePath(".git/git-manager/interactive-rebase/split")));
    auto current = git::InteractiveRebase::status(dir.path());
    QVERIFY(current.ok() && current.state.splitActive && !current.state.planWarning.isEmpty());
    QVERIFY(!git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue).ok());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok());
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue, "Empty root piece");
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && !result.state.canEditMessage);
    QCOMPARE(git(dir.path(), {"rev-list", "--count", "HEAD"}), QByteArray("1"));
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), QByteArray("Empty root piece\nTail"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), tree);
    QVERIFY(git(dir.path(), {"for-each-ref", "--format=%(refname)", "refs/git-manager/"}).isEmpty());
  }
  void splitContinueAnywayRequiresDiscardingRemainingDrafts() {
    QTemporaryDir dir; init(dir.path());
    write(dir.path(), "a", "a\n"); write(dir.path(), "b", "b\n"); git(dir.path(), {"add", "a", "b"}); git(dir.path(), {"commit", "-m", "Selected"});
    const auto selected = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
    commit(dir.path(), "tail", "tail\n", "Tail");
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "split";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok());
    git(dir.path(), {"update-index", "--force-remove", "b"}); auto current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue, "Only a"); QVERIFY(result.ok() && result.state.splitMissing);
    auto refused = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::ContinueAnyway);
    QVERIFY(!refused.ok()); QCOMPARE(read(dir.path(), "b"), QByteArray("b\n"));
    QVERIFY(QFile::remove(dir.filePath("b"))); current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::ContinueAnyway);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QVERIFY(!QFileInfo::exists(dir.filePath("b"))); QCOMPARE(read(dir.path(), "a"), QByteArray("a\n"));
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD^"}), QByteArray("Only a"));
  }
  void modifyStepPreservesReviewedReword_data() {
    QTest::addColumn<bool>("rewordNext");
    QTest::newRow("step next Pick") << false;
    QTest::newRow("step preserves next Reword") << true;
  }
  void modifyStepPreservesReviewedReword() {
    QFETCH(bool, rewordNext); QTemporaryDir dir; init(dir.path());
    const auto selected = commit(dir.path(), "one", "one\n", "One");
    commit(dir.path(), "two", "two\n", "Two"); commit(dir.path(), "tail", "tail\n", "Tail");
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "edit";
    if (rewordNext) { entries[1].action = "reword"; entries[1].message = "Two reviewed"; }
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok() && result.state.editPaused);
    write(dir.path(), "one", "one amended\n"); git(dir.path(), {"add", "one"});
    auto current = git::InteractiveRebase::status(dir.path()); result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Amend, "One amended");
    QVERIFY(result.ok()); current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active && result.state.editPaused && result.state.stepPaused);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), rewordNext ? QByteArray("Two reviewed") : QByteArray("Two")); current = result;
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), rewordNext ? QByteArray("Root\nOne amended\nTwo reviewed\nTail") : QByteArray("Root\nOne amended\nTwo\nTail"));
    QCOMPARE(read(dir.path(), "one"), QByteArray("one amended\n"));
  }
  void stepReviewedGroupRetainsMessagesAndNativeRewriteMappings_data() {
    QTest::addColumn<bool>("amend");
    QTest::addColumn<bool>("interrupted");
    QTest::newRow("amend replacement remaps group") << true << false;
    QTest::newRow("reopen after journal replacement") << true << true;
    QTest::newRow("additional commit retains group mapping") << false << false;
  }
  void stepReviewedGroupRetainsMessagesAndNativeRewriteMappings() {
    QFETCH(bool, amend); QFETCH(bool, interrupted); QTemporaryDir dir; init(dir.path());
    const auto first = commit(dir.path(), "one", "one\n", "One");
    const auto second = commit(dir.path(), "two", "two\n", "Two");
    const auto third = commit(dir.path(), "three", "three\n", "Three");
    const auto fourth = commit(dir.path(), "four", "four\n", "Four");
    commit(dir.path(), "tail", "tail\n", "Tail");
    const auto tree = git(dir.path(), {"rev-parse", "HEAD^{tree}"});
    write(dir.path(), ".git/hooks/post-rewrite", "#!/bin/sh\ncat >> \".git/step-rewrite-$1\"\n");
    QVERIFY(QFile::setPermissions(dir.filePath(".git/hooks/post-rewrite"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = "edit";
    entries[1].action = "reword"; entries[1].message = "Two reviewed";
    entries[2].action = "squash"; entries[2].message = "Reviewed combined group"; entries[3].action = "fixup";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok() && result.state.editPaused);
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused && result.state.editPaused);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("Reviewed combined group"));
    const auto group = result.state.head;
    QCOMPARE(git(dir.path(), {"rev-list", "--count", "HEAD"}), QByteArray("3"));
    QVERIFY(!QFileInfo::exists(dir.filePath("tail")));
    QVERIFY(read(dir.path(), ".git/rebase-merge/done").contains("reword " + second.toLatin1()));
    QVERIFY(read(dir.path(), ".git/rebase-merge/done").contains("squash " + third.toLatin1()));
    QVERIFY(read(dir.path(), ".git/rebase-merge/done").contains("fixup " + fourth.toLatin1()));
    auto reopened = git::InteractiveRebase::status(dir.path()); QVERIFY(reopened.ok() && reopened.state.stepPaused);
    if (amend) {
      result = git::InteractiveRebase::resume(reopened.state, git::InteractiveRebase::Amend, "Amended combined group");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused);
    } else {
      git(dir.path(), {"commit", "--allow-empty", "-m", "Additional commit"});
      result = git::InteractiveRebase::status(dir.path()); QVERIFY(result.ok() && result.state.stepPaused);
    }
    const auto mapped = amend ? result.state.head : group;
    if (interrupted) {
      auto marker = QJsonDocument::fromJson(read(dir.path(), ".git/rebase-merge/git-manager-step")).object();
      QCOMPARE(marker.value("baseline").toString(), group);
      marker.insert("replacement", mapped);
      write(dir.path(), ".git/rebase-merge/git-manager-step", QJsonDocument(marker).toJson(QJsonDocument::Compact));
      auto journal = read(dir.path(), ".git/rebase-merge/rewritten-list");
      QVERIFY(journal.contains(' ' + group.toLatin1() + '\n'));
      journal.replace(' ' + group.toLatin1() + '\n', ' ' + mapped.toLatin1() + '\n');
      write(dir.path(), ".git/rebase-merge/rewritten-list", journal);
      result = git::InteractiveRebase::status(dir.path());
      QVERIFY2(result.ok(), qPrintable(result.error)); QVERIFY2(result.state.planWarning.isEmpty(), qPrintable(result.state.planWarning));
      QVERIFY(result.state.stepPaused);
    }
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    const auto mappings = read(dir.path(), ".git/step-rewrite-rebase");
    for (const auto &source : {second, third, fourth}) QVERIFY2(mappings.contains(source.toLatin1() + ' ' + mapped.toLatin1() + '\n'), mappings.constData());
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), tree);
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), amend
        ? QByteArray("Root\nOne\nAmended combined group\nTail")
        : QByteArray("Root\nOne\nReviewed combined group\nAdditional commit\nTail"));
  }
  void stepHonorsReviewedEditSplitAndAuthor_data() {
    QTest::addColumn<QString>("action");
    QTest::newRow("reviewed Edit") << QString("edit");
    QTest::newRow("reviewed Split") << QString("split");
    QTest::newRow("automatic Author then Step pause") << QString("author");
  }
  void stepHonorsReviewedEditSplitAndAuthor() {
    QFETCH(QString, action); QTemporaryDir dir; init(dir.path());
    const auto first = commit(dir.path(), "one", "one\n", "One");
    const auto second = commit(dir.path(), "two", "two\n", "Two");
    commit(dir.path(), "tail", "tail\n", "Tail");
    const auto original = git(dir.path(), {"rev-parse", "HEAD"}); const auto tree = git(dir.path(), {"write-tree"});
    auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "edit"; entries[1].action = action;
    if (action == "author") { entries[1].authorName = "Step Author"; entries[1].authorEmail = "step@example.invalid"; }
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok() && result.state.editPaused);
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active);
    QCOMPARE(result.state.sourceId, second);
    if (action == "author") {
      QVERIFY(result.state.stepPaused && result.state.editPaused);
      QCOMPARE(git(dir.path(), {"show", "-s", "--format=%an <%ae>", "HEAD"}), QByteArray("Step Author <step@example.invalid>"));
      result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(dir.path(), {"show", "-s", "--format=%an <%ae>", "HEAD^"}), QByteArray("Step Author <step@example.invalid>"));
    } else {
      QVERIFY(!result.state.stepPaused); QCOMPARE(result.state.splitActive, action == "split");
      QVERIFY(!QFileInfo::exists(dir.filePath(".git/rebase-merge/git-manager-step")));
      const auto reopened = git::InteractiveRebase::status(dir.path()); QVERIFY(reopened.ok());
      result = git::InteractiveRebase::resume(reopened.state, git::InteractiveRebase::Abort);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
      QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), original);
    }
    QCOMPARE(git(dir.path(), {"write-tree"}), tree); QCOMPARE(git(dir.path(), {"diff", "--name-only"}), QByteArray());
  }
  void stepGroupResumesConflictAndReopensBeforeNextStep() {
    QTemporaryDir dir; init(dir.path());
    const auto first = commit(dir.path(), "base.txt", "one\n", "One");
    commit(dir.path(), "base.txt", "two\n", "Two");
    const auto combined = commit(dir.path(), "combined", "combined bytes\n", "Combined");
    commit(dir.path(), "tail", "tail bytes\n", "Tail");
    const auto tree = git(dir.path(), {"rev-parse", "HEAD^{tree}"});
    auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "edit";
    entries[1].action = "reword"; entries[1].message = "Two reviewed"; entries[2].action = "fixup";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok() && result.state.editPaused);
    write(dir.path(), "base.txt", "custom\n"); git(dir.path(), {"add", "base.txt"});
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Amend, "One amended"); QVERIFY(result.ok());
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.conflicts && !result.state.stepPaused);
    auto reopened = git::InteractiveRebase::status(dir.path()); QVERIFY2(reopened.ok(), qPrintable(reopened.error));
    QVERIFY(reopened.state.planWarning.isEmpty());
    write(dir.path(), "base.txt", "two\n"); git(dir.path(), {"add", "base.txt"});
    result = git::InteractiveRebase::resume(reopened.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused && !result.state.conflicts);
    QCOMPARE(result.state.sourceId, combined);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("Two reviewed"));
    reopened = git::InteractiveRebase::status(dir.path()); QVERIFY(reopened.ok() && reopened.state.stepPaused);
    result = git::InteractiveRebase::resume(reopened.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("Tail"));
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), tree);
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), QByteArray("Root\nOne amended\nTwo reviewed\nTail"));
  }
  void stepRetryAfterDirtyRefusalReusesPendingBreakpoint() {
    QTemporaryDir dir; init(dir.path());
    const auto first = commit(dir.path(), "one", "one\n", "One");
    commit(dir.path(), "two", "two\n", "Two"); commit(dir.path(), "tail", "tail\n", "Tail");
    write(dir.path(), "one", "one amended\n"); git(dir.path(), {"add", "one"});
    const auto expectedTree = git(dir.path(), {"write-tree"}); git(dir.path(), {"reset", "--hard", "HEAD"});
    const auto plan = git::InteractiveRebase::inspect(dir.path(), first); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries[0].action = "edit"; entries[1].action = "reword"; entries[1].message = "Two reviewed";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false); QVERIFY(result.ok() && result.state.editPaused);
    write(dir.path(), "one", "one amended\n");
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Step);
    QVERIFY(!result.ok()); QVERIFY(result.state.active && result.state.editPaused && !result.state.stepPaused);
    const auto pendingTodo = read(dir.path(), ".git/rebase-merge/git-rebase-todo");
    const auto marker = read(dir.path(), ".git/rebase-merge/git-manager-step");
    QCOMPARE(pendingTodo.count("break"), 1);
    git(dir.path(), {"add", "one"}); auto current = git::InteractiveRebase::status(dir.path()); QVERIFY(current.ok());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Amend, "One amended");
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.editPaused && !result.state.stepPaused);
    QCOMPARE(read(dir.path(), ".git/rebase-merge/git-rebase-todo"), pendingTodo);
    QCOMPARE(read(dir.path(), ".git/rebase-merge/git-manager-step"), marker);
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("Two reviewed"));
    QCOMPARE(read(dir.path(), ".git/rebase-merge/done").count("break"), 1);
    QCOMPARE(read(dir.path(), ".git/rebase-merge/git-rebase-todo").count("break"), 0);
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^{tree}"}), expectedTree);
    QCOMPARE(git(dir.path(), {"write-tree"}), expectedTree); QCOMPARE(git(dir.path(), {"diff", "--name-only"}), QByteArray());
    QCOMPARE(git(dir.path(), {"log", "--reverse", "--format=%s"}), QByteArray("Root\nOne amended\nTwo reviewed\nTail"));
  }
  void authorAndSplitSurviveNativeConflicts_data() {
    QTest::addColumn<QString>("mode");
    QTest::newRow("author") << QString("author"); QTest::newRow("split") << QString("split");
  }
  void authorAndSplitSurviveNativeConflicts() {
    QFETCH(QString, mode); QTemporaryDir dir; init(dir.path());
    const auto selected = commit(dir.path(), "base.txt", "one\n", "One"); commit(dir.path(), "base.txt", "two\n", "Two");
    const auto plan = git::InteractiveRebase::inspect(dir.path(), selected); QVERIFY(plan.ok());
    auto entries = plan.plan.entries; entries.swapItemsAt(0, 1); entries[0].action = mode;
    if (mode == "author") { entries[0].authorName = "Resolved Author"; entries[0].authorEmail = "resolved@example.invalid"; }
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active && result.state.conflicts);
    write(dir.path(), "base.txt", "first resolution\n"); git(dir.path(), {"add", "base.txt"}); auto current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    if (mode == "split") {
      QVERIFY(result.state.splitActive && result.state.canEditMessage);
      result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue, "Resolved piece");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive && !result.state.splitMissing);
      result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue);
      QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    } else QCOMPARE(git(dir.path(), {"show", "-s", "--format=%an%n%ae", "HEAD"}), QByteArray("Resolved Author\nresolved@example.invalid"));
    QVERIFY(result.state.active && result.state.conflicts);
    write(dir.path(), "base.txt", "final resolution\n"); git(dir.path(), {"add", "base.txt"}); current = git::InteractiveRebase::status(dir.path());
    result = git::InteractiveRebase::resume(current.state, git::InteractiveRebase::Continue);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(read(dir.path(), "base.txt"), QByteArray("final resolution\n"));
  }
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
    QTRY_VERIFY(dialog.isNull());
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
    result = git::InteractiveRebase::resume(state.state, git::InteractiveRebase::Step);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.stepPaused && !result.state.owned);
    state = git::InteractiveRebase::status(dir.path()); QVERIFY(state.ok() && state.state.stepPaused);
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
