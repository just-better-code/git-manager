// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/HistoricalChanges.h"
#include "git/Index.h"
#include "git/UndoLastCommit.h"
#include "git/ResetWorkflow.h"
#include "git/SelectiveStash.h"
#include "git/WorkingFileOperations.h"
#include "git/RewordCommit.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/CommitEditor.h"
#include "ui/GitFlowDialog.h"
#include "ui/HistoricalChangesDialog.h"
#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <functional>

class TestHistoricalChangesOwnership : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
private slots:
  void selectedChangesOwnRecoveryAndLeaveOtherFilesUntouched_data() {
    QTest::addColumn<bool>("history"); QTest::addColumn<bool>("abort");
    for (bool history : {false, true}) for (bool abort : {false, true})
      QTest::newRow(qPrintable(QString(history ? "History" : "Main") + (abort ? "-Abort" : "-Complete"))) << history << abort;
  }
  void selectedChangesOwnRecoveryAndLeaveOtherFilesUntouched() {
    QFETCH(bool, history); QFETCH(bool, abort);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    repo->appConfig().setValue("autofetch.enable", false); repo->appConfig().setValue("index.enable", false);
    const auto ownedPath = QDir(root).filePath("conflict.txt"), otherPath = QDir(root).filePath("other.txt"), untrackedPath = QDir(root).filePath("untracked.keep");
    write(ownedPath, "base\n"); write(otherPath, "other base\n"); git(root, {"add", "."});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"}); const auto base = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    git(root, {"checkout", "-b", "source"}); write(ownedPath, "source selected delta\n"); git(root, {"add", "conflict.txt"});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Source selected change"}); const auto source = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    git(root, {"checkout", "-b", "target", base}); write(ownedPath, "target original bytes\n"); git(root, {"add", "conflict.txt"});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Target"}); const auto originalHead = git(root, {"rev-parse", "HEAD"});
    write(otherPath, "unrelated staged bytes\r\n"); git(root, {"add", "other.txt"}); write(otherPath, "unrelated working bytes\r\n");
    write(untrackedPath, QByteArray("untracked exact bytes\0keep", 26));
    const auto otherIndex = git(root, {"ls-files", "--stage", "-z", "--", "other.txt"});
    const auto otherWorking = read(otherPath), untrackedWorking = read(untrackedPath);
    MainWindow window(repo); window.show(); Test::refresh(window.currentView(), true);
    auto view = window.currentView(); view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    QSignalSpy commits(view, &RepoView::commitCreated), transfers(view, &RepoView::remoteOperationFinished);
    view->commit();
    auto composer = view->findChild<QDialog *>("WorkspaceCommitDialog"); QVERIFY(composer);
    QTRY_VERIFY(composer->isVisible()); QTRY_COMPARE(QApplication::activeModalWidget(), composer);
    auto editor = composer->findChild<CommitEditor *>(); QVERIFY(editor);
    const QString draft = "Historical recovery must retain this draft"; editor->setMessage(draft);
    const auto reviewed = git::HistoricalChanges::inspect(root, source, {"conflict.txt"});
    QVERIFY2(reviewed.ok(), qPrintable(reviewed.error));
    const auto applied = git::HistoricalChanges::apply(reviewed);
    QVERIFY2(applied.ok(), qPrintable(applied.error)); QVERIFY(applied.changed);
    const auto pending = git::HistoricalChanges::pending(root);
    QVERIFY2(pending.ok(), qPrintable(pending.error)); QVERIFY(pending.active && pending.hasConflicts);
    QCOMPARE(pending.paths, QStringList{"conflict.txt"}); QVERIFY(!pending.session.isEmpty());
    QCOMPARE(repo->state(), int(GIT_REPOSITORY_STATE_NONE)); QVERIFY(repo->index().reload()); Test::refresh(view, true);
    const auto index = read(repo->dir().filePath("index")), ownedWorking = read(ownedPath), marker = read(pending.markerPath);
    const auto config = read(repo->dir().filePath("config"));
    editor->commit();
    QPointer<HistoricalChangesDialog> routed = view->findChild<HistoricalChangesDialog *>(); QVERIFY(routed && routed->isVisible());
    QVERIFY(composer->isHidden()); QCOMPARE(editor->message(), draft); QTRY_VERIFY(!QApplication::activeModalWidget());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(routed->grab().save(QDir(shots).filePath(history ? "historical-changes-history.png" : "historical-changes-main.png")));
    }
    auto close = routed->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Close); QVERIFY(close);
    QTest::mouseClick(close, Qt::LeftButton); QTRY_VERIFY(routed.isNull());
    QVERIFY(!view->canStashChanges());
    const QList<std::function<void()>> attempts{
      [view] { view->undoLastCommit(); }, [view] { view->promptToReset(); },
      [view, &repo] { view->checkout(repo->lookupBranch("source", GIT_BRANCH_LOCAL)); },
      [view] { view->commit(); }, [view] { view->promptToStash(); },
      [view, &repo, base] { view->reset(repo->lookupCommit(base), GIT_RESET_HARD); },
      [view, &repo, source] { view->checkout(repo->lookupCommit(source), QStringList{"conflict.txt"}); },
      [view, &repo] { view->merge(RepoView::Merge, repo->lookupBranch("source", GIT_BRANCH_LOCAL)); },
      [view] { view->openInteractiveRebase(); }, [view] { view->openBisect(); },
      [view] { view->openSubtree(git::SubtreeWorkflow::Add); }
    };
    for (const auto &attempt : attempts) {
      attempt(); QPointer<HistoricalChangesDialog> owner = view->findChild<HistoricalChangesDialog *>();
      QVERIFY(owner && owner->isVisible()); QVERIFY(!view->findChild<QDialog *>("NativeReplayDialog"));
      QCOMPARE(git(root, {"rev-parse", "HEAD"}), originalHead); QCOMPARE(read(repo->dir().filePath("index")), index); QCOMPARE(read(ownedPath), ownedWorking);
      QCOMPARE(read(pending.markerPath), marker); QCOMPARE(read(repo->dir().filePath("config")), config);
      QCOMPARE(git::HistoricalChanges::pending(root).session, pending.session);
      owner->reject(); QTRY_VERIFY(owner.isNull());
    }
    // Git Flow's actual initialize entry must also defer to the durable owner.
    QPointer<GitFlowDialog> flow = new GitFlowDialog(view); flow->selectConfiguration(); flow->open();
    QTRY_COMPARE(QApplication::activeModalWidget(), flow.data());
    flow->findChild<QLineEdit *>("FlowMainBranch")->setText("target");
    flow->findChild<QLineEdit *>("FlowDevelopBranch")->setText("develop");
    auto initialize = flow->findChild<QPushButton *>("InitializeGitFlow"); QVERIFY(initialize);
    QVERIFY(initialize->isEnabled()); QTest::mouseClick(initialize, Qt::LeftButton);
    QPointer<HistoricalChangesDialog> flowOwner = view->findChild<HistoricalChangesDialog *>(); QVERIFY(flowOwner && flowOwner->isVisible());
    QVERIFY(flow->isHidden()); QCOMPARE(read(repo->dir().filePath("config")), config); QCOMPARE(read(pending.markerPath), marker);
    flowOwner->reject(); QTRY_VERIFY(flowOwner.isNull()); flow->reject(); QTRY_VERIFY(flow.isNull());
    auto bar = view->findChild<QWidget *>("WorkspaceRecovery"); auto reviewButton = view->findChild<QPushButton *>("WorkspaceContinue"); auto abortButton = view->findChild<QPushButton *>("WorkspaceAbort");
    QVERIFY(bar && reviewButton && abortButton); QTRY_VERIFY(bar->isVisible()); QVERIFY(reviewButton->isEnabled() && reviewButton->text().contains("Review"));
    QTest::mouseClick(reviewButton, Qt::LeftButton);
    QPointer<HistoricalChangesDialog> owner = view->findChild<HistoricalChangesDialog *>(); QVERIFY(owner && owner->isVisible());
    QVERIFY(owner->findChild<QPushButton *>("HistoricalResolve")->isEnabled()); QVERIFY(!owner->findChild<QPushButton *>("HistoricalComplete")->isEnabled());
    owner->reject(); QTRY_VERIFY(owner.isNull());
    write(ownedPath, "staged manual resolution\n"); git(root, {"add", "conflict.txt"});
    // Even after conflicts are solved, the private owner must block competing
    // backends; native repository_state NONE and an empty unmerged index do not.
    QVERIFY(git(root, {"ls-files", "--unmerged", "-z"}).isEmpty()); QCOMPARE(repo->state(), int(GIT_REPOSITORY_STATE_NONE));
    const auto solvedIndex = read(repo->dir().filePath("index")), solvedOwned = read(ownedPath), solvedMarker = read(pending.markerPath);
    QVERIFY(git::UndoLastCommit::inspect(root).error.contains("pending history operation"));
    const auto resetRefused = git::ResetWorkflow::inspect(root, base, GIT_RESET_HARD);
    QVERIFY(resetRefused.error.contains("pending history operation")); QVERIFY(!resetRefused.attempted);
    QVERIFY(git::SelectiveStash::inspectAll(root).error.contains("pending history operation"));
    QVERIFY(git::WorkingFileOperations::inspect(root, "other.txt").error.contains("pending history operation"));
    QVERIFY(git::RewordCommit::inspect(root, QString::fromLatin1(originalHead)).error.contains("pending history operation"));
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), originalHead); QCOMPARE(read(repo->dir().filePath("index")), solvedIndex);
    QCOMPARE(read(ownedPath), solvedOwned); QCOMPARE(read(pending.markerPath), solvedMarker);
    if (abort) write(ownedPath, "current owned manual draft for fresh Abort review\n");
    QVERIFY(repo->index().reload()); Test::refresh(view, true);
    if (abort) {
      QTest::mouseClick(abortButton, Qt::LeftButton);
      owner = view->findChild<HistoricalChangesDialog *>(); QVERIFY(owner);
      QTRY_VERIFY(owner->findChild<QDialog *>("HistoricalAbortConfirmation"));
      auto confirmation = owner->findChild<QDialog *>("HistoricalAbortConfirmation");
      auto preview = confirmation->findChild<QPlainTextEdit *>("HistoricalAbortOwnedState"); QVERIFY(preview);
      QVERIFY(preview->toPlainText().contains("current owned manual draft for fresh Abort review"));
      QVERIFY(!preview->toPlainText().contains("unrelated working bytes"));
      QTest::mouseClick(confirmation->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel), Qt::LeftButton);
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(view->historicalChangesActive());
      QCOMPARE(read(ownedPath), QByteArray("current owned manual draft for fresh Abort review\n"));
      owner->reject(); QTRY_VERIFY(owner.isNull()); QTest::mouseClick(abortButton, Qt::LeftButton);
      owner = view->findChild<HistoricalChangesDialog *>(); QVERIFY(owner);
      QTRY_VERIFY(owner->findChild<QDialog *>("HistoricalAbortConfirmation"));
      confirmation = owner->findChild<QDialog *>("HistoricalAbortConfirmation");
      auto accept = confirmation->findChild<QPushButton *>("HistoricalAbortConfirm"); QVERIFY(accept); QTest::mouseClick(accept, Qt::LeftButton);
    } else {
      QTest::mouseClick(reviewButton, Qt::LeftButton); owner = view->findChild<HistoricalChangesDialog *>(); QVERIFY(owner);
      auto refresh = owner->findChild<QPushButton *>("HistoricalRefresh"); QVERIFY(refresh); QTest::mouseClick(refresh, Qt::LeftButton);
      auto complete = owner->findChild<QPushButton *>("HistoricalComplete"); QTRY_VERIFY(complete->isEnabled()); QTest::mouseClick(complete, Qt::LeftButton);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!view->historicalChangesActive(), 30000); QTRY_VERIFY(owner.isNull()); QTRY_VERIFY(!bar->isVisible());
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), originalHead); QCOMPARE(commits.size(), 0); QCOMPARE(transfers.size(), 0);
    QCOMPARE(read(otherPath), otherWorking); QCOMPARE(read(untrackedPath), untrackedWorking); QCOMPARE(git(root, {"ls-files", "--stage", "-z", "--", "other.txt"}), otherIndex);
    QCOMPARE(editor->message(), draft);
    if (abort) {
      QCOMPARE(read(ownedPath), QByteArray("target original bytes\n")); QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("target original bytes"));
      QVERIFY(git(root, {"diff", "--cached", "--name-only", "--", "conflict.txt"}).isEmpty());
    } else {
      QCOMPARE(read(ownedPath), QByteArray("staged manual resolution\n")); QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("staged manual resolution"));
      QCOMPARE(git(root, {"diff", "--cached", "--name-only", "--", "conflict.txt"}), QByteArray("conflict.txt"));
    }
  }
};
TEST_MAIN(TestHistoricalChangesOwnership)
#include "HistoricalChangesOwnership.moc"
