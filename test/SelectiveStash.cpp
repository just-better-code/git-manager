// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/SelectiveStash.h"
#include "git/Config.h"
#include "git/Index.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/MenuBar.h"
#include "ui/ReferenceView.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QSignalSpy>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

class TestSelectiveStash : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_LITERAL_PATHSPECS", "1");
    env.insert("GIT_OPTIONAL_LOCKS", "0");
    process.setProcessEnvironment(env);
    process.start("git", QStringList{"-C", root} + args);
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
    if (!file.open(QIODevice::ReadOnly))
      qFatal("Fixture read failed: %s: %s", qPrintable(path), qPrintable(file.errorString()));
    return file.readAll();
  }
#ifdef Q_OS_UNIX
  static void link(const QString &path, const QByteArray &target) {
    const auto native = QFile::encodeName(path);
    ::unlink(native.constData());
    if (::symlink(target.constData(), native.constData())) qFatal("Fixture symlink failed");
  }
  static QByteArray linkTarget(const QString &path) {
    QByteArray bytes(8192, Qt::Uninitialized);
    const auto size = ::readlink(QFile::encodeName(path).constData(), bytes.data(), size_t(bytes.size()));
    if (size < 0 || size == bytes.size()) qFatal("Fixture readlink failed");
    bytes.resize(size);
    return bytes;
  }
#endif
  struct Fixture {
    Test::ScratchRepository repo;
    QString root;
    Fixture() {
      root = repo->workdir().path();
      repo->appConfig().setValue("autofetch.enable", false);
      git(root, {"config", "commit.gpgsign", "false"});
      for (const auto &name : {"selected.txt", "other.txt", "removed.txt", "assumed.txt", "skipped.txt"})
        write(QDir(root).filePath(name), QByteArray(name) + " base\n");
      git(root, {"add", "."});
      git(root, {"commit", "-m", "Base"});
    }
    QString file(const QString &path) const { return QDir(root).filePath(path); }
    QByteArray stash(const QString &message, const QByteArray &bytes) {
      write(file("selected.txt"), bytes);
      git(root, {"stash", "push", "-m", message});
      return git(root, {"rev-parse", "refs/stash"}).trimmed();
    }
  };
  static QList<QByteArray> reflogLines(const QString &root) {
    const auto path = QString::fromUtf8(git(root, {"rev-parse", "--path-format=absolute", "--git-path", "logs/refs/stash"})).trimmed();
    auto lines = read(path).split('\n');
    if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    return lines;
  }
  static QByteArray commitHeaders(const QString &root, const QByteArray &id) {
    return git(root, {"cat-file", "commit", QString::fromLatin1(id)}).split('\n').mid(0, 5).join('\n');
  }
  static bool hasError(RepoView *view, const QString &part) {
    for (const auto entry : view->findChildren<LogEntry *>())
      if (entry->kind() == LogEntry::Error && entry->text().contains(part, Qt::CaseInsensitive)) return true;
    return false;
  }
private slots:
  void standaloneApplyRunsSlowSmudgeOutsideGuiAndGuardsClose() {
    Fixture f;
    write(f.file(".gitattributes"), "other.txt filter=slow\n"); git(f.root, {"add", ".gitattributes"}); git(f.root, {"commit", "-m", "Slow smudge fixture"});
    write(f.file("other.txt"), "slow saved working bytes\n"); git(f.root, {"stash", "push", "-m", "Slow Apply", "--", "other.txt"});
    git(f.root, {"config", "filter.slow.smudge", "sleep 1; cat"});
    const auto stash = f.repo->stashes().first();
    QPointer<MainWindow> window = new MainWindow(f.repo); window->show();
    const auto view = window->currentView(); Test::refresh(view, false);
    bool responsiveWhileBusy = false; QTimer heartbeat;
    connect(&heartbeat, &QTimer::timeout, view, [&] { if (view->isRepositoryOperationRunning()) responsiveWhileBusy = true; });
    heartbeat.start(5);
    QVERIFY(view->runStashAction(stash, RepoView::ApplyStash));
    QTRY_VERIFY_WITH_TIMEOUT(responsiveWhileBusy, 10000);
    QVERIFY(!window->close()); QVERIFY(window->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!view->isRepositoryOperationRunning(), 15000);
    QCOMPARE(read(f.file("other.txt")), QByteArray("slow saved working bytes\n"));
    heartbeat.stop(); window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void reviewedIndexRefusalOffersSafeWorkingOnlyRetry() {
    Fixture f;
    write(f.file("selected.txt"), "saved staged-only bytes\n"); git(f.root, {"add", "selected.txt"});
    write(f.file("selected.txt"), "selected.txt base\n"); write(f.file("other.txt"), "saved working change\n");
    git(f.root, {"stash", "push", "-m", "Partial staging saved"});
    const auto oid = git(f.root, {"rev-parse", "refs/stash"}).trimmed();
    write(f.file("selected.txt"), "new committed bytes\n"); git(f.root, {"add", "selected.txt"}); git(f.root, {"commit", "-m", "Different committed index base"});
    const auto beforeEntries = git(f.root, {"ls-files", "--stage", "-v", "-z"});
    const auto review = git::SelectiveStash::inspectApply(f.root, oid); QVERIFY2(review.ok(), qPrintable(review.error));
    const auto result = git::SelectiveStash::applyReviewed(review.applySnapshot);
    QVERIFY(!result.ok()); QVERIFY(!result.changed); QVERIFY(result.retryWithoutIndex);
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-v", "-z"}), beforeEntries);
    QCOMPARE(read(f.file("selected.txt")), QByteArray("new committed bytes\n")); QCOMPARE(read(f.file("other.txt")), QByteArray("other.txt base\n"));
    const auto applied = git::SelectiveStash::applyReviewed(result.applySnapshot, false, false);
    QVERIFY2(applied.ok(), qPrintable(applied.error));
    QCOMPARE(read(f.file("selected.txt")), QByteArray("new committed bytes\n")); QCOMPARE(read(f.file("other.txt")), QByteArray("saved working change\n"));
    QCOMPARE(git(f.root, {"show", QString::fromLatin1(oid) + "^2:selected.txt"}), QByteArray("saved staged-only bytes\n"));
    QCOMPARE(f.repo->stashes().first().id().toString().toLatin1(), oid);
  }
  void workingOnlyRetryRejectsChangedBytesAndNeverRepeatsOverConflicts_data() {
    QTest::addColumn<bool>("conflict");
    QTest::newRow("new working bytes after refusal") << false;
    QTest::newRow("partial conflicting apply") << true;
  }
  void workingOnlyRetryRejectsChangedBytesAndNeverRepeatsOverConflicts() {
    QFETCH(bool, conflict); Fixture f;
    write(f.file("selected.txt"), "saved selected\n");
    if (!conflict) { git(f.root, {"add", "selected.txt"}); write(f.file("selected.txt"), "selected.txt base\n"); }
    write(f.file("other.txt"), "saved other\n"); git(f.root, {"stash", "push", "-m", "Retained staged and working"});
    const auto oid = git(f.root, {"rev-parse", "refs/stash"}).trimmed();
    write(f.file("selected.txt"), "new committed selected\n"); git(f.root, {"add", "selected.txt"}); git(f.root, {"commit", "-m", "Changed branch"});
    const auto review = git::SelectiveStash::inspectApply(f.root, oid); QVERIFY(review.ok());
    const auto result = git::SelectiveStash::applyReviewed(review.applySnapshot);
    QVERIFY(!result.ok()); QCOMPARE(result.retryWithoutIndex, !conflict);
    if (conflict) { QVERIFY(result.changed); QVERIFY(!git(f.root, {"ls-files", "--unmerged"}).isEmpty()); }
    else write(f.file("other.txt"), "new user draft after refusal\n");
    const auto before = read(f.file("other.txt")); const auto entries = git(f.root, {"ls-files", "--stage", "-v", "-z"});
    const auto refused = git::SelectiveStash::applyReviewed(result.applySnapshot, false, false);
    QVERIFY(!refused.ok()); QCOMPARE(read(f.file("other.txt")), before); QCOMPARE(git(f.root, {"ls-files", "--stage", "-v", "-z"}), entries);
    QCOMPARE(f.repo->stashes().first().id().toString().toLatin1(), oid);
  }
  void standaloneApplyAndPopOfferActualWorkingOnlyButton_data() {
    QTest::addColumn<bool>("pop");
    QTest::newRow("Apply") << false;
    QTest::newRow("Pop retains staged-only stash on explicit fallback") << true;
  }
  void standaloneApplyAndPopOfferActualWorkingOnlyButton() {
    QFETCH(bool, pop); Fixture f;
    write(f.file("selected.txt"), "saved staged-only bytes\n"); git(f.root, {"add", "selected.txt"});
    write(f.file("selected.txt"), "selected.txt base\n"); write(f.file("other.txt"), "saved working change\n");
    git(f.root, {"stash", "push", "-m", "UI saved staging"});
    const auto oid = git(f.root, {"rev-parse", "refs/stash"}).trimmed();
    write(f.file("selected.txt"), "new committed bytes\n"); git(f.root, {"add", "selected.txt"}); git(f.root, {"commit", "-m", "New committed base"});
    QPointer<MainWindow> window = new MainWindow(f.repo); window->show();
    const auto view = window->currentView(); Test::refresh(view, false);
    const auto stash = f.repo->stashes().first();
    bool eventLoopRan = false; QTimer::singleShot(0, view, [&] { eventLoopRan = true; });
    QVERIFY(view->runStashAction(stash, pop ? RepoView::PopStash : RepoView::ApplyStash));
    QTRY_VERIFY(eventLoopRan);
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("StashApplyRecoveryDialog"), 15000);
    auto dialog = view->findChild<QMessageBox *>("StashApplyRecoveryDialog");
    auto working = dialog->findChild<QPushButton *>("ApplyStashWorkingOnly"); QVERIFY(working);
    QVERIFY(!dialog->informativeText().contains("git stash")); QVERIFY(!dialog->detailedText().isEmpty());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots)); QTRY_VERIFY(dialog->isVisible());
      QVERIFY(dialog->grab().save(QDir(shots).filePath(pop ? "stash-pop-recovery.png" : "stash-apply-recovery.png")));
    }
    // A new stash changes every stash@{n}; retry must still use the captured OID.
    write(f.file("removed.txt"), "newest external stash\n"); git(f.root, {"stash", "push", "-m", "External newer stash", "--", "removed.txt"});
    QTest::mouseClick(working, Qt::LeftButton);
    QVERIFY(view->isRepositoryOperationRunning());
    QTRY_VERIFY_WITH_TIMEOUT(!view->isRepositoryOperationRunning(), 15000);
    QCOMPARE(read(f.file("other.txt")), QByteArray("saved working change\n"));
    QCOMPARE(read(f.file("selected.txt")), QByteArray("new committed bytes\n"));
    bool retained = false; for (const auto &entry : f.repo->stashes()) retained |= entry.id().toString().toLatin1() == oid;
    QVERIFY(retained); QCOMPARE(f.repo->stashes().size(), 2);
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void symbolicLinksKeepRawTargetsAndStaging_data() {
    QTest::addColumn<bool>("all");
    QTest::addColumn<bool>("split");
    QTest::newRow("all ordinary") << true << false;
    QTest::newRow("all split") << true << true;
    QTest::newRow("selected ordinary") << false << false;
    QTest::newRow("selected split") << false << true;
  }
  void symbolicLinksKeepRawTargetsAndStaging() {
#ifndef Q_OS_UNIX
    QSKIP("Native link bytes are tested on Unix.");
#else
    QFETCH(bool, all);
    QFETCH(bool, split);
    Fixture fixture;
    QTemporaryDir outside;
    const auto external = outside.filePath("external.txt");
    write(external, "external bytes must never be stashed\n");
    // Text attributes must not turn a symbolic-link target into filtered text.
    write(fixture.file(".gitattributes"), "*.link text eol=crlf\n");
    link(fixture.file("tracked.link"), "missing-base-target");
    link(fixture.file("deleted.link"), "missing-deleted-target");
    git(fixture.root, {"add", ".gitattributes", "tracked.link", "deleted.link"});
    git(fixture.root, {"commit", "-m", "Base symlink"});
    const QByteArray stagedTarget("staged-\xff\nrelative-target");
    const auto workingTarget = QFile::encodeName(external);
    const QByteArray untrackedTarget("../dangling-\xfe\ntarget");
    link(fixture.file("tracked.link"), stagedTarget);
    write(fixture.file("selected.txt"), "selected staged\n");
    QFile selected(fixture.file("selected.txt"));
    QVERIFY(selected.setPermissions(selected.permissions() | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther));
    git(fixture.root, {"add", "tracked.link", "selected.txt"});
    link(fixture.file("tracked.link"), workingTarget);
    link(fixture.file("new.link"), untrackedTarget);
    QVERIFY(QFile::remove(fixture.file("deleted.link")));
    write(fixture.file("selected.txt"), "selected working\n");
    write(fixture.file("other.txt"), "unrelated staged\n");
    git(fixture.root, {"add", "other.txt"});
    write(fixture.file("other.txt"), "unrelated working\n");
    if (split) git(fixture.root, {"update-index", "--split-index"});
    const auto prepared = all ? git::SelectiveStash::inspectAll(fixture.root) :
        git::SelectiveStash::inspect(fixture.root, {"tracked.link", "new.link", "deleted.link", "selected.txt"});
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Links and partial staging");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    const auto id = QString::fromLatin1(saved.stashId);
    QCOMPARE(git(fixture.root, {"show", id + ":tracked.link"}), workingTarget);
    QCOMPARE(git(fixture.root, {"show", id + "^2:tracked.link"}), stagedTarget);
    QCOMPARE(git(fixture.root, {"show", id + "^3:new.link"}), untrackedTarget);
    QVERIFY(git(fixture.root, {"ls-tree", id, "tracked.link"}).startsWith("120000 blob "));
    QVERIFY(git(fixture.root, {"ls-tree", id + "^2", "tracked.link"}).startsWith("120000 blob "));
    QVERIFY(git(fixture.root, {"ls-tree", id + "^3", "new.link"}).startsWith("120000 blob "));
    QVERIFY(git(fixture.root, {"ls-tree", id, "selected.txt"}).startsWith("100755 blob "));
    QCOMPARE(linkTarget(fixture.file("tracked.link")), QByteArray("missing-base-target"));
    QCOMPARE(linkTarget(fixture.file("deleted.link")), QByteArray("missing-deleted-target"));
    QVERIFY(!QFileInfo(fixture.file("new.link")).isSymLink());
    if (!all) {
      QCOMPARE(read(fixture.file("other.txt")), QByteArray("unrelated working\n"));
      QCOMPARE(git(fixture.root, {"show", ":other.txt"}), QByteArray("unrelated staged\n"));
    }
    QCOMPARE(read(external), QByteArray("external bytes must never be stashed\n"));
    QTemporaryDir restored;
    git(fixture.root, {"worktree", "add", "--detach", restored.path(), "HEAD"});
    const auto applied = git::SelectiveStash::apply(restored.path(), saved.stashId);
    QVERIFY2(applied.ok(), qPrintable(applied.error));
    QCOMPARE(linkTarget(QDir(restored.path()).filePath("tracked.link")), workingTarget);
    QCOMPARE(linkTarget(QDir(restored.path()).filePath("new.link")), untrackedTarget);
    QVERIFY(!QFileInfo(QDir(restored.path()).filePath("deleted.link")).isSymLink());
    QCOMPARE(git(restored.path(), {"show", ":tracked.link"}), stagedTarget);
    QVERIFY(git(restored.path(), {"ls-files", "--stage", "selected.txt"}).startsWith("100755 "));
    QCOMPARE(read(QDir(restored.path()).filePath("selected.txt")), QByteArray("selected working\n"));
    QCOMPARE(read(external), QByteArray("external bytes must never be stashed\n"));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), saved.stashId);
#endif
  }
  void symbolicLinkSnapshotChecksLinkRatherThanTarget_data() {
    QTest::addColumn<QString>("change");
    QTest::newRow("link target changed") << QString("target");
    QTest::newRow("link replaced with ordinary file") << QString("type");
    QTest::newRow("referent changed") << QString("referent");
  }
  void symbolicLinkSnapshotChecksLinkRatherThanTarget() {
#ifndef Q_OS_UNIX
    QSKIP("Native link bytes are tested on Unix.");
#else
    QFETCH(QString, change);
    Fixture fixture;
    QTemporaryDir outside;
    const auto external = outside.filePath("external");
    write(external, "before\n");
    link(fixture.file("new.link"), QFile::encodeName(external));
    const auto prepared = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    if (change == "target") link(fixture.file("new.link"), "new-dangling-target");
    else if (change == "type") {
      QVERIFY(QFile::remove(fixture.file("new.link")));
      write(fixture.file("new.link"), QFile::encodeName(external));
    } else write(external, "changed externally\n");
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Reviewed link");
    if (change != "referent") {
      QVERIFY(!saved.ok());
      QVERIFY(!saved.changed);
      if (change == "target") QCOMPARE(linkTarget(fixture.file("new.link")), QByteArray("new-dangling-target"));
      else QCOMPARE(read(fixture.file("new.link")), QFile::encodeName(external));
      QCOMPARE(read(prepared.snapshot.indexPath), prepared.snapshot.indexBytes);
      QVERIFY(fixture.repo->stashes().isEmpty());
    } else {
      QVERIFY2(saved.ok(), qPrintable(saved.error));
      QCOMPARE(git(fixture.root, {"show", QString::fromLatin1(saved.stashId) + "^3:new.link"}), QFile::encodeName(external));
      QCOMPARE(read(external), QByteArray("changed externally\n"));
    }
#endif
  }
  void symbolicLinkTypeChangesRoundtrip_data() {
    QTest::addColumn<bool>("workingLink");
    QTest::newRow("ordinary to link") << true;
    QTest::newRow("link to executable") << false;
  }
  void symbolicLinkTypeChangesRoundtrip() {
#ifndef Q_OS_UNIX
    QSKIP("Native link bytes are tested on Unix.");
#else
    QFETCH(bool, workingLink);
    Fixture fixture;
    const auto path = fixture.file("type.txt");
    if (workingLink) write(path, "base regular\n");
    else link(path, "base-link-target");
    git(fixture.root, {"add", "type.txt"});
    git(fixture.root, {"commit", "-m", "Base type"});
    if (workingLink) link(path, "working-link-target");
    else {
      QVERIFY(QFile::remove(path));
      write(path, "working executable\n");
      QFile regular(path);
      QVERIFY(regular.setPermissions(regular.permissions() | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther));
    }
    const auto prepared = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Type change");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    const auto applied = git::SelectiveStash::apply(fixture.root, saved.stashId);
    QVERIFY2(applied.ok(), qPrintable(applied.error));
    if (workingLink) QCOMPARE(linkTarget(path), QByteArray("working-link-target"));
    else {
      QVERIFY(!QFileInfo(path).isSymLink());
      QVERIFY(QFileInfo(path).isExecutable());
      QCOMPARE(read(path), QByteArray("working executable\n"));
    }
#endif
  }
  void allChangesRoundtripWithFreshNativeIndex_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary") << false;
    QTest::newRow("split") << true;
  }
  void allChangesRoundtripWithFreshNativeIndex() {
    QFETCH(bool, split);
    Fixture fixture;
    // Populate libgit2's cached index before external Git changes it.
    fixture.repo->index();
    write(fixture.file("selected.txt"), "staged version\n");
    git(fixture.root, {"add", "selected.txt"});
    write(fixture.file("selected.txt"), "working version\r\nwithout newline");
    write(fixture.file("new[file].txt"), QByteArray("new\0bytes", 9));
    write(fixture.file(".gitignore"), "ignored.tmp\n");
    write(fixture.file("ignored.tmp"), "leave ignored\n");
    if (split) git(fixture.root, {"update-index", "--split-index"});
    const auto prepared = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    QVERIFY(prepared.snapshot.allChanges);
    QVERIFY(prepared.snapshot.paths.contains("new[file].txt"));
    QVERIFY(!prepared.snapshot.paths.contains("ignored.tmp"));
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Daily work description");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QVERIFY(saved.changed);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QVERIFY(!QFileInfo::exists(fixture.file("new[file].txt")));
    QCOMPARE(read(fixture.file("ignored.tmp")), QByteArray("leave ignored\n"));
    QVERIFY(git(fixture.root, {"status", "--porcelain", "--untracked-files=no"}).isEmpty());
    const auto restored = git::SelectiveStash::apply(fixture.root, saved.stashId);
    QVERIFY2(restored.ok(), qPrintable(restored.error));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("staged version\n"));
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("working version\r\nwithout newline"));
    QCOMPARE(read(fixture.file("new[file].txt")), QByteArray("new\0bytes", 9));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), saved.stashId);
  }
  void allChangesReviewRejectsNewUntrackedAndNoChanges() {
    Fixture fixture;
    const auto clean = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY(!clean.ok());
    QVERIFY(clean.error.contains("no changes", Qt::CaseInsensitive));
    write(fixture.file("selected.txt"), "reviewed\n");
    const auto prepared = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    write(fixture.file("new-after-review.txt"), "unreviewed\n");
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Must refuse");
    QVERIFY(!saved.ok());
    QVERIFY(!saved.changed);
    QVERIFY(fixture.repo->stashes().isEmpty());
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("reviewed\n"));
    QCOMPARE(read(fixture.file("new-after-review.txt")), QByteArray("unreviewed\n"));
  }
  void popConflictPreservesExactStash() {
    Fixture fixture;
    const auto id = fixture.stash("Saved change", "stash change\n");
    write(fixture.file("selected.txt"), "upstream change\n");
    git(fixture.root, {"add", "selected.txt"});
    git(fixture.root, {"commit", "-m", "Upstream"});
    const auto result = git::SelectiveStash::apply(fixture.root, id, true);
    QVERIFY(!result.ok());
    QVERIFY(result.changed);
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), id);
    QVERIFY(!git(fixture.root, {"ls-files", "--unmerged"}).isEmpty());
    QVERIFY(read(fixture.file("selected.txt")).contains("stash change"));
    const auto retry = git::SelectiveStash::apply(fixture.root, id, true);
    QVERIFY(!retry.ok());
    QVERIFY(!retry.changed);
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), id);
  }
  void anchoredRecoverySurvivesDropAndKeepsAnchor() {
    Fixture fixture;
    const auto id = fixture.stash("Recovery", "saved bytes\n");
    git(fixture.root, {"update-ref", "refs/git-manager/pull-stash/test", QString::fromLatin1(id)});
    git(fixture.root, {"stash", "drop"});
    const auto result = git::SelectiveStash::apply(fixture.root, id);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("saved bytes\n"));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/git-manager/pull-stash/test"}).trimmed(), id);
    QVERIFY(fixture.repo->stashes().isEmpty());
  }
  void workingOnlyApplyRequiresExplicitCallerChoice() {
    Fixture fixture;
    write(fixture.file("selected.txt"), "saved staged\n");
    git(fixture.root, {"add", "selected.txt"});
    write(fixture.file("selected.txt"), "saved working\n");
    const auto prepared = git::SelectiveStash::inspectAll(fixture.root);
    QVERIFY2(prepared.ok(), qPrintable(prepared.error));
    const auto saved = git::SelectiveStash::save(prepared.snapshot, "Index and working");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    write(fixture.file("selected.txt"), "upstream version\n");
    git(fixture.root, {"add", "selected.txt"});
    git(fixture.root, {"commit", "-m", "Upstream"});
    const auto index = read(prepared.snapshot.indexPath);
    const auto refused = git::SelectiveStash::apply(fixture.root, saved.stashId);
    QVERIFY(!refused.ok());
    QCOMPARE(read(prepared.snapshot.indexPath), index);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("upstream version\n"));
    QVERIFY(git(fixture.root, {"status", "--porcelain"}).isEmpty());
    const auto explicitWorkingOnly = git::SelectiveStash::apply(fixture.root, saved.stashId, false, false);
    QVERIFY(!explicitWorkingOnly.ok());
    QVERIFY(explicitWorkingOnly.changed);
    QVERIFY(!git(fixture.root, {"ls-files", "--unmerged"}).isEmpty());
    QCOMPARE(git(fixture.root, {"show", QString::fromLatin1(saved.stashId) + "^2:selected.txt"}), QByteArray("saved staged\n"));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), saved.stashId);
  }
  void normalStashAlwaysOffersDescriptionAndCancelPreservesBytes() {
    Fixture fixture;
    write(fixture.file("selected.txt"), "working\n");
    write(fixture.file("untracked.txt"), "untracked\n");
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    const auto indexPath = fixture.repo->dir().filePath("index");
    const auto indexBefore = read(indexPath);
    const auto headBefore = git(fixture.root, {"rev-parse", "HEAD"});
    view->promptToStash();
    auto dialog = view->findChild<QDialog *>("StashDialog");
    QVERIFY(dialog);
    auto message = dialog->findChild<QLineEdit *>("StashMessage");
    QVERIFY(message);
    message->setText("My daily work");
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!view->isRepositoryOperationRunning());
    QVERIFY(fixture.repo->stashes().isEmpty());
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("working\n"));
    QCOMPARE(read(fixture.file("untracked.txt")), QByteArray("untracked\n"));
    QCOMPARE(read(indexPath), indexBefore);
    QCOMPARE(git(fixture.root, {"rev-parse", "HEAD"}), headBefore);
    view->promptToStash();
    dialog = view->findChild<QDialog *>("StashDialog");
    QVERIFY(dialog);
    dialog->findChild<QLineEdit *>("StashMessage")->setText("My daily work");
    dialog->accept();
    // The native stash ref can become visible before Git finishes removing
    // untracked files and checking out tracked paths. Only the completed
    // worker guarantees cleanup and the verified real Index replacement.
    QVERIFY(view->isRepositoryOperationRunning());
    QTRY_VERIFY_WITH_TIMEOUT(!view->isRepositoryOperationRunning(), 10000);
    QVERIFY(!hasError(view, QString()));
    const auto stashes = fixture.repo->stashes();
    QCOMPARE(stashes.size(), 1);
    QVERIFY(stashes.first().summary().contains("My daily work"));
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QVERIFY(!QFileInfo::exists(fixture.file("untracked.txt")));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"rev-parse", "HEAD"}), headBefore);
    QVERIFY(git(fixture.root, {"status", "--porcelain"}).isEmpty());
    const auto id = stashes.first().id().toString();
    QCOMPARE(git(fixture.root, {"show", id + ":selected.txt"}), QByteArray("working\n"));
    QCOMPARE(git(fixture.root, {"show", id + "^2:selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", id + "^3:untracked.txt"}), QByteArray("untracked\n"));
    QVERIFY(!QFileInfo::exists(indexPath + ".lock"));
    QVERIFY(window->close());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void selectedFilesPreserveOtherStagingAndWorking_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("ordinary index") << false;
    QTest::newRow("split index") << true;
  }
  void selectedFilesPreserveOtherStagingAndWorking() {
    QFETCH(bool, split);
    Fixture fixture;
    const auto head = git(fixture.root, {"rev-parse", "HEAD"});
    const QByteArray staged("selected staged\r\n");
    const QByteArray working("\xEF\xBB\xBFselected working\r\nno newline");
    const QByteArray otherStaged("other staged\n"), otherWorking("other working\r\n");
    write(fixture.file("selected.txt"), staged);
    write(fixture.file("other.txt"), otherStaged);
    git(fixture.root, {"add", "--", "selected.txt", "other.txt"});
    write(fixture.file("selected.txt"), working);
    write(fixture.file("other.txt"), otherWorking);
    git(fixture.root, {"update-index", "--assume-unchanged", "assumed.txt"});
    git(fixture.root, {"update-index", "--skip-worktree", "skipped.txt"});
    write(fixture.file("assumed.txt"), "assumed working\n");
    write(fixture.file("skipped.txt"), "skipped working\n");
    if (split) git(fixture.root, {"update-index", "--split-index"});
    const auto flags = git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"});
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto beforeIndex = read(opened.snapshot.indexPath);
    QCOMPARE(beforeIndex, opened.snapshot.indexBytes);
    const auto saved = git::SelectiveStash::save(opened.snapshot, "Selected only");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QVERIFY(saved.changed);
    QVERIFY(!saved.stashId.isEmpty());
    QCOMPARE(git(fixture.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(read(fixture.file("other.txt")), otherWorking);
    QCOMPARE(git(fixture.root, {"show", ":other.txt"}), otherStaged);
    QCOMPARE(git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"}), flags);
    QCOMPARE(read(fixture.file("assumed.txt")), QByteArray("assumed working\n"));
    QCOMPARE(read(fixture.file("skipped.txt")), QByteArray("skipped working\n"));
    const auto id = QString::fromLatin1(saved.stashId);
    QCOMPARE(git(fixture.root, {"show", id + ":selected.txt"}), working);
    QCOMPARE(git(fixture.root, {"show", id + "^2:selected.txt"}), staged);
    QCOMPARE(git(fixture.root, {"show", id + ":other.txt"}), QByteArray("other.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", id + "^2:other.txt"}), QByteArray("other.txt base\n"));
    QTemporaryDir roundtrip;
    git(fixture.root, {"worktree", "add", "--detach", roundtrip.path(), "HEAD"});
    git(roundtrip.path(), {"stash", "apply", "--index", id});
    QCOMPARE(read(QDir(roundtrip.path()).filePath("selected.txt")), working);
    QCOMPARE(git(roundtrip.path(), {"show", ":selected.txt"}), staged);
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    QCOMPARE(read(fixture.file("other.txt")), otherWorking);
    QCOMPARE(git(fixture.root, {"show", ":other.txt"}), otherStaged);
    QCOMPARE(git(fixture.root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt", "assumed.txt", "skipped.txt"}), flags);
    QVERIFY(!QFileInfo::exists(opened.snapshot.indexPath + ".lock"));
  }
  void literalNamesUntrackedAndRemovedFiles() {
    Fixture fixture;
    const QString selected("odd\n[glob]*.txt"), untracked("-new\n[file].txt");
    write(fixture.file(selected), "literal base\n");
    write(fixture.file("oddXglobY.txt"), "neighbor base\n");
    git(fixture.root, {"add", "."});
    git(fixture.root, {"commit", "-m", "Literal paths"});
    write(fixture.file(selected), "literal working\n");
    write(fixture.file("oddXglobY.txt"), "neighbor working\n");
    write(fixture.file(untracked), QByteArray("untracked\0bytes", 15));
    write(fixture.file("unselected-new.txt"), "keep untracked\n");
    QVERIFY(QFile::remove(fixture.file("removed.txt")));
    const auto opened = git::SelectiveStash::inspect(fixture.root, {selected, untracked, "removed.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto saved = git::SelectiveStash::save(opened.snapshot, "Odd paths");
    QVERIFY2(saved.ok(), qPrintable(saved.error));
    QCOMPARE(read(fixture.file(selected)), QByteArray("literal base\n"));
    QCOMPARE(read(fixture.file("removed.txt")), QByteArray("removed.txt base\n"));
    QVERIFY(!QFileInfo::exists(fixture.file(untracked)));
    QCOMPARE(read(fixture.file("oddXglobY.txt")), QByteArray("neighbor working\n"));
    QCOMPARE(read(fixture.file("unselected-new.txt")), QByteArray("keep untracked\n"));
    git(fixture.root, {"stash", "apply", "--index", QString::fromLatin1(saved.stashId)});
    QCOMPARE(read(fixture.file(selected)), QByteArray("literal working\n"));
    QCOMPARE(read(fixture.file(untracked)), QByteArray("untracked\0bytes", 15));
    QVERIFY(!QFileInfo::exists(fixture.file("removed.txt")));
    QCOMPARE(read(fixture.file("oddXglobY.txt")), QByteArray("neighbor working\n"));
  }
  void staleAndLockedSelectionLeavesAllBytes_data() {
    QTest::addColumn<QString>("change");
    QTest::newRow("working changed") << QString("working");
    QTest::newRow("index changed") << QString("index");
    QTest::newRow("HEAD changed") << QString("head");
    QTest::newRow("index locked") << QString("lock");
  }
  void staleAndLockedSelectionLeavesAllBytes() {
    QFETCH(QString, change);
    Fixture fixture;
    write(fixture.file("selected.txt"), "selected staged\n");
    git(fixture.root, {"add", "--", "selected.txt"});
    write(fixture.file("selected.txt"), "selected working\n");
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    if (change == "working") write(fixture.file("selected.txt"), "new external working\n");
    if (change == "index") git(fixture.root, {"add", "--", "selected.txt"});
    if (change == "head") git(fixture.root, {"commit", "--allow-empty", "-m", "External commit"});
    if (change == "lock") write(opened.snapshot.indexPath + ".lock", "external lock\n");
    const auto index = read(opened.snapshot.indexPath), working = read(fixture.file("selected.txt"));
    const auto result = git::SelectiveStash::save(opened.snapshot, "Must not write");
    QVERIFY(!result.ok());
    QVERIFY(!result.changed);
    QVERIFY(result.stashId.isEmpty());
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(read(fixture.file("selected.txt")), working);
    QVERIFY(fixture.repo->stashes().isEmpty());
    if (change == "lock") QCOMPARE(read(opened.snapshot.indexPath + ".lock"), QByteArray("external lock\n"));
    else QVERIFY(!QFileInfo::exists(opened.snapshot.indexPath + ".lock"));
  }
  void renameOlderOidPreservesOrderMetadataAndDirtyState() {
    Fixture fixture;
    const auto target = fixture.stash("Older", "older\n");
    fixture.stash("Middle", "middle\n");
    fixture.stash("Newest", "newest\n");
    write(fixture.file("other.txt"), "other staged\n");
    git(fixture.root, {"add", "--", "other.txt"});
    write(fixture.file("other.txt"), "other working\n");
    const auto indexPath = QString::fromUtf8(git(fixture.root, {"rev-parse", "--path-format=absolute", "--git-path", "index"})).trimmed();
    const auto index = read(indexPath), working = read(fixture.file("other.txt"));
    const auto before = reflogLines(fixture.root);
    const auto ids = git(fixture.root, {"reflog", "show", "--format=%H", "refs/stash"}).split('\n');
    const auto result = git::SelectiveStash::rename(fixture.root, target, "Перейменований stash");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QVERIFY(result.changed);
    QVERIFY(result.stashId != target);
    const auto after = reflogLines(fixture.root);
    QCOMPARE(after.size(), before.size());
    const auto nextIds = git(fixture.root, {"reflog", "show", "--format=%H", "refs/stash"}).split('\n');
    QCOMPARE(nextIds[0], ids[0]);
    QCOMPARE(nextIds[1], ids[1]);
    QCOMPARE(nextIds[2], result.stashId);
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), ids[0]);
    for (int i = 0; i < before.size(); ++i) {
      QCOMPARE(after[i].mid(82, after[i].indexOf('\t') - 82), before[i].mid(82, before[i].indexOf('\t') - 82));
      if (i != 0) QCOMPARE(after[i].mid(after[i].indexOf('\t')), before[i].mid(before[i].indexOf('\t')));
    }
    QCOMPARE(commitHeaders(fixture.root, result.stashId), commitHeaders(fixture.root, target));
    QCOMPARE(git(fixture.root, {"show", "-s", "--format=%s", QString::fromLatin1(result.stashId)}).trimmed(), QString("Перейменований stash").toUtf8());
    QCOMPARE(read(indexPath), index);
    QCOMPARE(read(fixture.file("other.txt")), working);
  }
  void renameNewestMissingAndLockedTarget() {
    Fixture fixture;
    fixture.stash("Older", "older\n");
    const auto target = fixture.stash("Newest", "newest\n");
    const auto result = git::SelectiveStash::rename(fixture.root, target, "Renamed newest");
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/stash"}).trimmed(), result.stashId);
    const auto before = reflogLines(fixture.root);
    const auto missing = git::SelectiveStash::rename(fixture.root, target, "Missing old OID");
    QVERIFY(!missing.ok());
    QCOMPARE(reflogLines(fixture.root), before);
    const auto lock = QString::fromUtf8(git(fixture.root, {"rev-parse", "--path-format=absolute", "--git-path", "refs/stash.lock"})).trimmed();
    write(lock, "external lock\n");
    const auto locked = git::SelectiveStash::rename(fixture.root, result.stashId, "Locked");
    QVERIFY(!locked.ok());
    QCOMPARE(reflogLines(fixture.root), before);
    QCOMPARE(read(lock), QByteArray("external lock\n"));
  }
  void dialogsCancelAndRejectStaleSelection() {
    Fixture fixture;
    fixture.stash("Keep", "stored\n");
    write(fixture.file("selected.txt"), "working selected\n");
    const auto opened = git::SelectiveStash::inspect(fixture.root, {"selected.txt"});
    QVERIFY2(opened.ok(), qPrintable(opened.error));
    const auto index = read(opened.snapshot.indexPath);
    const auto log = reflogLines(fixture.root);
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, true);
    const auto tree = view->findChild<TreeView *>("Unstaged");
    QVERIFY(tree);
    const auto rows = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, QString("selected.txt"),
        1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!rows.isEmpty());
    tree->selectionModel()->setCurrentIndex(rows.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const auto local = window->menuBar()->findChild<QMenu *>("LocalMenu");
    QVERIFY(local);
    local->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    const auto stashSelection = window->menuBar()->findChild<QAction *>("command.stashSelection");
    const auto renameAction = window->menuBar()->findChild<QAction *>("command.renameStash");
    QVERIFY(stashSelection && stashSelection->isEnabled());
    QVERIFY(renameAction && !renameAction->isEnabled());
    stashSelection->trigger();
    local->hide();
    auto selection = view->findChild<QDialog *>("StashSelectionDialog");
    QVERIFY(selection);
    selection->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("working selected\n"));
    const auto stash = fixture.repo->stashes().first();
    const auto references = view->navigationWidget()->findChild<ReferenceView *>();
    QVERIFY(references);
    const auto matches = references->model()->match(references->model()->index(0, 0), ReferenceView::StashIdRole,
        stash.id().toString(), 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    references->setCurrentIndex(matches.first());
    QTRY_COMPARE(view->selectedStash().id(), stash.id());
    local->popup(window->mapToGlobal(QPoint(100, 100)));
    QCoreApplication::processEvents();
    QVERIFY(renameAction->isEnabled());
    QVERIFY(!stashSelection->isEnabled());
    renameAction->trigger();
    local->hide();
    const auto rename = view->findChild<QInputDialog *>("RenameStashDialog");
    QVERIFY(rename);
    rename->setTextValue("Must not rename");
    rename->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    view->selectReference(fixture.repo->head());
    view->selectFirstCommit();
    Test::refresh(view, true);
    view->promptToStashSelection({"selected.txt"});
    selection = view->findChild<QDialog *>("StashSelectionDialog");
    QVERIFY(selection);
    write(fixture.file("selected.txt"), "changed after dialog\n");
    selection->accept();
    QTRY_VERIFY_WITH_TIMEOUT(hasError(view, "changed"), 10000);
    QCOMPARE(read(opened.snapshot.indexPath), index);
    QCOMPARE(reflogLines(fixture.root), log);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("changed after dialog\n"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void renameDialogKeepsOidAfterExternalPush() {
    Fixture fixture;
    fixture.stash("Original selected stash", "old working\n");
    const auto selected = fixture.repo->stashes().first();
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, false);
    view->promptToRenameStash(selected);
    const auto dialog = view->findChild<QInputDialog *>("RenameStashDialog");
    QVERIFY(dialog);
    const auto newest = fixture.stash("New external stash", "external stash\n");
    dialog->setTextValue("Renamed older selection");
    dialog->accept();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.repo->stashes().size() == 2 &&
        fixture.repo->stashes()[1].summary() == "Renamed older selection", 10000);
    QCOMPARE(fixture.repo->stashes()[0].id().toString().toLatin1(), newest);
    QCOMPARE(read(fixture.file("selected.txt")), QByteArray("selected.txt base\n"));
    QCOMPARE(git(fixture.root, {"show", ":selected.txt"}), QByteArray("selected.txt base\n"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestSelectiveStash)
#include "SelectiveStash.moc"
