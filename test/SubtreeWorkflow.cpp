// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/SubtreeWorkflow.h"
#include "git/Config.h"
#include "ui/SubtreeDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "git/Branch.h"
#include <QAction>
#include <QScopeGuard>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QSignalSpy>

class TestSubtreeWorkflow : public QObject {
  Q_OBJECT
  using Workflow = git::SubtreeWorkflow;
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process; auto env = QProcessEnvironment::systemEnvironment(); env.insert("GIT_OPTIONAL_LOCKS", "0");
    process.setProcessEnvironment(env); process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static void commit(const QString &root, const QString &message) {
    git(root, {"add", "-u"}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", message});
  }
  struct Fixture {
    Test::ScratchRepository main, library;
    QTemporaryDir storage;
    QString root, upstream, bare;
    Fixture() {
      root = main->workdir().path(); upstream = library->workdir().path(); bare = storage.filePath("upstream.git");
      for (const auto &dir : {root, upstream}) git(dir, {"symbolic-ref", "HEAD", "refs/heads/main"});
      write(QDir(root).filePath("app.txt"), "application\r\nlast"); git(root, {"add", "."}); commit(root, "Application");
      write(QDir(upstream).filePath("lib.txt"), "library base\n"); git(upstream, {"add", "."}); commit(upstream, "Library base");
      git(storage.path(), {"clone", "--bare", upstream, bare});
    }
    Workflow::Options add(bool squash = false) const {
      Workflow::Options o; o.action = Workflow::Add; o.prefix = "vendor/lib.foo"; o.remote = "library";
      o.repository = bare; o.branch = "main"; o.localBranch = "subtrees/library"; o.squash = squash; return o;
    }
    QByteArray index(const QString &at = {}) const {
      const auto dir = at.isEmpty() ? root : at;
      return read(QString::fromUtf8(git(dir, {"rev-parse", "--path-format=absolute", "--git-path", "index"})));
    }
    QByteArray config() { return read(main->dir().filePath("config")); }
  };
private slots:
  void completedSubtreeAddClosesDialog() {
    Fixture f; auto o = f.add();
    Workflow::Record record; record.prefix = o.prefix; record.remote = o.remote;
    record.branch = o.branch; record.localBranch = o.localBranch;
    QPointer<SubtreeDialog> dialog = new SubtreeDialog(static_cast<git::Repository>(f.main), Workflow::Add, record);
    dialog->show(); QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto prefix = dialog->findChild<QComboBox *>("SubtreePrefix");
    QTRY_VERIFY_WITH_TIMEOUT(prefix->isEnabled(), 10000); prefix->setEditText(o.prefix);
    dialog->findChild<QComboBox *>("SubtreeRemote")->setEditText(o.remote);
    auto repository = dialog->findChild<QLineEdit *>("SubtreeRepository"); QVERIFY(repository); repository->setText(o.repository);
    dialog->findChild<QLineEdit *>("SubtreeRemoteBranch")->setText(o.branch);
    auto run = dialog->findChild<QPushButton *>("RunSubtree"); QTRY_VERIFY(run->isEnabled()); run->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QPushButton *>("ConfirmRunSubtree"), 10000);
    dialog->findChild<QPushButton *>("ConfirmRunSubtree")->click();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 15000);
    QCOMPARE(read(QDir(f.root).filePath(o.prefix + "/lib.txt")), QByteArray("library base\n"));
    QVERIFY(git(f.root, {"status", "--porcelain"}).isEmpty());
    QCOMPARE(read(QDir(f.root).filePath("app.txt")), QByteArray("application\r\nlast"));
  }
  void genericIntegrationReviewsAndCompletesNativePending_data() {
    QTest::addColumn<QString>("mode");
    for (const auto &mode : {"full merge commit", "squash-import merge commit", "cherry conflict commit", "cherry conflict abort"})
      QTest::newRow(mode) << QString(mode);
  }
  void genericIntegrationReviewsAndCompletesNativePending() {
    QFETCH(QString, mode); Fixture f; const bool cherry = mode.startsWith("cherry");
    auto o = f.add(mode.startsWith("squash")); o.localBranch.clear();
    auto result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    const auto file = QDir(f.root).filePath(o.prefix + "/lib.txt");
    if (cherry) { write(file, "local conflicting edit\n"); commit(f.root, "Local conflict side"); }
    write(QDir(f.upstream).filePath("lib.txt"), "remote integration\n"); git(f.upstream, {"add", "lib.txt"});
    git(f.upstream, {"-c", "commit.gpgsign=false", "commit", "-m", "Library source message", "--author", "Library Source <source@example.invalid>", "--date", "2001-02-03T04:05:06+02:00"});
    git(f.upstream, {"push", f.bare, "main"}); git(f.root, {"fetch", "library"});
    f.main->appConfig().setValue("autofetch.enable", false); f.main->appConfig().setValue("autopush.enable", true);
    const auto source = QString::fromLatin1(git(f.upstream, {"rev-parse", "HEAD"}));
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = f.index(), remote = git(f.bare, {"show-ref"}), outside = read(QDir(f.root).filePath("app.txt"));
    QPointer<MainWindow> window = new MainWindow(f.main); window->show();
    const auto close = qScopeGuard([&] { if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); } });
    QVERIFY(QTest::qWaitForWindowExposed(window)); auto view = window->currentView(); Test::refresh(view, false);
    QSignalSpy transfers(view, &RepoView::remoteOperationFinished); int completed = 0;
    if (cherry) view->cherryPick(f.main->lookupCommit(source));
    else view->merge(RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward | RepoView::NoCommit,
        f.main->lookupRef("refs/remotes/library/main"), {}, nullptr, [&] { ++completed; });
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<SubtreeDialog *>(), 15000);
    QPointer<SubtreeDialog> dialog = view->findChild<SubtreeDialog *>();
    auto run = dialog->findChild<QPushButton *>("RunSubtree"); QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 15000);
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      const auto name = QString(mode).replace(' ', '-');
      QVERIFY(dialog->grab().save(QDir(screenshots).filePath("subtree-" + name + ".png")));
    }
    QCOMPARE(dialog->findChild<QComboBox *>("SubtreePrefix")->currentText(), o.prefix);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(f.index(), index);
    run->click(); QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QMessageBox *>("ConfirmSubtreeOperation"), 15000);
    dialog->findChild<QMessageBox *>("ConfirmSubtreeOperation")->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(f.index(), index); QCOMPARE(git(f.bare, {"show-ref"}), remote);
    run->click(); QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QPushButton *>("ConfirmRunSubtree"), 15000);
    QSignalSpy integration(dialog, &SubtreeDialog::integrationFinished);
    dialog->findChild<QPushButton *>("ConfirmRunSubtree")->click();
    QTRY_COMPARE_WITH_TIMEOUT(integration.size(), 1, 15000);
    QCOMPARE(integration.first()[0].toBool(), !cherry); QVERIFY(integration.first()[1].toBool());
    auto pending = Workflow::pending(f.root); QVERIFY2(pending.active, qPrintable(pending.error));
    QVERIFY(view->hasSubtreeIntegrationPending()); QCOMPARE(completed, 0);
    dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(!dialog);
    if (mode.endsWith("abort")) {
      auto abort = window->findChild<QAction *>("command.abortMerge"); QVERIFY(abort && abort->isEnabled()); abort->trigger();
      QTRY_VERIFY_WITH_TIMEOUT(!view->hasSubtreeIntegrationPending(), 15000);
      QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(file), QByteArray("local conflicting edit\n"));
      QVERIFY(git(f.root, {"diff", "--cached", "--name-only"}).isEmpty());
    } else {
      if (cherry) {
        auto cached = f.main->index(); QVERIFY(cached.reload()); QVERIFY(cached.hasConflicts());
        write(file, "resolved subtree\n"); git(f.root, {"add", "--", o.prefix + "/lib.txt"});
        QVERIFY(git(f.root, {"ls-files", "--unmerged"}).isEmpty());
        QVERIFY(cached.hasConflicts());
      }
      const bool cachedConflicts = f.main->index().hasConflicts();
      QVERIFY2(view->commit(QStringLiteral("Reviewed subtree integration")),
          qPrintable(QString("Commit failed; cached conflicts before completion: %1; native error: %2")
              .arg(cachedConflicts).arg(git::Repository::lastError())));
      QTRY_VERIFY_WITH_TIMEOUT(!view->isCommitJobRunning(), 15000);
      QTRY_VERIFY_WITH_TIMEOUT(!view->hasSubtreeIntegrationPending(), 15000);
      const auto parents = git(f.root, {"rev-list", "--parents", "-n1", "HEAD"}).split(' '); QCOMPARE(parents.size(), cherry ? 2 : 3);
      if (!cherry) QCOMPARE(git(f.root, {"rev-parse", "HEAD^2"}), pending.mergeTarget.toLatin1());
      else QCOMPARE(git(f.root, {"show", "-s", "--format=%an <%ae>%n%aI", "HEAD"}), git(f.upstream, {"show", "-s", "--format=%an <%ae>%n%aI", "HEAD"}));
      QCOMPARE(read(file), cherry ? QByteArray("resolved subtree\n") : QByteArray("remote integration\n"));
      QCOMPARE(git(f.root, {"show", "HEAD:" + o.prefix + "/lib.txt"}),
          cherry ? QByteArray("resolved subtree") : QByteArray("remote integration"));
    }
    QTest::qWait(100); QCOMPARE(completed, 0); QCOMPARE(git(f.bare, {"show-ref"}), remote); QCOMPARE(read(QDir(f.root).filePath("app.txt")), outside);
    for (const auto &event : transfers) QVERIFY(event[0].toString() != "push");
  }
  void fullAndSquashRoundTrip_data() {
    QTest::addColumn<bool>("squash"); QTest::newRow("full history split-index") << false; QTest::newRow("squash") << true;
  }
  void fullAndSquashRoundTrip() {
    QFETCH(bool, squash);
    Fixture f; auto o = f.add(squash);
    if (!squash) git(f.root, {"update-index", "--split-index"});
    const auto app = read(QDir(f.root).filePath("app.txt"));
    write(QDir(f.root).filePath("untracked-outside.txt"), "outside stays\n");
    const auto remoteBefore = git(f.bare, {"rev-parse", "main"});
    auto result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(read(QDir(f.root).filePath(o.prefix + "/lib.txt")), QByteArray("library base\n"));
    QCOMPARE(git(f.bare, {"rev-parse", "main"}), remoteBefore);
    QCOMPARE(git(f.root, {"config", "branch.subtrees/library.remote"}), QByteArray("library"));
    QCOMPARE(git(f.root, {"config", "branch.subtrees/library.merge"}), QByteArray("refs/heads/main"));
    auto records = Workflow::list(f.root); QCOMPARE(records.size(), 1); QCOMPARE(records.first().prefix, o.prefix); QCOMPARE(records.first().squash, squash);
    const auto nativeHead = git(f.root, {"rev-parse", "HEAD"});
    write(QDir(f.root).filePath(o.prefix + "/lib.txt"), "main subtree change\n"); commit(f.root, "Change embedded library");
    o.action = Workflow::Split; o.rejoin = true; o.annotate = "[library] ";
    result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    const auto split = git(f.root, {"rev-parse", "refs/heads/" + o.localBranch}); QCOMPARE(split, result.splitId);
    QCOMPARE(git(f.root, {"show", o.localBranch + ":lib.txt"}), QByteArray("main subtree change"));
    QCOMPARE(git(f.root, {"ls-tree", "--name-only", o.localBranch}), QByteArray("lib.txt"));
    QVERIFY(git(f.root, {"rev-parse", "HEAD"}) != nativeHead);
    o.action = Workflow::Push; const auto head = git(f.root, {"rev-parse", "HEAD"}), index = f.index();
    result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(f.bare, {"rev-parse", "main"}), split); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(f.index(), index); QCOMPARE(git(f.root, {"rev-parse", o.localBranch}), split);
    git(f.upstream, {"fetch", f.bare, "main"}); git(f.upstream, {"reset", "--hard", "FETCH_HEAD"});
    write(QDir(f.upstream).filePath("lib.txt"), "remote follow-up\n"); commit(f.upstream, "Remote library update");
    git(f.upstream, {"push", f.bare, "main"});
    o.action = Workflow::Pull; result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(read(QDir(f.root).filePath(o.prefix + "/lib.txt")), QByteArray("remote follow-up\n"));
    QCOMPARE(read(QDir(f.root).filePath("app.txt")), app);
    QCOMPARE(read(QDir(f.root).filePath("untracked-outside.txt")), QByteArray("outside stays\n"));
    QVERIFY(git(f.root, {"status", "--porcelain", "--untracked-files=no"}).isEmpty());
    // Existing native imports remain discoverable without application metadata.
    const auto key = "gitmanager.subtree-" + QString::fromLatin1(QCryptographicHash::hash(o.prefix.toUtf8(), QCryptographicHash::Sha256).toHex());
    git(f.root, {"config", "--remove-section", key});
    records = Workflow::list(f.root); QCOMPARE(records.size(), 1); QCOMPARE(records.first().prefix, o.prefix); QVERIFY(!records.first().splitId.isEmpty());
  }
  void staleLocksDirtyAndPrefixGuards() {
    Fixture f; auto o = f.add();
    auto bad = o; bad.remote = "missing"; bad.repository = f.storage.filePath("missing.git");
    const auto initialHead = git(f.root, {"rev-parse", "HEAD"}), initialConfig = f.config();
    auto failed = Workflow::inspect(f.root, bad); QVERIFY2(failed.ok(), qPrintable(failed.error));
    failed = Workflow::execute(failed.snapshot); QVERIFY(!failed.ok()); QCOMPARE(f.config(), initialConfig); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), initialHead);
    auto snapshot = Workflow::inspect(f.root, o); QVERIFY2(snapshot.ok(), qPrintable(snapshot.error));
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "External commit"});
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = f.index(), config = f.config();
    QVERIFY(!Workflow::execute(snapshot.snapshot).ok()); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(f.index(), index); QCOMPARE(f.config(), config);
    write(f.main->dir().filePath("index.lock"), "busy"); QVERIFY(!Workflow::inspect(f.root, o).ok()); QVERIFY(QFile::remove(f.main->dir().filePath("index.lock")));
    write(QDir(f.root).filePath("app.txt"), "dirty staged bytes\n"); git(f.root, {"add", "app.txt"});
    write(QDir(f.root).filePath("app.txt"), "dirty working bytes\n"); const auto dirtyIndex = f.index();
    QVERIFY(!Workflow::inspect(f.root, o).ok()); QCOMPARE(f.index(), dirtyIndex); QCOMPARE(read(QDir(f.root).filePath("app.txt")), QByteArray("dirty working bytes\n"));
    git(f.root, {"reset", "--hard", "HEAD"});
    for (const auto &prefix : {"../escape", ".git/vendor", "/absolute", "app.txt/lib"}) { o.prefix = prefix; QVERIFY(!Workflow::inspect(f.root, o).ok()); }
    o = f.add(); QVERIFY(QDir().mkpath(QDir(f.root).filePath(o.prefix))); QVERIFY(!Workflow::inspect(f.root, o).ok());
    QVERIFY(QDir(QDir(f.root).filePath("vendor")).removeRecursively());
    QVERIFY(QFile::link(f.storage.path(), QDir(f.root).filePath("vendor"))); QVERIFY(!Workflow::inspect(f.root, o).ok()); QVERIFY(QFile::remove(QDir(f.root).filePath("vendor")));
    o.prefix = "vendor/lib[1]"; QVERIFY(!Workflow::inspect(f.root, o).ok());
    // A dot is supported unless native grep really aliases another import.
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Ambiguous trailer", "-m", "git-subtree-dir: vendor/libXfoo"});
    o = f.add(); const auto ambiguous = Workflow::inspect(f.root, o); QVERIFY(!ambiguous.ok()); QVERIFY(ambiguous.error.contains("also matches"));
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath(o.prefix))); QVERIFY(git(f.root, {"remote"}).isEmpty());
    git(f.root, {"bisect", "start", "--no-checkout"});
    const auto pending = Workflow::inspect(f.root, f.add());
    QVERIFY(!pending.ok()); QVERIFY(pending.error.contains("pending Git operation"));
    git(f.root, {"bisect", "reset"});
  }
  void pullConflictRetainsNativeRecoveryState() {
    Fixture f; auto o = f.add(true); o.localBranch.clear();
    auto result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error));
    write(QDir(f.root).filePath(o.prefix + "/lib.txt"), "local conflicting edit\n"); commit(f.root, "Local conflict side");
    write(QDir(f.upstream).filePath("lib.txt"), "remote conflicting edit\n"); commit(f.upstream, "Remote conflict side"); git(f.upstream, {"push", f.bare, "main"});
    const auto remoteHead = git(f.bare, {"rev-parse", "main"}), pushIndex = f.index();
    const auto pushHead = git(f.root, {"rev-parse", "HEAD"}), pushConfig = f.config(); o.action = Workflow::Push;
    result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error)); result = Workflow::execute(result.snapshot);
    QVERIFY(!result.ok()); QCOMPARE(git(f.bare, {"rev-parse", "main"}), remoteHead);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), pushHead); QCOMPARE(f.index(), pushIndex); QCOMPARE(f.config(), pushConfig);
    const auto head = git(f.root, {"rev-parse", "HEAD"}), config = f.config(); o.action = Workflow::Pull;
    result = Workflow::inspect(f.root, o); QVERIFY2(result.ok(), qPrintable(result.error)); result = Workflow::execute(result.snapshot);
    QVERIFY(!result.ok()); QVERIFY(result.conflicts); QVERIFY(result.changed); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(f.config(), config);
    QVERIFY(!git(f.root, {"ls-files", "--unmerged"}).isEmpty()); QVERIFY(read(QDir(f.root).filePath(o.prefix + "/lib.txt")).contains("<<<<<<<"));
    QVERIFY(QFileInfo::exists(f.main->dir().filePath("MERGE_HEAD"))); QVERIFY(!Workflow::inspect(f.root, o).ok());
  }
  void linkedWorktreeAndCancelConfirmation() {
    Fixture f; QTemporaryDir linked; const auto root = linked.filePath("linked");
    git(f.root, {"worktree", "add", "-b", "linked-test", root});
    const auto originalHead = git(f.root, {"rev-parse", "HEAD"}), originalIndex = f.index();
    auto o = f.add(true); o.localBranch.clear(); auto result = Workflow::inspect(root, o); QVERIFY2(result.ok(), qPrintable(result.error));
    result = Workflow::execute(result.snapshot); QVERIFY2(result.ok(), qPrintable(result.error + result.output));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), originalHead); QCOMPARE(f.index(), originalIndex);
    QCOMPARE(read(QDir(root).filePath(o.prefix + "/lib.txt")), QByteArray("library base\n"));
    SubtreeDialog dialog(static_cast<git::Repository>(f.main), Workflow::Add); dialog.setAttribute(Qt::WA_DeleteOnClose, false); dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto prefix = dialog.findChild<QComboBox *>("SubtreePrefix"); auto run = dialog.findChild<QPushButton *>("RunSubtree");
    QTRY_VERIFY_WITH_TIMEOUT(prefix->isEnabled(), 10000); prefix->setEditText("vendor/another");
    dialog.findChild<QComboBox *>("SubtreeRemote")->setEditText("library");
    dialog.findChild<QLineEdit *>("SubtreeRemoteBranch")->setText("main");
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) { QVERIFY(QDir().mkpath(shots)); QVERIFY(dialog.grab().save(QDir(shots).filePath("subtree-add.png"))); }
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = f.index(), config = f.config();
    run->click(); QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QMessageBox *>("ConfirmSubtreeOperation"), 10000);
    dialog.findChild<QMessageBox *>("ConfirmSubtreeOperation")->reject();
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(f.index(), index); QCOMPARE(f.config(), config);
    QVERIFY(!QFileInfo::exists(QDir(f.root).filePath("vendor/another"))); dialog.reject();
  }
};
TEST_MAIN(TestSubtreeWorkflow)
#include "SubtreeWorkflow.moc"
