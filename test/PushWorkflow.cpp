// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/RemoteCallbacks.h"
#include "dialogs/ConfigDialog.h"
#include "dialogs/NewBranchDialog.h"
#include "ui/ReferenceList.h"
#include "git/Config.h"
#include "git/Branch.h"
#include <QFile>
#include <QCheckBox>
#include <QLineEdit>
#include <QHostAddress>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include "log/LogEntry.h"

class TestPushWorkflow : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args, int expected = 0) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode() != expected)
      qFatal("Fixture Git failed in %s: git %s (expected %d, actual %d): %s",
          qPrintable(root), qPrintable(args.join(' ')), expected, process.exitCode(),
          process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes, bool executable = false) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
    if (executable) file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QTemporaryDir storage;
    QString root, bare;
    QPointer<MainWindow> window;
    Fixture(const QString &remote = "origin") {
      root = repo->workdir().path(); bare = storage.filePath("remote.git");
      repo->appConfig().setValue("autofetch.enable", false);
      write(QDir(root).filePath("file.txt"), "base\n");
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"});
      git(storage.path(), {"init", "--bare", "-b", "main", bare});
      if (!remote.isEmpty()) git(root, {"remote", "add", remote, bare});
    }
    ~Fixture() {
      if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    }
    RepoView *open(const git::Repository &selected = {}) {
      const auto actual = selected.isValid() ? selected : static_cast<git::Repository>(repo);
      actual.appConfig().setValue("autofetch.enable", false);
      window = new MainWindow(actual); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window did not open");
      auto view = window->currentView();
      if (!actual.isBare()) Test::refresh(view, false);
      return view;
    }
    void gateHook() {
      write(repo->dir().filePath("hooks/pre-push"),
          "#!/bin/sh\nprintf ready > gate-ready\nwhile [ ! -f gate-release ]; do sleep 0.01; done\nexit 0\n", true);
    }
    void release() { write(QDir(root).filePath("gate-release"), "release\n"); }
    QByteArray config(const QString &key) { return repo->gitConfig().value<QString>(key).toUtf8(); }
  };
  static QMessageBox *errorDialog(RepoView *view) { return view->findChild<QMessageBox *>("PushErrorDialog"); }
private slots:
  void ordinaryFirstPushCreatesTrackingOnlyAfterSuccess_data() {
    QTest::addColumn<QString>("remote");
    QTest::newRow("origin") << QString("origin");
    QTest::newRow("sole named remote") << QString("backup");
  }
  void ordinaryFirstPushCreatesTrackingOnlyAfterSuccess() {
    QFETCH(QString, remote);
    Fixture f(remote);
    auto view = f.open();
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push();
    QVERIFY(f.config("branch.main.remote").isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(finished.first()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), head);
    QCOMPARE(f.config("branch.main.remote"), remote.toUtf8());
    QCOMPARE(f.config("branch.main.merge"), QByteArray("refs/heads/main"));
    QVERIFY(git::Branch(f.repo->head()).upstream().isValid());
    QVERIFY(!errorDialog(view));
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("main"));
  }
  void configuredTrackingWithoutCachedRefUsesItsRemoteAndTarget() {
    Fixture f;
    const auto backup = f.storage.filePath("backup.git");
    git(f.storage.path(), {"init", "--bare", backup});
    git(f.root, {"remote", "add", "backup", backup});
    git(f.root, {"config", "branch.main.remote", "backup"});
    git(f.root, {"config", "branch.main.merge", "refs/heads/deploy"});
    QVERIFY(!git::Branch(f.repo->head()).upstream().isValid());
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push();
    auto review = view->findChild<QMessageBox *>("PushDestinationReviewDialog"); QVERIFY(review);
    QVERIFY(git(backup, {"for-each-ref", "--format=%(refname)"}).isEmpty());
    review->findChild<QPushButton *>("PushConfiguredDestination")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(finished.first()[1].toBool());
    QCOMPARE(git(backup, {"rev-parse", "refs/heads/deploy"}), git(f.root, {"rev-parse", "HEAD"}));
    QVERIFY(git(f.bare, {"for-each-ref", "--format=%(refname)"}).isEmpty());
    QCOMPARE(f.config("branch.main.remote"), QByteArray("backup"));
    QCOMPARE(f.config("branch.main.merge"), QByteArray("refs/heads/deploy"));
  }
  void localCreationRequiresExplicitTracking() {
    Fixture f;
    git(f.root, {"push", "--set-upstream", "origin", "main"});
    git(f.root, {"config", "branch.autoSetupMerge", "inherit"});
    auto view = f.open();
    view->promptToCreateBranch();
    QPointer<NewBranchDialog> dialog = view->findChild<NewBranchDialog *>(); QVERIFY(dialog);
    const auto track = dialog->findChild<QCheckBox *>("NewBranchTrack"); QVERIFY(track && !track->isChecked());
    dialog->findChild<QLineEdit *>("NewBranchName")->setText("feature/local");
    QVERIFY(!dialog->upstream().isValid());
    dialog->findChild<QPushButton *>("CreateBranch")->click();
    QTRY_COMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("feature/local"));
    QVERIFY(f.config("branch.feature/local.remote").isEmpty());
    QVERIFY(f.config("branch.feature/local.merge").isEmpty());
    QTRY_VERIFY(dialog.isNull());
    view->promptToCreateBranch();
    dialog = view->findChild<NewBranchDialog *>(); QVERIFY(dialog);
    dialog->findChild<QCheckBox *>("NewBranchTrack")->setChecked(true);
    dialog->findChild<ReferenceList *>("NewBranchUpstream")->select(f.repo->lookupRef("refs/remotes/origin/main"));
    dialog->findChild<QLineEdit *>("NewBranchName")->setText("explicit-track");
    dialog->findChild<QPushButton *>("CreateBranch")->click();
    QTRY_COMPARE(f.config("branch.explicit-track.merge"), QByteArray("refs/heads/main"));
    QCOMPARE(f.config("branch.explicit-track.remote"), QByteArray("origin"));
  }
  void differentUpstreamRequiresReviewedDestination_data() {
    QTest::addColumn<QString>("choice");
    for (const auto choice : {"cancel", "escape", "configured", "publish", "reject", "config-changed", "branch-changed", "remote-changed"})
      QTest::newRow(choice) << QString(choice);
  }
  void differentUpstreamRequiresReviewedDestination() {
    QFETCH(QString, choice);
    Fixture f;
    git(f.root, {"push", "--set-upstream", "origin", "main"});
    const auto base = git(f.bare, {"rev-parse", "refs/heads/main"});
    git(f.root, {"checkout", "-b", "feature/topic"});
    git(f.root, {"branch", "--set-upstream-to=origin/main"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Feature"});
    const auto feature = git(f.root, {"rev-parse", "HEAD"});
    if (choice == "reject") write(f.repo->dir().filePath("hooks/pre-push"), "#!/bin/sh\necho rejected-by-project-policy >&2\nexit 1\n", true);
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push();
    auto review = view->findChild<QMessageBox *>("PushDestinationReviewDialog"); QVERIFY(review && review->isVisible());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), base);
    QVERIFY(git(f.bare, {"for-each-ref", "--format=%(refname)", "refs/heads/feature/topic"}).isEmpty());
    QCOMPARE(f.config("branch.feature/topic.merge"), QByteArray("refs/heads/main"));
    QCOMPARE(finished.size(), 0);
    if (choice == "cancel" || choice == "escape") {
      if (choice == "escape") QTest::keyClick(review, Qt::Key_Escape);
      else review->button(QMessageBox::Cancel)->click();
      QCOMPARE(finished.size(), 0);
      QCOMPARE(f.config("branch.feature/topic.merge"), QByteArray("refs/heads/main"));
      QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), base);
      return;
    }
    if (choice == "config-changed") git(f.root, {"config", "branch.feature/topic.merge", "refs/heads/changed"});
    if (choice == "branch-changed") git(f.root, {"checkout", "main"});
    if (choice == "remote-changed") git(f.root, {"remote", "set-url", "origin", f.storage.filePath("changed.git")});
    review->findChild<QPushButton *>(choice == "configured" ? "PushConfiguredDestination" : "PublishSameNameAndTrack")->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    const bool success = choice == "configured" || choice == "publish";
    QCOMPARE(finished.last()[1].toBool(), success);
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), choice == "configured" ? feature : base);
    if (choice == "publish") {
      QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/feature/topic"}), feature);
      QCOMPARE(f.config("branch.feature/topic.merge"), QByteArray("refs/heads/feature/topic"));
    } else {
      QVERIFY(git(f.bare, {"for-each-ref", "--format=%(refname)", "refs/heads/feature/topic"}).isEmpty());
      QCOMPARE(f.config("branch.feature/topic.merge"), choice == "config-changed" ? QByteArray("refs/heads/changed") : QByteArray("refs/heads/main"));
    }
  }
  void ordinaryPushToExistingRemoteBranchRepairsMissingTracking() {
    Fixture f;
    // CLI publication without -u creates the remote branch and cached ref,
    // but leaves the local branch without upstream configuration.
    git(f.root, {"push", "origin", "main"});
    QVERIFY(f.config("branch.main.remote").isEmpty());
    QVERIFY(f.config("branch.main.merge").isEmpty());
    const auto remoteHead = git(f.bare, {"rev-parse", "refs/heads/main"});
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(finished.last()[1].toBool());
    QCOMPARE(f.config("branch.main.remote"), QByteArray("origin"));
    QCOMPARE(f.config("branch.main.merge"), QByteArray("refs/heads/main"));
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), remoteHead);
    QVERIFY(git::Branch(f.repo->head()).upstream().isValid());
  }
  void firstPushFailuresNeverSetTracking_data() {
    QTest::addColumn<QString>("failure");
    QTest::newRow("non fast-forward") << QString("diverged");
    QTest::newRow("transport") << QString("transport");
    QTest::newRow("pre-push stdout") << QString("hook");
  }
  void firstPushFailuresNeverSetTracking() {
    QFETCH(QString, failure);
    Fixture f;
    QByteArray remoteHead;
    if (failure == "diverged") {
      const auto other = f.storage.filePath("other");
      git(f.storage.path(), {"clone", f.bare, other});
      git(other, {"config", "user.name", "Push Fixture"}); git(other, {"config", "user.email", "push@example.invalid"});
      write(QDir(other).filePath("remote.txt"), "remote history\n"); git(other, {"add", "."});
      git(other, {"-c", "commit.gpgsign=false", "commit", "-m", "Remote root"});
      git(other, {"push", "origin", "main"}); remoteHead = git(f.bare, {"rev-parse", "refs/heads/main"});
    }
    if (failure == "transport") git(f.root, {"remote", "set-url", "origin", f.storage.filePath("missing.git")});
    if (failure == "hook") write(f.repo->dir().filePath("hooks/pre-push"), "#!/bin/sh\necho project-policy-explanation\nexit 1\n", true);
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(); QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.first()[1].toBool());
    QVERIFY(f.config("branch.main.remote").isEmpty()); QVERIFY(f.config("branch.main.merge").isEmpty());
    auto dialog = errorDialog(view); QVERIFY(dialog && dialog->isVisible());
    QVERIFY(!dialog->text().isEmpty()); QVERIFY(dialog->detailedText().contains("Destination: refs/heads/main"));
    if (failure == "hook") QVERIFY(dialog->detailedText().contains("project-policy-explanation"));
    if (!remoteHead.isEmpty()) QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), remoteHead);
    else QVERIFY(git(f.bare, {"for-each-ref", "--format=%(refname)"}).isEmpty());
    if (failure == "diverged") QVERIFY(dialog->findChild<QPushButton *>("ReviewRejectedPushLease"));
    else QVERIFY(!dialog->findChild<QPushButton *>("ReviewRejectedPushLease"));
  }
  void publishedFeatureRebaseOffersExplicitLeaseAndPreservesRemoteUntilConfirmed() {
    Fixture f;
    git(f.root, {"checkout", "-b", "feature/topic"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Published feature"});
    git(f.root, {"push", "--set-upstream", "origin", "feature/topic"});
    const auto published = git(f.bare, {"rev-parse", "refs/heads/feature/topic"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--amend", "--allow-empty", "-m", "Rebased feature"});
    const auto rewritten = git(f.root, {"rev-parse", "HEAD"});
    QVERIFY(rewritten != published);
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(); QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.last()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/feature/topic"}), published);
    auto error = errorDialog(view); QVERIFY(error);
    QVERIFY(error->text().contains("Force With Lease"));
    QVERIFY(error->findChild<QPushButton *>("FetchRejectedPushRemote"));
    auto review = error->findChild<QPushButton *>("ReviewRejectedPushLease"); QVERIFY(review);
    review->click();
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("PushLeaseReviewDialog"), 10000);
    auto confirmation = view->findChild<QMessageBox *>("PushLeaseReviewDialog");
    QVERIFY(confirmation->informativeText().contains(QString::fromUtf8(published)));
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/feature/topic"}), published);
    QPushButton *accept = nullptr;
    for (auto button : confirmation->buttons())
      if (button->text().contains("Force With Lease")) accept = qobject_cast<QPushButton *>(button);
    QVERIFY(accept); accept->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
    QVERIFY(finished.last()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/feature/topic"}), rewritten);
  }
  void leaseStopsWhenRemoteChangesAfterReview() {
    Fixture f;
    git(f.root, {"checkout", "-b", "feature/topic"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Published feature"});
    git(f.root, {"push", "--set-upstream", "origin", "feature/topic"});
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--amend", "--allow-empty", "-m", "Rewritten feature"});
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(); QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    auto review = errorDialog(view)->findChild<QPushButton *>("ReviewRejectedPushLease"); QVERIFY(review);
    review->click();
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("PushLeaseReviewDialog"), 10000);
    const auto other = f.storage.filePath("other");
    git(f.storage.path(), {"clone", f.bare, other});
    git(other, {"checkout", "feature/topic"});
    git(other, {"config", "user.name", "Push Fixture"}); git(other, {"config", "user.email", "push@example.invalid"});
    git(other, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "New remote work"});
    git(other, {"push", "origin", "feature/topic"});
    const auto newRemote = git(f.bare, {"rev-parse", "refs/heads/feature/topic"});
    auto confirmation = view->findChild<QMessageBox *>("PushLeaseReviewDialog");
    QPushButton *accept = nullptr;
    for (auto button : confirmation->buttons())
      if (button->text().contains("Force With Lease")) accept = qobject_cast<QPushButton *>(button);
    QVERIFY(accept); accept->click();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
    QVERIFY(!finished.last()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/feature/topic"}), newRemote);
    bool leaseError = false;
    for (auto dialog : view->findChildren<QMessageBox *>("PushErrorDialog"))
      leaseError |= dialog->isVisible() && dialog->text().contains("changed since review");
    QVERIFY(leaseError);
  }
  void explicitTargetsAndTagsKeepTrackingOptIn() {
    Fixture f;
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(f.repo->lookupRemote("origin"), f.repo->head(), "refs/heads/other");
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000); QVERIFY(finished.last()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/other"}), git(f.root, {"rev-parse", "HEAD"}));
    QVERIFY(f.config("branch.main.remote").isEmpty());
    git(f.root, {"-c", "tag.gpgsign=false", "tag", "v1"});
    view->push(f.repo->lookupRemote("origin"), f.repo->lookupRef("refs/tags/v1"), "refs/tags/v2");
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000); QVERIFY(finished.last()[1].toBool());
    QCOMPARE(git(f.bare, {"rev-parse", "refs/tags/v2"}), git(f.root, {"rev-parse", "HEAD"}));
    QVERIFY(f.config("branch.main.remote").isEmpty());
    view->push(f.repo->lookupRemote("origin"), f.repo->head(), "refs/heads/other", true);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 10000); QVERIFY(finished.last()[1].toBool());
    QCOMPARE(f.config("branch.main.merge"), QByteArray("refs/heads/other"));
    view->push(f.repo->lookupRemote("origin"), f.repo->lookupRef("refs/remotes/origin/other"), "refs/heads/rejected-source");
    QCOMPARE(finished.size(), 4); QVERIFY(!finished.last()[1].toBool());
    QVERIFY(errorDialog(view));
    QCOMPARE(git(f.bare, {"rev-parse", "--verify", "--quiet", "refs/heads/rejected-source"}, 1), QByteArray());
  }
  void missingRemoteDialogOpensTheCorrectRepositorySettings() {
    Fixture f(""); auto view = f.open();
    QSignalSpy finished(view, &RepoView::remoteOperationFinished); view->push();
    QCOMPARE(finished.size(), 1); QVERIFY(!finished.first()[1].toBool());
    auto dialog = errorDialog(view); QVERIFY(dialog);
    const auto configure = dialog->findChild<QPushButton *>("ConfigurePushRemotes"); QVERIFY(configure);
    Fixture other; const auto otherView = other.open();
    configure->click();
    QTRY_VERIFY(view->findChild<ConfigDialog *>());
    QVERIFY(!otherView->findChild<ConfigDialog *>());
    QVERIFY(f.repo->remotes().isEmpty());
    view->findChild<ConfigDialog *>()->close();
  }
  void asyncCompletionUsesCapturedBranchAndPreservesNewConfig_data() {
    QTest::addColumn<QString>("change");
    QTest::newRow("checkout another branch") << QString("checkout");
    QTest::newRow("advance source") << QString("commit");
    QTest::newRow("tracking edited") << QString("config");
  }
  void asyncCompletionUsesCapturedBranchAndPreservesNewConfig() {
    QFETCH(QString, change);
    Fixture f; f.gateHook(); auto view = f.open();
    const auto original = git(f.root, {"rev-parse", "HEAD"});
    QSignalSpy finished(view, &RepoView::remoteOperationFinished); view->push();
    const auto release = qScopeGuard([&] { f.release(); });
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(f.root).filePath("gate-ready")), 10000);
    if (change == "checkout") git(f.root, {"checkout", "-b", "other"});
    if (change == "commit") git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "New local commit"});
    if (change == "config") { git(f.root, {"config", "branch.main.remote", "new-choice"}); git(f.root, {"config", "branch.main.merge", "refs/heads/new-choice"}); }
    f.release();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QCOMPARE(finished.last()[1].toBool(), change == "checkout");
    QCOMPARE(git(f.bare, {"rev-parse", "refs/heads/main"}), original);
    if (change == "checkout") {
      QCOMPARE(f.config("branch.main.remote"), QByteArray("origin"));
      QVERIFY(f.config("branch.other.remote").isEmpty());
      QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("other"));
    } else if (change == "config") {
      QCOMPARE(f.config("branch.main.remote"), QByteArray("new-choice"));
      QCOMPARE(f.config("branch.main.merge"), QByteArray("refs/heads/new-choice")); QVERIFY(errorDialog(view));
    } else { QVERIFY(f.config("branch.main.remote").isEmpty()); QVERIFY(errorDialog(view)); }
  }
  void detachedAndBareSourcesAreHandled() {
    Fixture f; git(f.root, {"checkout", "--detach", "HEAD"});
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(); QCOMPARE(finished.size(), 1); QVERIFY(!finished.last()[1].toBool());
    QVERIFY(errorDialog(view)); errorDialog(view)->accept();
    view->push(f.repo->lookupRemote("origin"), f.repo->lookupBranch("main", GIT_BRANCH_LOCAL), "refs/heads/main");
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000); QVERIFY(finished.last()[1].toBool());
    QVERIFY(f.config("branch.main.remote").isEmpty());
    const auto bareSource = f.storage.filePath("bare-source.git"), destination = f.storage.filePath("bare-destination.git");
    git(f.storage.path(), {"clone", "--bare", f.bare, bareSource}); git(f.storage.path(), {"init", "--bare", destination});
    git(bareSource, {"remote", "remove", "origin"}); git(bareSource, {"remote", "add", "origin", destination});
    Fixture bareWindow(""); const auto bareRepo = git::Repository::open(bareSource);
    auto bareView = bareWindow.open(bareRepo); QSignalSpy bareFinished(bareView, &RepoView::remoteOperationFinished);
    bareView->push(); QTRY_COMPARE_WITH_TIMEOUT(bareFinished.size(), 1, 10000);
    QCOMPARE(bareFinished.first()[0].toString(), QString("push"));
    QVERIFY(bareFinished.last()[1].toBool());
    QCOMPARE(git(destination, {"rev-parse", "refs/heads/main"}), git(f.root, {"rev-parse", "main"}));
    QCOMPARE(git(bareSource, {"config", "branch.main.remote"}), QByteArray("origin"));
  }
  void serverRejectionWithNativeResultZeroStillFails() {
    Fixture f;
    write(QDir(f.bare).filePath("hooks/pre-receive"), "#!/bin/sh\necho server-maintenance-policy >&2\nexit 1\n", true);
    QTcpServer reservation;
    QVERIFY2(reservation.listen(QHostAddress::LocalHost, 0), qPrintable(reservation.errorString()));
    const auto port = reservation.serverPort(); reservation.close();
    QProcess daemon;
    daemon.start("git", {"daemon", "--reuseaddr", "--export-all", "--enable=receive-pack", "--listen=127.0.0.1", "--port=" + QString::number(port), "--base-path=" + f.storage.path(), f.storage.path()});
    QVERIFY(daemon.waitForStarted());
    const auto stop = qScopeGuard([&] { daemon.kill(); daemon.waitForFinished(); });
    QTcpSocket probe;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
      probe.abort(); probe.connectToHost(QHostAddress::LocalHost, port); return probe.waitForConnected(100);
    })(), 5000);
    probe.abort();
    git(f.root, {"remote", "set-url", "origin", QString("git://127.0.0.1:%1/remote.git").arg(port)});
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push(); QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.last()[1].toBool());
    const auto dialog = errorDialog(view); QVERIFY(dialog);
    QVERIFY(dialog->detailedText().contains("server-maintenance-policy"));
    QVERIFY(dialog->detailedText().contains("Native result: 0"));
    QVERIFY(f.config("branch.main.remote").isEmpty());
    QVERIFY(git(f.bare, {"for-each-ref", "--format=%(refname)"}).isEmpty());
  }
};
TEST_MAIN(TestPushWorkflow)
#include "PushWorkflow.moc"
