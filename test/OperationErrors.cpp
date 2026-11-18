// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ReferenceWidget.h"
#include "ui/ReferenceView.h"
#include "ui/CommitList.h"
#include "ui/ToolBar.h"
#include <git2/sys/errors.h>
#include <QFile>
#include <QApplication>
#include <QClipboard>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTimer>

class TestOperationErrors : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(10000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QString file = "blocked <file>.txt";
    QPointer<MainWindow> window;
    Fixture() {
      git(root, {"config", "commit.gpgsign", "false"});
      git(root, {"config", "core.autocrlf", "false"});
      write(QDir(root).filePath(file), "base\n");
      write(QDir(root).filePath("other.txt"), "other base\n");
      git(root, {"add", "."}); git(root, {"commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"}); git(root, {"checkout", "-b", "topic"});
      write(QDir(root).filePath(file), "topic\n");
      git(root, {"add", "."}); git(root, {"commit", "-m", "Topic"}); git(root, {"checkout", "main"});
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
    }
    RepoView *open(bool dirty = false) {
      window = new MainWindow(repo); window->resize(1400, 900); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window did not open");
      auto view = window->currentView(); Test::refresh(view, dirty); return view;
    }
    ~Fixture() { if (window) delete window; }
  };
  static QMessageBox *errorDialog(RepoView *view) {
    return view->findChild<QMessageBox *>("GitOperationErrorDialog");
  }
private slots:
  void blockedMergeOffersStashAndPreservesDraft_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("Main") << false;
    QTest::newRow("History") << true;
  }
  void blockedMergeOffersStashAndPreservesDraft() {
    QFETCH(bool, history);
    Fixture f;
    write(QDir(f.root).filePath(f.file), "staged draft\n");
    git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working draft\r\n");
    write(QDir(f.root).filePath("private.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    if (history) view->setWorkspaceLayout(RepoView::HistoryLayout);
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    const auto index = read(f.repo->dir().filePath("index"));
    view->merge(RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward,
                f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto dialog = errorDialog(view);
    auto stash = dialog->findChild<QPushButton *>("StashBeforeMerge");
    QVERIFY(stash);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots);
      QVERIFY(dialog->grab().save(QDir(shots).filePath(history ? "merge-stash-history.png" : "merge-stash-main.png")));
    }
    QPointer<QMessageBox> error = dialog;
    QTest::mouseClick(stash, Qt::LeftButton);
    QTRY_VERIFY(error.isNull());
    QTRY_VERIFY(!git(f.root, {"stash", "list"}).isEmpty());
    QCOMPARE(git(f.root, {"show", "stash@{0}:" + f.file}), QByteArray("working draft"));
    QCOMPARE(git(f.root, {"show", "stash@{0}^2:" + f.file}), QByteArray("staged draft"));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("base\n"));
    QCOMPARE(read(QDir(f.root).filePath("private.bin")), QByteArray("private\0bytes", 13));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QVERIFY(!QFile::exists(f.repo->dir().filePath("MERGE_HEAD")));
    git(f.root, {"stash", "apply", "--index"});
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working draft\r\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("staged draft"));
  }
  void pullWithoutUpstreamShowsReasonAndPreservesRepository() {
    Fixture f; QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    git(f.root, {"push", "origin", "main"});
    write(QDir(f.root).filePath(f.file), "staged bytes\n");
    git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working bytes\r\n");
    auto view = f.open(true);
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    const auto refs = git(f.root, {"show-ref"});
    const auto index = read(f.repo->dir().filePath("index"));
    const auto config = read(f.repo->dir().filePath("config"));
    const auto remoteHead = git(remote.path(), {"rev-parse", "main"});
    git_error_set_str(GIT_ERROR_CONFIG, "Unrelated stale error");
    QAction *pull = nullptr;
    f.window->toolBar()->applyCommands({"pull"}, true);
    for (auto action : f.window->toolBar()->actions())
      if (action->property("toolbarCommandId").toString() == "pull") pull = action;
    QVERIFY(pull && pull->isEnabled());
    pull->trigger();
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto dialog = errorDialog(view);
    QVERIFY(dialog->informativeText().contains("no upstream"));
    QVERIFY(dialog->informativeText().contains("main"));
    QVERIFY(dialog->informativeText().contains("origin"));
    QVERIFY(!dialog->informativeText().contains("Unrelated stale error"));
    QCOMPARE(view->findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
    auto copy = dialog->findChild<QPushButton *>("CopyOperationError"); QVERIFY(copy);
    copy->click();
    QVERIFY(QApplication::clipboard()->text().contains("no upstream"));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(f.repo->dir().filePath("config")), config);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working bytes\r\n"));
    QCOMPARE(git(remote.path(), {"rev-parse", "main"}), remoteHead);
  }
  void synchronizeWithoutUpstreamShowsError() {
    Fixture f; auto view = f.open();
    view->synchronize(false);
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    QVERIFY(errorDialog(view)->informativeText().contains("upstream"));
    QVERIFY(errorDialog(view)->text().contains("synchronize"));
  }
  void trackAndPullRequiresFreshReview_data() {
    QTest::addColumn<bool>("changeTarget");
    QTest::newRow("track and pull") << false;
    QTest::newRow("reject stale branch") << true;
  }
  void trackAndPullRequiresFreshReview() {
    QFETCH(bool, changeTarget);
    Fixture f; QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    git(f.root, {"push", "origin", "main"});
    const auto before = git(f.root, {"rev-parse", "HEAD"});
    const auto config = read(f.repo->dir().filePath("config"));
    auto view = f.open();
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->pull();
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto track = errorDialog(view)->findChild<QPushButton *>("TrackAndPull"); QVERIFY(track);
    if (changeTarget) git(f.root, {"checkout", "topic"});
    track->click();
    if (changeTarget) {
      QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
      QVERIFY(errorDialog(view)->informativeText().contains("changed"));
      QCOMPARE(finished.size(), 0);
      QCOMPARE(read(f.repo->dir().filePath("config")), config);
    } else {
      QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
      QVERIFY(finished.first()[1].toBool());
      QCOMPARE(git(f.root, {"rev-parse", "--symbolic-full-name", "@{upstream}"}), QByteArray("refs/remotes/origin/main"));
      QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), before);
      QCOMPARE(git(remote.path(), {"rev-parse", "main"}), before);
    }
  }
  void blockedCheckoutShowsFilesAndPreservesChanges() {
    Fixture f;
    write(QDir(f.root).filePath(f.file), "private draft\r\n");
    write(QDir(f.root).filePath("other.txt"), "other staged\n");
    git(f.root, {"add", "other.txt"});
    write(QDir(f.root).filePath("other.txt"), "other working\n");
    write(QDir(f.root).filePath("untracked.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    const auto index = read(f.repo->dir().filePath("index"));
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto dialog = errorDialog(view);
    QVERIFY(dialog->text().contains("topic"));
    QVERIFY(dialog->informativeText().contains(f.file));
    QVERIFY(dialog->detailedText().contains(f.file));
    QCOMPARE(dialog->textFormat(), Qt::PlainText);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("private draft\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("other working\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.bin")), QByteArray("private\0bytes", 13));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots); QVERIFY(dialog->grab().save(QDir(shots).filePath("checkout-error.png")));
    }
    view->setLogVisible(false);
    auto output = dialog->findChild<QPushButton *>("ShowOperationErrorOutput"); QVERIFY(output);
    QTest::mouseClick(output, Qt::LeftButton);
    QTRY_VERIFY(view->isLogVisible());
    QTRY_VERIFY(view->panelWidget(RepoView::OutputPanel)->isVisible());
  }
  void successfulCheckoutDoesNotShowError() {
    Fixture f; auto view = f.open();
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QCoreApplication::processEvents();
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("topic"));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("topic\n"));
    QVERIFY(!errorDialog(view));
  }
  void blockedCheckoutCommitPreservesStagingAndDoesNotSwitch() {
    Fixture f; write(QDir(f.root).filePath(f.file), "staged\n"); git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working draft\r\n");
    auto view = f.open(true);
    const auto index = read(f.repo->dir().filePath("index"));
    QSignalSpy checked(view, &RepoView::checkoutSucceeded);
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY(errorDialog(view));
    errorDialog(view)->findChild<QPushButton *>("CommitBeforeCheckout")->click();
    QTRY_VERIFY(view->findChild<QDialog *>("WorkspaceCommitDialog")->isVisible());
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("main")); QCOMPARE(checked.size(), 0);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working draft\r\n"));
  }
  void stashAndCheckoutRetainsExactIndexAndWorkingInStash_data() {
    QTest::addColumn<bool>("changeTarget");
    QTest::newRow("checkout") << false; QTest::newRow("target changed after save") << true;
  }
  void stashAndCheckoutRetainsExactIndexAndWorkingInStash() {
    QFETCH(bool, changeTarget); Fixture f;
    write(QDir(f.root).filePath(f.file), "staged\n"); git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working draft\r\n");
    write(QDir(f.root).filePath("private.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true); const auto before = git(f.root, {"rev-parse", "HEAD"});
    QSignalSpy checked(view, &RepoView::checkoutSucceeded);
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL)); QTRY_VERIFY(errorDialog(view));
    if (changeTarget) connect(f.repo->notifier(), &git::RepositoryNotifier::referenceUpdated, view,
        [root = f.root, before](const git::Reference &) {
      QProcess probe; probe.start("git", {"-C", root, "rev-parse", "--verify", "refs/stash"}); probe.waitForFinished();
      if (!probe.exitCode()) git(root, {"update-ref", "refs/heads/topic", QString::fromLatin1(before)});
    });
    auto stash = errorDialog(view)->findChild<QPushButton *>("StashBeforeCheckout"); QVERIFY(stash && stash->isEnabled()); stash->click();
    if (changeTarget) { QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("StashCheckoutError"), 15000); QCOMPARE(checked.size(), 0); }
    else QTRY_COMPARE_WITH_TIMEOUT(checked.size(), 1, 15000);
    QCOMPARE(git(f.root, {"branch", "--show-current"}), changeTarget ? QByteArray("main") : QByteArray("topic"));
    const auto saved = git(f.root, {"rev-parse", "refs/stash"}); QVERIFY(!saved.isEmpty());
    QCOMPARE(git(f.root, {"show", "refs/stash^2:" + f.file}), QByteArray("staged"));
    QCOMPARE(git(f.root, {"show", "refs/stash:" + f.file}), QByteArray("working draft"));
    QTemporaryDir restored;
    git(f.root, {"worktree", "add", "--detach", restored.path(), QString::fromLatin1(before)});
    git(restored.path(), {"stash", "apply", "--index", QString::fromLatin1(saved)});
    QCOMPARE(read(QDir(restored.path()).filePath(f.file)), QByteArray("working draft\r\n"));
    QCOMPARE(git(restored.path(), {"show", ":" + f.file}), QByteArray("staged"));
    QCOMPARE(read(QDir(restored.path()).filePath("private.bin")), QByteArray("private\0bytes", 13));
  }
  void staleCheckoutReviewRefusesStashBeforeWrites() {
    Fixture f; write(QDir(f.root).filePath(f.file), "private draft\n"); auto view = f.open(true);
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL)); QTRY_VERIFY(errorDialog(view));
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    git(f.root, {"update-ref", "refs/heads/topic", QString::fromLatin1(head)});
    errorDialog(view)->findChild<QPushButton *>("StashBeforeCheckout")->click();
    QVERIFY(errorDialog(view)->informativeText().contains("changed"));
    QCOMPARE(git(f.root, {"for-each-ref", "refs/stash"}), QByteArray());
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("private draft\n"));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
  }
  void selectingAnotherBranchKeepsWorkingFilesAndJournalOnHead() {
    Fixture f; write(QDir(f.root).filePath("other.txt"), "working change\n");
    auto view = f.open(true); auto graph = view->findChild<CommitList *>(); QVERIFY(graph);
    auto ids = [graph] {
      QStringList result;
      for (int row = 0; row < graph->model()->rowCount(); ++row) {
        const auto commit = graph->model()->index(row, 0).data(CommitList::CommitRole).value<git::Commit>();
        if (commit.isValid()) result << commit.id().toString();
      }
      return result;
    };
    const auto before = ids(); const auto selected = graph->currentIndex();
    QVERIFY(before.contains(QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}))));
    view->selectReference(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QCoreApplication::processEvents();
    QCOMPARE(ids(), before); QCOMPARE(graph->currentIndex(), selected);
    QVERIFY(view->commits().isEmpty());
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("working change\n"));
    const auto historical = f.repo->head().target();
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    view->selectCommit(historical, f.file);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading() && !view->commits().isEmpty(), 15000);
    QCOMPARE(view->commits().first().id(), historical.id());
    auto metadata = view->findChild<QWidget *>("HistoricalCommitDetails"); QVERIFY(metadata);
    QTRY_VERIFY(metadata->isVisible());
    view->selectReference(f.repo->lookupBranch("main", GIT_BRANCH_LOCAL));
    QCoreApplication::processEvents();
    QCOMPARE(view->commits().first().id(), historical.id()); QVERIFY(metadata->isVisible());
    write(QDir(f.root).filePath("other.txt"), "other base\n");
    view->checkout(f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QVERIFY(ids().contains(QString::fromLatin1(git(f.root, {"rev-parse", "topic"}))));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("topic\n"));
  }
  void closingOwnerCancelsQueuedError() {
    Fixture f; auto view = f.open();
    git_error_clear();
    view->error(view->addLogEntry("fixture", "Stage"), "stage", {}, "Fixture failure");
    delete f.window;
    QVERIFY(f.window.isNull());
    QCoreApplication::processEvents();
  }
  void fetchKeepsItsOwnDialogAndBackgroundPolicy_data() {
    QTest::addColumn<bool>("interactive");
    QTest::newRow("interactive") << true;
    QTest::newRow("background") << false;
  }
  void nonFastForwardPushExplainsDestinationAndOffersFetch() {
    Fixture f; QTemporaryDir remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    git(f.root, {"push", "-u", "origin", "main"});
    git(peer.path(), {"clone", remote.path(), "."});
    write(QDir(peer.path()).filePath("incoming.txt"), "incoming\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "user.name=Remote", "-c", "user.email=remote@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "Incoming"});
    git(peer.path(), {"push"});
    const auto remoteBefore = git(remote.path(), {"rev-parse", "main"});
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->push();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000); QVERIFY(!finished.first()[1].toBool());
    auto dialog = view->findChild<QMessageBox *>("PushErrorDialog"); QVERIFY(dialog);
    QVERIFY(dialog->text().contains("destination refs/heads/main"));
    QVERIFY(dialog->text().contains("Fetch")); QVERIFY(dialog->text().contains("Force With Lease"));
    QVERIFY(dialog->findChild<QPushButton *>("FetchRejectedPushRemote"));
    QCOMPARE(git(remote.path(), {"rev-parse", "main"}), remoteBefore);
    QVERIFY(!dialog->text().contains("-11"));
  }
  void ordinaryMergeRecoveryBarTracksStagedResolutionAndAbort() {
    Fixture f;
    write(QDir(f.root).filePath(f.file), "main conflict\n"); git(f.root, {"add", "."}); git(f.root, {"commit", "-m", "Main conflict"});
    QCOMPARE(QProcess::execute("git", {"-C", f.root, "merge", "--no-edit", "topic"}), 1);
    auto view = f.open(true);
    auto bar = view->findChild<QWidget *>("WorkspaceRecovery");
    auto next = view->findChild<QPushButton *>("WorkspaceContinue");
    auto abort = view->findChild<QPushButton *>("WorkspaceAbort");
    QVERIFY(bar && next && abort); QTRY_VERIFY(bar->isVisible());
    QVERIFY(!next->isEnabled()); QVERIFY(abort->isEnabled());
    write(QDir(f.root).filePath(f.file), "resolved\n"); git(f.root, {"add", f.file}); view->refresh();
    QTRY_VERIFY(next->isEnabled());
    next->click();
    QTRY_VERIFY(view->findChild<QDialog *>("WorkspaceCommitDialog")->isVisible());
    view->findChild<QDialog *>("WorkspaceCommitDialog")->reject();
    QTimer::singleShot(0, view, [view] {
      for (auto question : view->findChildren<QMessageBox *>())
        if (auto yes = question->button(QMessageBox::Yes)) yes->click();
    });
    abort->click(); QTRY_VERIFY(!bar->isVisible());
    QCOMPARE(git(f.root, {"status", "--porcelain"}), QByteArray());
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("main conflict\n"));
  }
  void fetchKeepsItsOwnDialogAndBackgroundPolicy() {
    QFETCH(bool, interactive);
    Fixture f; auto remote = f.repo->addRemote("offline", QDir(f.root).filePath("missing.git"));
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->fetch(remote, false, interactive);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.first()[1].toBool());
    QCoreApplication::processEvents();
    QVERIFY(!errorDialog(view));
    QCOMPARE(view->findChildren<QMessageBox *>("FetchErrorDialog").size(), 1);
    auto dialog = view->findChild<QMessageBox *>("FetchErrorDialog");
    QVERIFY(dialog->text().contains(f.root));
    QVERIFY(dialog->text().contains("offline"));
    QVERIFY(dialog->text().contains("Fetch"));
    QVERIFY(!dialog->informativeText().isEmpty());
    QVERIFY(dialog->findChild<QPushButton *>("ConfigureFetchRemotes"));
    auto copy = dialog->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy);
    copy->click();
    const auto copied = QApplication::clipboard()->text();
    QVERIFY(copied.contains(f.root));
    QVERIFY(copied.contains("offline"));
    QVERIFY(copied.contains(dialog->informativeText()));
  }
  void repeatedManualFetchFailuresShareOneDialog() {
    Fixture f;
    auto first = f.repo->addRemote("first-offline", QDir(f.root).filePath("missing-first.git"));
    auto second = f.repo->addRemote("second-offline", QDir(f.root).filePath("missing-second.git"));
    auto view = f.open(); QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->fetch(first);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    auto dialog = view->findChild<QMessageBox *>("FetchErrorDialog");
    QVERIFY(dialog && dialog->isVisible());
    view->fetch(second);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
    QCOMPARE(view->findChildren<QMessageBox *>("FetchErrorDialog").size(), 1);
    QVERIFY(dialog->text().contains("first-offline"));
    QVERIFY(dialog->text().contains("second-offline"));
    QVERIFY(!errorDialog(view));
  }
  void manualFetchFailureAppearsAboveModalDialog() {
    Fixture f;
    auto remote = f.repo->addRemote("offline", QDir(f.root).filePath("missing.git"));
    auto view = f.open();
    QDialog modal(f.window);
    modal.setWindowModality(Qt::WindowModal);
    modal.show();
    QTRY_COMPARE(QApplication::activeModalWidget(), &modal);
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->fetch(remote);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    auto dialog = modal.findChild<QMessageBox *>("FetchErrorDialog");
    QVERIFY(dialog && dialog->isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), dialog);
    dialog->accept();
  }
  void automaticFetchFailuresStaySilentAndReportAvailability() {
    Fixture f;
    const auto remote = f.repo->addRemote("origin", QDir(f.root).filePath("missing.git"));
    auto view = f.open();
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    QSignalSpy availability(view, &RepoView::fetchAvailabilityChanged);
    f.repo->appConfig().setValue("autofetch.enable", true);
    // Opening/restarting the timer and its timeout use the same automatic path.
    for (int attempt = 1; attempt <= 2; ++attempt) {
      view->startFetchTimer();
      QTRY_COMPARE_WITH_TIMEOUT(finished.size(), attempt, 10000);
      QVERIFY(!finished.last()[1].toBool());
      QCOMPARE(availability.size(), attempt);
      const auto notification = availability.last();
      QCOMPARE(notification[1].toString(), QString("origin"));
      QCOMPARE(notification[2].toString(), remote.url());
      QCOMPARE(notification[3].toString(), remote.url());
      QVERIFY(!notification[4].toBool());
      QVERIFY(!notification[5].toString().isEmpty());
      QCoreApplication::processEvents();
      QVERIFY(view->findChildren<QMessageBox *>().isEmpty());
    }
    int errors = 0;
    for (auto entry : view->findChildren<LogEntry *>())
      if (entry->kind() == LogEntry::Error) {
        QVERIFY(entry->errorDialogHandled());
        QVERIFY(!entry->text().isEmpty());
        ++errors;
      }
    QVERIFY(errors >= 2);
  }
  void automaticFetchWithoutRemoteIsSilent() {
    Fixture f; auto view = f.open();
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    f.repo->appConfig().setValue("autofetch.enable", true);
    view->startFetchTimer();
    QCOMPARE(finished.size(), 1);
    QVERIFY(!finished.first()[1].toBool());
    QCoreApplication::processEvents();
    QVERIFY(view->findChildren<QMessageBox *>().isEmpty());
  }
};
TEST_MAIN(TestOperationErrors)
#include "OperationErrors.moc"
