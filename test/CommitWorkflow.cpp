// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Branch.h"
#include "git/Commit.h"
#include "git/Config.h"
#include "git/Signature.h"
#include "git/Tree.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/CommitEditor.h"
#include "ui/ToolBar.h"
#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QFutureWatcher>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTextEdit>
#include <QToolButton>

namespace {
QByteArray runGit(const QString &directory, const QStringList &args) {
  QProcess process;
  process.start("git", QStringList{"-C", directory} + args);
  if (!process.waitForFinished(15000) || process.exitCode())
    qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
  return process.readAllStandardOutput().trimmed();
}
void write(const QString &path, const QByteArray &data) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
    qFatal("Fixture write failed");
}
struct Fixture {
  Test::ScratchRepository repo;
  QPointer<MainWindow> window;
  QString path() { return repo->workdir().path(); }
  explicit Fixture(bool partial = true, bool merge = false) {
    runGit(path(), {"config", "commit.gpgsign", "false"});
    runGit(path(), {"config", "core.hooksPath", repo->dir().filePath("test-hooks")});
    runGit(path(), {"config", "user.name", "Original Author"});
    runGit(path(), {"config", "user.email", "original@example.test"});
    write(repo->workdir().filePath("file.txt"), "base\n");
    runGit(path(), {"add", "."});
    runGit(path(), {"commit", "-m", "Initial commit"});
    runGit(path(), {"branch", "-M", "main"});
    if (merge) {
      runGit(path(), {"checkout", "-b", "feature"});
      write(repo->workdir().filePath("feature.txt"), "feature\n");
      runGit(path(), {"add", "."});
      runGit(path(), {"commit", "-m", "Feature"});
      runGit(path(), {"checkout", "main"});
      runGit(path(), {"merge", "--no-ff", "feature", "-m", "Merge feature"});
    }
    runGit(path(), {"config", "user.name", "Current Committer"});
    runGit(path(), {"config", "user.email", "current@example.test"});
    if (partial) {
      write(repo->workdir().filePath("file.txt"), "staged\n");
      runGit(path(), {"add", "file.txt"});
      write(repo->workdir().filePath("file.txt"), "working\n");
    }
    repo->index().read();
    repo->appConfig().setValue("autopush.enable", false);
  }
  void open(bool dirty = true) {
    window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window failed to open");
    Test::refresh(view(), dirty);
    view()->commit();
  }
  RepoView *view() { return window->currentView(); }
  QDialog *dialog() { return view()->findChild<QDialog *>("WorkspaceCommitDialog"); }
  QTextEdit *message() { return dialog()->findChild<QTextEdit *>("MessageEditor"); }
  QCheckBox *amend() { return dialog()->findChild<QCheckBox *>("AmendLastCommit"); }
  QPushButton *submit() { return dialog()->findChild<QPushButton *>("SubmitCommit"); }
  QPushButton *submitPush() { return dialog()->findChild<QPushButton *>("SubmitCommitPush"); }
  QList<LogEntry *> pushes() {
    QList<LogEntry *> entries;
    for (auto entry : view()->findChildren<LogEntry *>())
      if (entry->title() == "Push") entries << entry;
    return entries;
  }
  bool transferFinished() {
    return view()->findChildren<QFutureWatcherBase *>(QString(), Qt::FindDirectChildrenOnly).isEmpty();
  }
  ~Fixture() {
    if (window) window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
}

class TestCommitWorkflow : public QObject {
  Q_OBJECT
private slots:
  void standaloneAmendUsesCommitDialog() {
    Fixture f;
    const auto before = f.repo->head().target();
    f.open();
    f.dialog()->reject();
    auto toolbar = f.window->toolBar();
    toolbar->applyCommands({"amend", "commit"}, false);
    auto action = f.window->findChild<QAction *>("command.amend"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    f.window->activateWindow();
    QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    QVERIFY(f.amend()->isChecked());
    QCOMPARE(f.message()->toPlainText(), before.message());
    f.message()->setPlainText("Amended via standalone button");
    QVERIFY(f.submit()->isEnabled());
    QTest::mouseClick(f.submit(), Qt::LeftButton);
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto after = f.repo->head().target();
    QVERIFY(after.id() != before.id());
    QCOMPARE(after.message(), QString("Amended via standalone button"));
    QCOMPARE(after.parents().size(), before.parents().size());
    QCOMPARE(after.blob("file.txt").content(), QByteArray("staged\n"));
    QFile working(f.repo->workdir().filePath("file.txt"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("working\n"));
  }
  void amendPreservesParentsAuthorAndUnstagedBytes() {
    Fixture f(true, true);
    const auto before = f.repo->head().target();
    const auto count = runGit(f.path(), {"rev-list", "--count", "HEAD"});
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    QVERIFY(f.amend()->isEnabled());
    f.message()->setPlainText("Normal draft");
    f.amend()->click();
    QCOMPARE(f.message()->toPlainText(), before.message());
    f.amend()->click();
    QCOMPARE(f.message()->toPlainText(), QString("Normal draft"));
    f.amend()->click();
    f.message()->setPlainText("Amended merge");
    f.dialog()->reject();
    f.view()->commit();
    QTRY_VERIFY(f.dialog()->isVisible());
    QVERIFY(f.amend()->isChecked());
    QCOMPARE(f.message()->toPlainText(), QString("Amended merge"));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(f.dialog()->grab().save(QDir(shots).filePath("commit-amend.png")));
    QVERIFY(f.submit()->isEnabled());
    f.submit()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto after = f.repo->head().target();
    QVERIFY(after.id() != before.id());
    QCOMPARE(after.message(), QString("Amended merge"));
    QCOMPARE(after.parents().size(), 2);
    for (int i = 0; i < 2; ++i) QCOMPARE(after.parents()[i].id(), before.parents()[i].id());
    QCOMPARE(after.author().name(), before.author().name());
    QCOMPARE(after.author().email(), before.author().email());
    QCOMPARE(after.author().date(), before.author().date());
    QCOMPARE(after.committer().name(), QString("Current Committer"));
    QCOMPARE(after.blob("file.txt").content(), QByteArray("staged\n"));
    QFile working(f.repo->workdir().filePath("file.txt"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("working\n"));
    QCOMPARE(runGit(f.path(), {"rev-list", "--count", "HEAD"}), count);
    QCOMPARE(f.repo->index().isStaged("file.txt"), git::Index::Unstaged);
    QVERIFY(!f.amend()->isChecked());
  }
  void messageOnlyAmendAndMovedHead() {
    Fixture f(false);
    const auto before = f.repo->head().target();
    f.open(false);
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    QVERIFY(!f.submit()->isEnabled());
    f.amend()->click();
    f.message()->setPlainText("  \n  ");
    QVERIFY(!f.submit()->isEnabled());
    QVERIFY(!f.submitPush()->isEnabled());
    f.message()->setPlainText("Message only");
    QTRY_VERIFY(f.submit()->isEnabled());
    f.submit()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    auto after = f.repo->head().target();
    QCOMPARE(after.message(), QString("Message only"));
    QVERIFY(after.tree() == before.tree());
    QCOMPARE(after.parents().size(), 0);
    Test::refresh(f.view(), false);
    f.view()->commit();
    f.amend()->click();
    const auto expected = f.view()->findChild<CommitEditor *>()->amendedHead();
    runGit(f.path(), {"commit", "--allow-empty", "-m", "External commit"});
    Test::refresh(f.view(), false);
    QTRY_VERIFY(!f.submit()->isEnabled());
    const auto moved = f.repo->head().target().id();
    QVERIFY(!f.view()->amendHead(expected, "Must not amend the new HEAD"));
    QCOMPARE(f.repo->head().target().id(), moved);
    QVERIFY(f.dialog()->isVisible());
    QCOMPARE(f.message()->toPlainText(), QString("Message only"));
  }
  void commitAndPushUsesIndexAndEstablishesTracking() {
    Fixture f;
    QTemporaryDir remote;
    runGit(remote.path(), {"init", "--bare", "-b", "main"});
    runGit(f.path(), {"remote", "add", "origin", remote.path()});
    f.repo->appConfig().setValue("autopush.enable", true);
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    f.message()->setPlainText("Commit and push");
    QVERIFY(f.submitPush()->isEnabled());
    f.submitPush()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(f.transferFinished(), 15000);
    QCOMPARE(runGit(remote.path(), {"rev-parse", "refs/heads/main"}), f.repo->head().target().id().toByteArray().toHex());
    QCOMPARE(runGit(remote.path(), {"show", "main:file.txt"}), QByteArray("staged"));
    QCOMPARE(runGit(f.path(), {"config", "branch.main.remote"}), QByteArray("origin"));
    QCOMPARE(runGit(f.path(), {"config", "branch.main.merge"}), QByteArray("refs/heads/main"));
    QCOMPARE(f.pushes().size(), 1);
    QVERIFY(f.window->isSideBarVisible());
  }
  void rejectedAmendPushKeepsLocalCommitAndRemoteHistory() {
    Fixture f;
    QTemporaryDir remote;
    runGit(remote.path(), {"init", "--bare", "-b", "main"});
    runGit(f.path(), {"remote", "add", "origin", remote.path()});
    runGit(f.path(), {"push", "-u", "origin", "main"});
    const auto published = runGit(remote.path(), {"rev-parse", "main"});
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    f.amend()->click();
    f.message()->setPlainText("Amend published commit");
    QVERIFY(f.submitPush()->isEnabled());
    f.submitPush()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(f.transferFinished(), 15000);
    QCOMPARE(f.repo->head().target().message(), QString("Amend published commit"));
    QVERIFY(f.repo->head().target().id().toByteArray().toHex() != published);
    QCOMPARE(runGit(remote.path(), {"rev-parse", "main"}), published);
    QVERIFY(!f.pushes().isEmpty());
    bool failure = false;
    for (auto entry : f.pushes().first()->findChildren<LogEntry *>())
      failure |= entry->kind() == LogEntry::Error;
    QVERIFY(failure);
    QVERIFY(f.view()->isLogVisible());
  }
  void failedCommitDoesNotPushAndRetainsDraft() {
    Fixture f;
    const auto before = f.repo->head().target().id();
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    f.message()->setPlainText("Retain this draft");
    const auto lock = f.repo->dir().filePath("refs/heads/main.lock");
    write(lock, "locked\n");
    f.submitPush()->click();
    QCOMPARE(f.repo->head().target().id(), before);
    QVERIFY(f.dialog()->isVisible());
    QCOMPARE(f.message()->toPlainText(), QString("Retain this draft"));
    QVERIFY(f.pushes().isEmpty());
    QVERIFY(QFile::remove(lock));
  }
};
TEST_MAIN(TestCommitWorkflow)
#include "CommitWorkflow.moc"
