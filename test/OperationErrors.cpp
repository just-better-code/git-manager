// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "conf/Settings.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/InteractiveRebaseDialog.h"
#include "ui/ReferenceWidget.h"
#include "ui/ReferenceView.h"
#include "ui/CommitList.h"
#include "ui/ToolBar.h"
#include "ui/MenuBar.h"
#include "dialogs/BranchTableModel.h"
#include <git2/sys/errors.h>
#include <QFile>
#include <QApplication>
#include <QClipboard>
#include <QJsonDocument>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QTimer>

class TestOperationErrors : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    const bool finished = process.waitForFinished(10000);
    if (!finished || process.exitStatus() != QProcess::NormalExit || process.exitCode()) {
      const auto invocation = LogEntry::sanitizedText(args.join(' ')).toUtf8();
      const auto output = LogEntry::sanitizedText(QString::fromUtf8(process.readAllStandardOutput())).toUtf8();
      const auto error = LogEntry::sanitizedText(QString::fromUtf8(process.readAllStandardError())).toUtf8();
      qFatal("Fixture Git failed: args=[%s], finished=%d, exit=%d, status=%d, process=%s, stdout=[%s], stderr=[%s]",
          invocation.constData(), finished, process.exitCode(), int(process.exitStatus()),
          qPrintable(process.errorString()), output.constData(), error.constData());
    }
    return process.readAllStandardOutput().trimmed();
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
  void branchTableTrackingFailureKeepsActualValueAndReportsError() {
    Fixture f; QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "-u", "origin", "main"});
    auto view = f.open();
    BranchTableModel model(f.repo, f.window);
    QModelIndex upstream;
    for (int row = 0; row < model.rowCount(); ++row)
      if (model.index(row, BranchTableModel::Name).data().toString() == "main")
        upstream = model.index(row, BranchTableModel::Upstream);
    QVERIFY(upstream.isValid());
    QCOMPARE(upstream.data().toString(), QString("origin/main"));
    const auto config = read(f.repo->dir().filePath("config"));
    const auto lock = f.repo->dir().filePath("config.lock"); write(lock, "fixture lock\n");
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    QVERIFY(!model.setData(upstream, QVariant::fromValue(git::Reference())));
    QVERIFY(!changed.isEmpty());
    QCOMPARE(upstream.data().toString(), QString("origin/main"));
    QCOMPARE(read(f.repo->dir().filePath("config")), config);
    QTRY_VERIFY(!f.window->findChildren<QMessageBox *>().isEmpty());
    QVERIFY(QFile::remove(lock));
    for (auto dialog : f.window->findChildren<QMessageBox *>()) dialog->accept();
    QVERIFY(model.setData(upstream, QVariant::fromValue(git::Reference())));
    QVERIFY(upstream.data().toString().isEmpty());
    QVERIFY(f.repo->gitConfig().value<QString>("branch.main.remote").isEmpty());
    QVERIFY(f.repo->gitConfig().value<QString>("branch.main.merge").isEmpty());
    Q_UNUSED(view);
  }
  void untrackedOnlyStashIsAvailableFromMenuAndToolbar() {
    Fixture f;
    write(QDir(f.root).filePath("private.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    QVERIFY(!view->isWorkingDirectoryDirty());
    auto menu = MenuBar::instance(view); menu->updateStash();
    QAction *stash = nullptr;
    for (const auto &command : menu->toolbarCommands()) if (command.first == "stash") stash = command.second;
    QVERIFY(stash && stash->isEnabled());
    f.window->toolBar()->applyCommands({"stash"}, true);
    QAction *toolbarStash = nullptr;
    for (auto action : f.window->toolBar()->actions())
      if (action->property("toolbarCommandId").toString() == "stash") toolbarStash = action;
    QVERIFY(toolbarStash && toolbarStash->isEnabled());
    toolbarStash->trigger();
    QTRY_VERIFY(view->findChild<QDialog *>("StashDialog"));
    auto review = view->findChild<QDialog *>("StashDialog");
    review->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(QDir(f.root).filePath("private.bin")), 15000);
    QCOMPARE(git(f.root, {"show", "stash@{0}^3:private.bin"}), QByteArray("private\0bytes", 13));
  }
  void cleanAggregatesPartialFailureAndKeepsNewlyTrackedBytes() {
    Fixture f;
    write(QDir(f.root).filePath("remove.txt"), "remove\n");
    write(QDir(f.root).filePath("became-tracked.txt"), "keep exact\r\n");
    auto view = f.open(true);
    view->clean({"remove.txt", "became-tracked.txt"});
    QTRY_VERIFY(view->findChild<QPushButton *>("RemoveButton"));
    git(f.root, {"add", "became-tracked.txt"});
    const auto index = read(f.repo->dir().filePath("index"));
    view->findChild<QPushButton *>("RemoveButton")->click();
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    QVERIFY(errorDialog(view)->detailedText().contains("became-tracked.txt"));
    QVERIFY(errorDialog(view)->detailedText().contains("tracked files"));
    QVERIFY(!QFile::exists(QDir(f.root).filePath("remove.txt")));
    QCOMPARE(read(QDir(f.root).filePath("became-tracked.txt")), QByteArray("keep exact\r\n"));
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
  }
  void newBranchTrackingFailureRetainsBranchAndRetriesWithoutCheckout_data() {
    QTest::addColumn<bool>("changeTarget");
    QTest::newRow("retry") << false;
    QTest::newRow("stale-retry") << true;
  }
  void newBranchTrackingFailureRetainsBranchAndRetriesWithoutCheckout() {
    QFETCH(bool, changeTarget);
    Fixture f; QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "origin", "main"});
    auto view = f.open();
    const auto before = git(f.root, {"rev-parse", "HEAD"});
    const auto index = read(f.repo->dir().filePath("index"));
    const auto config = read(f.repo->dir().filePath("config"));
    write(f.repo->dir().filePath("config.lock"), "fixture lock\n");
    QSignalSpy checked(view, &RepoView::checkoutSucceeded);
    const auto branch = view->createBranch("new-topic", f.repo->head().target(),
        f.repo->lookupBranch("origin/main", GIT_BRANCH_REMOTE), true);
    QVERIFY(branch.isValid());
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    QVERIFY(errorDialog(view)->detailedText().contains("was created"));
    QCOMPARE(git(f.root, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QCOMPARE(checked.size(), 0);
    QCOMPARE(git(f.root, {"rev-parse", "new-topic"}), before);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(f.repo->dir().filePath("config")), config);
    QVERIFY(QFile::remove(f.repo->dir().filePath("config.lock")));
    if (changeTarget) git(f.root, {"update-ref", "refs/heads/new-topic", QString::fromLatin1(git(f.root, {"rev-parse", "topic"}))});
    auto retry = errorDialog(view)->findChild<QPushButton *>("RetryNewBranchTracking"); QVERIFY(retry);
    QPointer<QMessageBox> original = errorDialog(view); retry->click(); QTRY_VERIFY(original.isNull());
    if (changeTarget) {
      QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
      QCOMPARE(checked.size(), 0);
      QCOMPARE(read(f.repo->dir().filePath("config")), config);
    } else {
      QTRY_COMPARE(checked.size(), 1);
      QCOMPARE(git(f.root, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/new-topic"));
      QCOMPARE(git(f.root, {"rev-parse", "--symbolic-full-name", "@{upstream}"}), QByteArray("refs/remotes/origin/main"));
    }
  }
  void rewrittenPullRestoresOnlyItsLocalStash_data() {
    QTest::addColumn<int>("recovery");
    QTest::newRow("immediate-success") << 0;
    QTest::newRow("continue-after-conflict") << 1;
    QTest::newRow("abort-keeps-stash") << 2;
  }
  void rewrittenPullRestoresOnlyItsLocalStash() {
    QFETCH(int, recovery);
    QTimer confirmation;
    confirmation.setInterval(10);
    connect(&confirmation, &QTimer::timeout, this, [] {
      auto dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      if (dialog && dialog->button(QMessageBox::Yes)) dialog->button(QMessageBox::Yes)->click();
    });
    Fixture f; QTemporaryDir remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    const auto base = git(f.root, {"rev-parse", "HEAD"});
    write(QDir(f.root).filePath("patch.txt"), "published patch\n");
    git(f.root, {"add", "patch.txt"}); git(f.root, {"commit", "-m", "Published"});
    const auto published = git(f.root, {"rev-parse", "HEAD"});
    git(f.root, {"push", "-u", "origin", "main"});
    git(peer.path(), {"clone", remote.path(), "."});
    git(peer.path(), {"config", "user.name", "Peer"});
    git(peer.path(), {"config", "user.email", "peer@example.invalid"});
    git(peer.path(), {"config", "commit.gpgsign", "false"});
    git(peer.path(), {"reset", "--hard", QString::fromLatin1(base)});
    write(QDir(peer.path()).filePath("incoming.txt"), "incoming\n");
    git(peer.path(), {"add", "."}); git(peer.path(), {"commit", "-m", "Incoming"});
    git(peer.path(), {"cherry-pick", QString::fromLatin1(published)});
    if (recovery) {
      write(QDir(f.root).filePath("conflict.txt"), "local conflict\n");
      git(f.root, {"add", "conflict.txt"}); git(f.root, {"commit", "-m", "Local unique"});
      write(QDir(peer.path()).filePath("conflict.txt"), "remote conflict\n");
      git(peer.path(), {"add", "."}); git(peer.path(), {"commit", "-m", "Remote unique"});
    }
    const auto before = git(f.root, {"rev-parse", "HEAD"});
    git(peer.path(), {"push", "--force"});
    const auto target = git(remote.path(), {"rev-parse", "main"});
    write(QDir(f.root).filePath("other.txt"), "staged draft\n"); git(f.root, {"add", "other.txt"});
    write(QDir(f.root).filePath("other.txt"), "working draft\r\n");
    f.repo->appConfig().setValue("autopush.enable", true);
    auto view = f.open(true);
    bool pushed = false;
    view->pull(RepoView::Default, {}, false, false, [&pushed] { pushed = true; });
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("PullRewrittenHistory"), 15000);
    auto dialog = view->findChild<QMessageBox *>("PullRewrittenHistory");
    auto synchronize = dialog->findChild<QPushButton *>("PullSynchronizeAnyway");
    QVERIFY(synchronize);
    synchronize->click();
    if (recovery) {
      QTRY_VERIFY_WITH_TIMEOUT(!git(f.root, {"ls-files", "--unmerged"}).isEmpty(), 15000);
      QTRY_VERIFY_WITH_TIMEOUT(view->findChild<InteractiveRebaseDialog *>(), 15000);
      QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("other base\n"));
      if (recovery == 1) {
        write(QDir(f.root).filePath("conflict.txt"), "resolved conflict\n"); git(f.root, {"add", "conflict.txt"});
      }
      if (recovery == 2) confirmation.start();
      view->findChild<InteractiveRebaseDialog *>()->resumeWhenReady(
          recovery == 1 ? git::InteractiveRebase::Continue : git::InteractiveRebase::Abort);
    }
    if (recovery == 2) {
      QTRY_COMPARE_WITH_TIMEOUT(git(f.root, {"rev-parse", "HEAD"}), before, 15000);
      QTRY_VERIFY_WITH_TIMEOUT(!view->findChild<InteractiveRebaseDialog *>(), 15000);
      QVERIFY(view->hasPendingPullStash());
      QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("other base\n"));
    } else {
      if (!recovery) QTRY_COMPARE_WITH_TIMEOUT(git(f.root, {"rev-parse", "HEAD"}), target, 15000);
      QTRY_COMPARE_WITH_TIMEOUT(read(QDir(f.root).filePath("other.txt")), QByteArray("working draft\r\n"), 15000);
      QTRY_VERIFY_WITH_TIMEOUT(!view->hasPendingPullStash(), 15000);
      QCOMPARE(git(f.root, {"show", ":other.txt"}), QByteArray("staged draft"));
      if (recovery) QCOMPARE(read(QDir(f.root).filePath("conflict.txt")), QByteArray("resolved conflict\n"));
    }
    QVERIFY(!pushed);
    QCOMPARE(git(remote.path(), {"rev-parse", "main"}), target);
    QVERIFY(!git(f.root, {"stash", "list"}).isEmpty());
  }
  void stashPullApplyRestoresStagingWithoutPush_data() {
    QTest::addColumn<bool>("rebase");
    QTest::newRow("merge") << false;
    QTest::newRow("rebase") << true;
  }
  void stashPullApplyRestoresStagingWithoutPush() {
    QFETCH(bool, rebase);
    Fixture f; QTemporaryDir remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "-u", "origin", "main"});
    git(peer.path(), {"clone", remote.path(), "."});
    write(QDir(peer.path()).filePath("incoming.txt"), "incoming\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "user.name=Peer", "-c", "user.email=peer@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "Incoming"});
    git(peer.path(), {"push"});
    const auto remoteHead = git(remote.path(), {"rev-parse", "main"});
    write(QDir(f.root).filePath("local.txt"), "local\n"); git(f.root, {"add", "local.txt"}); git(f.root, {"commit", "-m", "Local"});
    const auto prompt = Settings::instance()->prompt(Prompt::Kind::Merge);
    const auto restorePrompt = qScopeGuard([prompt] { Settings::instance()->setPrompt(Prompt::Kind::Merge, prompt); });
    Settings::instance()->setPrompt(Prompt::Kind::Merge, true);
    f.repo->appConfig().setValue("autopush.enable", true);
    write(QDir(f.root).filePath(f.file), "staged draft\n"); git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working draft\r\n");
    write(QDir(f.root).filePath("private.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    view->pull(rebase ? RepoView::Rebase : RepoView::Merge);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(QDir(f.root).filePath("incoming.txt")), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(read(QDir(f.root).filePath("incoming.txt")), QByteArray("incoming\n"), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(read(QDir(f.root).filePath(f.file)), QByteArray("working draft\r\n"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!view->hasPendingPullStash(), 15000);
    QVERIFY(!errorDialog(view));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("staged draft"));
    QCOMPARE(read(QDir(f.root).filePath("private.bin")), QByteArray("private\0bytes", 13));
    QVERIFY(!git(f.root, {"stash", "list"}).isEmpty());
    QCOMPARE(git(remote.path(), {"rev-parse", "main"}), remoteHead);
    QVERIFY(git(f.root, {"rev-parse", "HEAD"}) != remoteHead);
  }
  void stashPullConflictRetainsRecoveryAcrossReopen() {
    Fixture f; QTemporaryDir remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "-u", "origin", "main"});
    git(peer.path(), {"clone", remote.path(), "."});
    write(QDir(peer.path()).filePath(f.file), "incoming conflict\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "user.name=Peer", "-c", "user.email=peer@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "Incoming"}); git(peer.path(), {"push"});
    write(QDir(f.root).filePath(f.file), "local conflict\n"); git(f.root, {"add", f.file}); git(f.root, {"commit", "-m", "Local"});
    write(QDir(f.root).filePath("other.txt"), "staged draft\n"); git(f.root, {"add", "other.txt"});
    write(QDir(f.root).filePath("other.txt"), "working draft\r\n");
    auto view = f.open(true); view->pull(RepoView::Merge);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(f.repo->dir().filePath("MERGE_HEAD")), 15000);
    QTRY_VERIFY(view->hasPendingPullStash());
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("other base\n"));
    const auto stash = git(f.root, {"rev-parse", "refs/stash"});
    delete f.window; view = f.open(true);
    auto restore = view->findChild<QPushButton *>("WorkspaceRestorePullStash");
    QVERIFY(restore); QTRY_VERIFY(restore->isVisible()); QVERIFY(!restore->isEnabled());
    git(f.root, {"merge", "--abort"}); view->refresh(); QTRY_VERIFY(restore->isEnabled());
    restore->click();
    QTRY_VERIFY(view->findChild<QMessageBox *>("RestorePullStashReview"));
    auto review = view->findChild<QMessageBox *>("RestorePullStashReview");
    for (auto button : review->buttons()) if (review->buttonRole(button) == QMessageBox::AcceptRole) button->click();
    QTRY_VERIFY_WITH_TIMEOUT(!view->hasPendingPullStash(), 15000);
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("working draft\r\n"));
    QCOMPARE(git(f.root, {"show", ":other.txt"}), QByteArray("staged draft"));
    QCOMPARE(git(f.root, {"rev-parse", "refs/stash"}), stash);
  }
  void stashPullApplyConflictIsNotAppliedTwice_data() {
    QTest::addColumn<bool>("staged");
    QTest::newRow("working-conflict") << false;
    QTest::newRow("staged-conflict-explicit-working-only") << true;
  }
  void stashPullApplyConflictIsNotAppliedTwice() {
    QFETCH(bool, staged);
    Fixture f; QTemporaryDir remote, peer;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()}); git(f.root, {"push", "-u", "origin", "main"});
    git(peer.path(), {"clone", remote.path(), "."});
    write(QDir(peer.path()).filePath(f.file), "incoming conflict\n"); git(peer.path(), {"add", "."});
    git(peer.path(), {"-c", "user.name=Peer", "-c", "user.email=peer@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "Incoming"}); git(peer.path(), {"push"});
    const auto incoming = git(remote.path(), {"rev-parse", "main"});
    if (staged) {
      write(QDir(f.root).filePath(f.file), "staged private\n"); git(f.root, {"add", f.file});
    }
    write(QDir(f.root).filePath(f.file), "private draft\n");
    auto view = f.open(true); view->pull();
    if (staged) {
      QTRY_VERIFY_WITH_TIMEOUT(errorDialog(view) && errorDialog(view)->findChild<QPushButton *>("ApplyPullStashWithoutIndex"), 15000);
      QCOMPARE(git(f.root, {"ls-files", "--unmerged"}), QByteArray());
      QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("incoming conflict\n"));
      QCOMPARE(git(f.root, {"show", "stash@{0}^2:" + f.file}), QByteArray("staged private"));
      errorDialog(view)->findChild<QPushButton *>("ApplyPullStashWithoutIndex")->click();
    }
    QTRY_VERIFY_WITH_TIMEOUT(!git(f.root, {"ls-files", "--unmerged"}).isEmpty(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(errorDialog(view) && errorDialog(view)->isVisible(), 15000);
    QVERIFY(view->hasPendingPullStash());
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), incoming);
    const auto stash = git(f.root, {"rev-parse", "refs/stash"});
    const auto conflict = read(QDir(f.root).filePath(f.file));
    QVERIFY(conflict.contains("private draft") && conflict.contains("incoming conflict"));
    auto restore = view->findChild<QPushButton *>("WorkspaceRestorePullStash"); QVERIFY(restore);
    QVERIFY(!restore->isEnabled());
    errorDialog(view)->accept();
    write(QDir(f.root).filePath(f.file), "reviewed resolution\n"); git(f.root, {"add", f.file});
    view->refresh(); QTRY_VERIFY(restore->isEnabled()); restore->click();
    QTRY_VERIFY(view->findChild<QMessageBox *>("FinishPullStashRecovery"));
    auto review = view->findChild<QMessageBox *>("FinishPullStashRecovery");
    auto buttons = review->buttons();
    for (auto button : buttons) if (review->buttonRole(button) == QMessageBox::AcceptRole) button->click();
    QTRY_VERIFY(!view->hasPendingPullStash());
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("reviewed resolution\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("reviewed resolution"));
    QCOMPARE(git(f.root, {"rev-parse", "refs/stash"}), stash);
  }
  void archiveResolvedPullStash_data() {
    QTest::addColumn<QString>("condition");
    for (const auto name : {"resolved", "dirty", "unmerged", "stash-retained", "different-branch",
                            "different-upstream", "ahead", "saved", "archive-exists"})
      QTest::newRow(name) << QString::fromLatin1(name);
  }
  void archiveResolvedPullStash() {
    QFETCH(QString, condition);
    Fixture f;
    QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    git(f.root, {"push", "-u", "origin", "main"});
    write(QDir(f.root).filePath(f.file), "private stash contents\n");
    git(f.root, {"stash", "push", "-m", "Before Pull"});
    const auto oid = git(f.root, {"rev-parse", "refs/stash"});
    const QString key = "0123456789abcdef0123456789abcdef";
    const auto anchor = "refs/git-manager/pull-stash/" + key;
    git(f.root, {"update-ref", anchor, QString::fromLatin1(oid)});
    if (condition != "stash-retained") git(f.root, {"stash", "drop"});

    if (condition == "dirty") write(QDir(f.root).filePath("untracked.txt"), "new draft\n");
    if (condition == "unmerged") {
      git(f.root, {"read-tree", "topic"});
      git(f.root, {"read-tree", "-i", "-m", "HEAD", "topic", QString::fromLatin1(oid)});
      QVERIFY(!git(f.root, {"ls-files", "--unmerged"}).isEmpty());
    }
    if (condition == "different-branch") git(f.root, {"checkout", "-b", "other", "--track", "origin/main"});
    if (condition == "different-upstream") {
      git(f.root, {"push", "origin", "HEAD:alternate"});
      git(f.root, {"branch", "--set-upstream-to=origin/alternate"});
    }
    if (condition == "ahead") git(f.root, {"commit", "--allow-empty", "-m", "Local only"});
    auto dir = f.repo->dir();
    QVERIFY(dir.mkpath("git-manager"));
    const auto record = dir.filePath("git-manager/pull-stash.json");
    const auto archive = dir.filePath("git-manager/pull-stash-" + key + ".json");
    const auto bytes = QJsonDocument(QJsonObject{{"version", 1}, {"gitdir", dir.canonicalPath()},
        {"branch", "refs/heads/main"}, {"upstream", "refs/remotes/origin/main"}, {"stash", QString::fromLatin1(oid)},
        {"anchor", anchor}, {"phase", condition == "saved" ? "saved" : "conflicts"}}).toJson();
    write(record, bytes);
    if (condition == "archive-exists") write(archive, "previous archive");
    const auto status = git(f.root, {"status", "--porcelain=v1", "-z"});
    const auto working = read(QDir(f.root).filePath(f.file));
    f.window = new MainWindow(f.repo);
    f.window->show();
    auto view = f.window->currentView();
    view->refresh();
    QCOMPARE(view->hasPendingPullStash(), condition != "resolved");
    if (condition == "resolved") {
      QCOMPARE(read(archive), bytes);
    } else {
      QCOMPARE(read(record), bytes);
      if (condition == "archive-exists") {
        QCOMPARE(read(archive), QByteArray("previous archive"));
        QTRY_VERIFY(errorDialog(view));
      } else {
        QVERIFY(!QFileInfo::exists(archive));
      }
    }
    QCOMPARE(git(f.root, {"rev-parse", anchor}), oid);
    QCOMPARE(git(f.root, {"status", "--porcelain=v1", "-z"}), status);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), working);
  }
  void dismissPullRecovery_data() {
    QTest::addColumn<QString>("route");
    QTest::addColumn<bool>("history");
    for (const auto name : {"bar", "pull", "restore", "corrupt-record", "changed-after-review"}) {
      QTest::newRow(qPrintable(QString("main-%1").arg(name))) << QString::fromLatin1(name) << false;
      QTest::newRow(qPrintable(QString("history-%1").arg(name))) << QString::fromLatin1(name) << true;
    }
  }
  void dismissPullRecovery() {
    QFETCH(QString, route);
    QFETCH(bool, history);
    Fixture f;
    QTemporaryDir remote;
    git(remote.path(), {"init", "--bare", "-b", "main"});
    git(f.root, {"remote", "add", "origin", remote.path()});
    git(f.root, {"push", "-u", "origin", "main"});
    git(f.root, {"checkout", "topic"});
    write(QDir(f.root).filePath(f.file), "saved changes\n");
    git(f.root, {"stash", "push"});
    const auto oid = git(f.root, {"rev-parse", "refs/stash"});
    const QString anchor = "refs/git-manager/pull-stash/0123456789abcdef0123456789abcdef";
    if (route != "corrupt-record") git(f.root, {"update-ref", anchor, QString::fromLatin1(oid)});
    git(f.root, {"stash", "drop"});
    git(f.root, {"checkout", "main"});
    write(QDir(f.root).filePath(f.file), "staged main\n");
    git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working main\r\n");
    write(QDir(f.root).filePath("private"), QByteArray("untracked\0bytes", 15));
    const auto dir = f.repo->dir();
    QVERIFY(dir.mkpath("git-manager"));
    const auto record = dir.filePath("git-manager/pull-stash.json");
    const auto bytes = route == "corrupt-record" ? QByteArray("{invalid\0json", 13) :
        QJsonDocument(QJsonObject{{"version", 1}, {"gitdir", dir.canonicalPath()}, {"phase", "conflicts"},
            {"branch", "refs/heads/topic"}, {"upstream", "refs/remotes/origin/topic"},
            {"anchor", anchor}, {"stash", QString::fromLatin1(oid)}}).toJson();
    write(record, bytes);
    const auto previous = dir.filePath("git-manager/pull-stash-dismissed-previous.json");
    write(previous, "previous recovery");
    auto view = f.open(true);
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    auto button = view->findChild<QPushButton *>("WorkspaceDismissPullRecovery");
    QTRY_VERIFY(button && button->isVisible() && button->isEnabled());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (route == "bar" && !shots.isEmpty()) {
      QDir().mkpath(shots);
      QVERIFY(f.window->grab().save(QDir(shots).filePath(history
          ? "dismiss-pull-history.png" : "dismiss-pull-main.png")));
    }
    if (route == "pull" || route == "restore" || route == "changed-after-review") {
      if (route == "restore") view->restorePullStash();
      else view->pull();
      QTRY_VERIFY(errorDialog(view) && errorDialog(view)->findChild<QPushButton *>("DismissPendingPullRecovery"));
      button = errorDialog(view)->findChild<QPushButton *>("DismissPendingPullRecovery");
    }
    if (route == "changed-after-review") write(record, "replacement recovery");
    const auto index = read(dir.filePath("index"));
    const auto refs = git(f.root, {"show-ref"});
    button->click();
    if (route == "changed-after-review") {
      QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
      QCOMPARE(read(record), QByteArray("replacement recovery"));
    } else {
      QVERIFY(!view->hasPendingPullStash());
      auto archives = QDir(dir.filePath("git-manager")).entryList({"pull-stash-dismissed-*.json"}, QDir::Files);
      archives.removeAll(QFileInfo(previous).fileName());
      QCOMPARE(archives.size(), 1);
      QCOMPARE(read(dir.filePath("git-manager/" + archives.front())), bytes);
    }
    QCOMPARE(read(previous), QByteArray("previous recovery"));
    QCOMPARE(read(dir.filePath("index")), index);
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(git(f.root, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working main\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("private")), QByteArray("untracked\0bytes", 15));
    if (route == "pull") {
      git(f.root, {"stash", "push", "--include-untracked"});
      git(f.root, {"push", "origin", "topic:main"});
      const auto target = git(f.root, {"rev-parse", "topic"});
      view->pull();
      QTRY_COMPARE_WITH_TIMEOUT(git(f.root, {"rev-parse", "HEAD"}), target, 15000);
      QVERIFY(!view->hasPendingPullStash());
    }
  }
  void blockedIntegrationStashUsesReviewedSnapshot_data() {
    QTest::addColumn<int>("operation");
    QTest::addColumn<int>("changeAfterReview");
    for (int operation = 0; operation < 3; ++operation)
      for (int change = 0; change < 3; ++change)
        QTest::newRow(qPrintable(QString("%1-%2").arg(operation == 0 ? "fast-forward" : operation == 1 ? "rebase" : "merge").arg(change)))
            << operation << change;
  }
  void blockedIntegrationStashUsesReviewedSnapshot() {
    QFETCH(int, operation); QFETCH(int, changeAfterReview);
    Fixture f;
    if (operation == 1) {
      write(QDir(f.root).filePath("local.txt"), "local commit\n");
      git(f.root, {"add", "local.txt"}); git(f.root, {"commit", "-m", "Local"});
    }
    write(QDir(f.root).filePath(f.file), "staged draft\n"); git(f.root, {"add", f.file});
    write(QDir(f.root).filePath(f.file), "working draft\r\n");
    write(QDir(f.root).filePath("private.bin"), QByteArray("private\0bytes", 13));
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    auto view = f.open(true);
    const auto flags = operation == 0 ? RepoView::MergeFlags(RepoView::FastForward)
        : operation == 1 ? RepoView::MergeFlags(RepoView::Rebase)
        : RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward;
    view->merge(flags,
        f.repo->lookupBranch("topic", GIT_BRANCH_LOCAL));
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    auto button = errorDialog(view)->findChild<QPushButton *>(
        operation == 0 ? "StashBeforeFastForward" : operation == 1 ? "StashBeforeRebase" : "StashBeforeMerge");
    QVERIFY(button && button->isEnabled());
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"stash", "list"}), QByteArray());
    if (changeAfterReview == 1)
      write(QDir(f.root).filePath(f.file), "newer draft\n");
    if (changeAfterReview == 2)
      git(f.root, {"symbolic-ref", "HEAD", "refs/heads/topic"});
    const auto index = read(f.repo->dir().filePath("index"));
    QPointer<QMessageBox> originalError = errorDialog(view);
    button->click();
    QTRY_VERIFY(originalError.isNull());
    if (changeAfterReview) {
      QTRY_VERIFY_WITH_TIMEOUT(errorDialog(view) && errorDialog(view)->isVisible(), 15000);
      QCOMPARE(git(f.root, {"stash", "list"}), QByteArray());
      QCOMPARE(read(f.repo->dir().filePath("index")), index);
      QCOMPARE(read(QDir(f.root).filePath(f.file)),
          changeAfterReview == 1 ? QByteArray("newer draft\n") : QByteArray("working draft\r\n"));
      return;
    }
    QTRY_VERIFY_WITH_TIMEOUT(!view->findChild<QObject *>("IntegrationStashWorker"), 15000);
    QVERIFY(!git(f.root, {"stash", "list"}).isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(read(QDir(f.root).filePath(f.file)), QByteArray("base\n"), 15000);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"show", "stash@{0}:" + f.file}), QByteArray("working draft"));
    QCOMPARE(git(f.root, {"show", "stash@{0}^2:" + f.file}), QByteArray("staged draft"));
    QCOMPARE(git(f.root, {"show", "stash@{0}^3:private.bin"}), QByteArray("private\0bytes", 13));
    git(f.root, {"stash", "apply", "--index"});
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working draft\r\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("staged draft"));
    QCOMPARE(read(QDir(f.root).filePath("private.bin")), QByteArray("private\0bytes", 13));
  }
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
    QTRY_VERIFY_WITH_TIMEOUT(!view->findChild<QObject *>("IntegrationStashWorker"), 15000);
    QVERIFY(!git(f.root, {"stash", "list"}).isEmpty());
    QCOMPARE(git(f.root, {"show", "stash@{0}:" + f.file}), QByteArray("working draft"));
    QCOMPARE(git(f.root, {"show", "stash@{0}^2:" + f.file}), QByteArray("staged draft"));
    QCOMPARE(git(f.root, {"show", "stash@{0}^3:private.bin"}), QByteArray("private\0bytes", 13));
    QTRY_COMPARE_WITH_TIMEOUT(read(QDir(f.root).filePath(f.file)), QByteArray("base\n"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(QDir(f.root).filePath("private.bin")), 15000);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QVERIFY(!QFile::exists(f.repo->dir().filePath("MERGE_HEAD")));
    git(f.root, {"stash", "apply", "--index"});
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("working draft\r\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("staged draft"));
    QCOMPARE(read(QDir(f.root).filePath("private.bin")), QByteArray("private\0bytes", 13));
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
  void abortMergePreservesWhitespaceOnlyWorkingChanges() {
    Fixture f;
    git(f.root, {"merge", "--no-ff", "--no-commit", "topic"});
    write(QDir(f.root).filePath(f.file), "topic \n");
    auto view = f.open(true);
    struct RestoreWhitespace {
      bool previous = Settings::instance()->isWhitespaceIgnored();
      ~RestoreWhitespace() { Settings::instance()->setWhitespaceIgnored(previous); }
    } restore;
    Settings::instance()->setWhitespaceIgnored(true);
    const auto index = read(f.repo->dir().filePath("index"));
    const auto mergeHead = read(f.repo->dir().filePath("MERGE_HEAD"));
    view->mergeAbort();
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    QVERIFY(errorDialog(view)->informativeText().contains("unstaged"));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("topic \n"));
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(f.repo->dir().filePath("MERGE_HEAD")), mergeHead);
  }
  void abortMergeReportsFailedResetAndKeepsRecoveryState() {
    Fixture f;
    git(f.root, {"merge", "--no-ff", "--no-commit", "topic"});
    write(QDir(f.root).filePath("other.txt"), "unrelated private\r\n");
    write(QDir(f.root).filePath("untracked.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    const auto index = read(f.repo->dir().filePath("index"));
    const auto mergeHead = read(f.repo->dir().filePath("MERGE_HEAD"));
    const auto working = read(QDir(f.root).filePath(f.file));
    QCOMPARE(working, QByteArray("topic\n"));
    const auto lockPath = f.repo->dir().filePath("index.lock");
    write(lockPath, "fixture lock\n");
    view->mergeAbort();
    QTRY_VERIFY(errorDialog(view) && errorDialog(view)->isVisible());
    QVERIFY(errorDialog(view)->text().contains("abort merge"));
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(f.repo->dir().filePath("MERGE_HEAD")), mergeHead);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), working);
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("unrelated private\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.bin")), QByteArray("private\0bytes", 13));
    QVERIFY(QFile::remove(lockPath));
    errorDialog(view)->accept();
    view->mergeAbort();
    QTRY_VERIFY(!QFile::exists(f.repo->dir().filePath("MERGE_HEAD")));
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("base\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("base"));
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("unrelated private\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.bin")), QByteArray("private\0bytes", 13));
  }
  void abortNativeIntegrationClearsOwnerState_data() {
    QTest::addColumn<QString>("operation");
    for (const auto operation : {"merge", "cherry-pick", "revert"})
      QTest::newRow(operation) << QString(operation);
  }
  void abortNativeIntegrationClearsOwnerState() {
    QFETCH(QString, operation);
    Fixture f;
    const auto topic = QString::fromLatin1(git(f.root, {"rev-parse", "topic"}));
    if (operation == "revert") git(f.root, {"cherry-pick", topic});
    write(QDir(f.root).filePath(f.file), "main conflict\n"); git(f.root, {"add", f.file}); git(f.root, {"commit", "-m", "Main conflict"});
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    QStringList args{operation, "--no-edit", topic};
    // A second item creates a real sequencer for cherry-pick and revert.
    if (operation != "merge") args << QString::fromLatin1(head);
    QCOMPARE(QProcess::execute("git", QStringList{"-C", f.root} + args), 1);
    const auto marker = operation == "merge" ? "MERGE_HEAD" : operation == "revert" ? "REVERT_HEAD" : "CHERRY_PICK_HEAD";
    QVERIFY(QFile::exists(f.repo->dir().filePath(marker)));
    if (operation != "merge") QVERIFY(QDir(f.repo->dir().filePath("sequencer")).exists());
    write(QDir(f.root).filePath("other.txt"), "unrelated private\r\n");
    write(QDir(f.root).filePath("untracked.bin"), QByteArray("private\0bytes", 13));
    auto view = f.open(true);
    view->mergeAbort();
    QTRY_VERIFY(!QFile::exists(f.repo->dir().filePath(marker)));
    QVERIFY(!QDir(f.repo->dir().filePath("sequencer")).exists());
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(QDir(f.root).filePath(f.file)), QByteArray("main conflict\n"));
    QCOMPARE(git(f.root, {"show", ":" + f.file}), QByteArray("main conflict"));
    QCOMPARE(read(QDir(f.root).filePath("other.txt")), QByteArray("unrelated private\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.bin")), QByteArray("private\0bytes", 13));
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
