// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/InteractiveRebase.h"
#include "git/Config.h"
#include "git/Diff.h"
#include "ui/CommitEditor.h"
#include "ui/InteractiveRebaseDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include <QFile>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTextEdit>
#include <QTimer>
#include <QScopeGuard>
#include <QToolButton>
#include <QSignalSpy>
#include <QSettings>

class TestNativeHistoryRoutes : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args); p.closeWriteChannel();
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture Git: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput().trimmed();
  }
  static void write(const QString &root, const QString &path, const QByteArray &bytes) {
    QFile file(QDir(root).filePath(path));
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
private slots:
  void primaryCommitOpensCleanNativeRecovery_data() {
    QTest::addColumn<bool>("split");
    QTest::newRow("Edit without staging") << false;
    QTest::newRow("Split after the final piece") << true;
  }
  void primaryCommitOpensCleanNativeRecovery() {
    QFETCH(bool, split);
    const QStringList settingsKeys{"toolbar/commands", "toolbar/configVersion", "toolbar/textBelowIcons"};
    QHash<QString, QVariant> previousSettings;
    for (const auto &key : settingsKeys) previousSettings.insert(key, QSettings().value(key));
    const auto restoreSettings = qScopeGuard([previousSettings] {
      QSettings settings;
      for (auto it = previousSettings.cbegin(); it != previousSettings.cend(); ++it)
        if (it.value().isValid()) settings.setValue(it.key(), it.value()); else settings.remove(it.key());
    });
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    git(root, {"config", "commit.gpgsign", "false"});
    for (const auto name : {"one", "two", "three"}) {
      write(root, name, QByteArray(name) + '\n'); git(root, {"add", name}); git(root, {"commit", "-m", name});
    }
    const auto originalTree = git(root, {"rev-parse", "HEAD^{tree}"});
    const auto oldest = QString::fromLatin1(git(root, {"rev-parse", split ? "HEAD~2" : "HEAD~1"}));
    auto plan = git::InteractiveRebase::inspect(root, oldest); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = split ? "split" : "edit";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.active);
    if (split) {
      result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Continue, "Root piece");
      QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive);
      QVERIFY(!result.state.canEditMessage && !result.state.splitMissing);
    }
    QVERIFY(git(root, {"diff", "--cached", "--name-only"}).isEmpty());
    write(root, "private.bin", QByteArray("keep\0raw\r\n", 10));
    repo->appConfig().setValue("autofetch.enable", false);
    repo->appConfig().setValue("autopush.enable", true);
    QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    const auto pausedHead = git(root, {"rev-parse", "HEAD"});
    auto toolbar = window->findChild<ToolBar *>(); QVERIFY(toolbar); toolbar->applyCommands({"commit"}, true);
    auto action = toolbar->findChild<QAction *>("toolbar.commit"); QVERIFY(action);
    QTRY_VERIFY(action->isEnabled());
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    QSignalSpy remote(view, &RepoView::remoteOperationFinished);
    QTest::mouseClick(button, Qt::LeftButton);
    QPointer<InteractiveRebaseDialog> dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QPushButton *>("ReloadInteractiveRebase")->isEnabled(), 15000);
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), pausedHead);
    QVERIFY(dialog->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    auto menuCommit = window->findChild<QAction *>("command.commit"); QVERIFY(menuCommit && menuCommit->isEnabled());
    menuCommit->trigger();
    dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    auto next = dialog->findChild<QPushButton *>("ContinueInteractiveRebase"); QVERIFY(next);
    QTRY_VERIFY_WITH_TIMEOUT(next->isEnabled(), 15000);
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), pausedHead);
    next->click();
    QTRY_VERIFY_WITH_TIMEOUT(!git::InteractiveRebase::isActive(root), 15000);
    QTRY_VERIFY(dialog->findChild<QPushButton *>("ReloadInteractiveRebase")->isEnabled());
    QCOMPARE(git(root, {"rev-parse", "HEAD^{tree}"}), originalTree); QCOMPARE(remote.size(), 0);
    QFile privateFile(QDir(root).filePath("private.bin")); QVERIFY(privateFile.open(QIODevice::ReadOnly));
    QCOMPARE(privateFile.readAll(), QByteArray("keep\0raw\r\n", 10));
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
  }
  void failedSplitAbortKeepsPreparationDetailsAndCanRetry() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    git(root, {"config", "commit.gpgsign", "false"});
    for (const auto name : {"one", "two"}) {
      write(root, name, QByteArray(name) + '\n'); git(root, {"add", name}); git(root, {"commit", "-m", name});
    }
    const auto originalHead = git(root, {"rev-parse", "HEAD"});
    const auto branch = QString::fromUtf8(git(root, {"symbolic-ref", "HEAD"}));
    QVERIFY(branch.startsWith("refs/heads/"));
    const auto first = QString::fromLatin1(git(root, {"rev-parse", "HEAD~1"}));
    auto plan = git::InteractiveRebase::inspect(root, first); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = "split";
    auto result = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(result.state.splitActive);
    git(root, {"rm", "--cached", "one"});
    write(root, "private.bin", QByteArray("private\0", 8));
    const auto lock = repo->dir().filePath("HEAD.lock"); write(repo->dir().path(), "HEAD.lock", "busy");
    result = git::InteractiveRebase::resume(result.state, git::InteractiveRebase::Abort);
    QVERIFY(!result.ok()); QVERIFY(result.changed); QVERIFY(result.output.contains("Split draft paths were prepared for Abort"));
    QVERIFY(result.error.contains("lock")); QVERIFY(result.state.active);
    QVERIFY(QFile::remove(lock));
    const auto paused = git::InteractiveRebase::status(root); QVERIFY2(paused.ok(), qPrintable(paused.error));
    result = git::InteractiveRebase::resume(paused.state, git::InteractiveRebase::Abort);
    QVERIFY2(result.ok(), qPrintable(result.error + result.output)); QVERIFY(!result.state.active);
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), originalHead); QCOMPARE(git(root, {"symbolic-ref", "HEAD"}), branch.toUtf8());
    QVERIFY(git(root, {"diff", "--cached", "--name-only"}).isEmpty()); QVERIFY(git(root, {"diff", "--name-only"}).isEmpty());
    QFile privateFile(QDir(root).filePath("private.bin")); QVERIFY(privateFile.open(QIODevice::ReadOnly));
    QCOMPARE(privateFile.readAll(), QByteArray("private\0", 8));
  }
  void commitFocusAndContinueUseNativeSequencer_data() {
    QTest::addColumn<bool>("abort"); QTest::newRow("continue") << false; QTest::newRow("abort") << true;
  }
  void commitFocusAndContinueUseNativeSequencer() {
    QFETCH(bool, abort);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    git(root, {"config", "commit.gpgsign", "false"});
    for (const auto name : {"one", "two", "three"}) {
      write(root, name, QByteArray(name) + '\n'); git(root, {"add", name}); git(root, {"commit", "-m", name});
    }
    const auto head = git(root, {"rev-parse", "HEAD"});
    const auto oldest = QString::fromLatin1(git(root, {"rev-parse", "HEAD~1"}));
    auto plan = git::InteractiveRebase::inspect(root, oldest); QVERIFY2(plan.ok(), qPrintable(plan.error));
    auto entries = plan.plan.entries; entries[0].action = "edit";
    const auto started = git::InteractiveRebase::start(plan.plan, entries, false, false);
    QVERIFY2(started.ok(), qPrintable(started.error)); QVERIFY(started.state.editPaused);
    QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QVERIFY(view->nativeInteractiveRebaseActive()); QVERIFY(view->rebaseOngoing());
    view->focusPanel(RepoView::CommitPanel);
    QPointer<InteractiveRebaseDialog> dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QPushButton *>("AmendInteractiveRebase")->isEnabled(), 15000);
    dialog->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    QTimer answer;
    connect(&answer, &QTimer::timeout, this, [view] {
      for (auto box : view->findChildren<QMessageBox *>())
        if (box->isVisible() && box->button(QMessageBox::Yes)) box->button(QMessageBox::Yes)->click();
    });
    if (abort) { answer.start(10); view->abortRebase(); } else view->continueRebase();
    QTRY_VERIFY_WITH_TIMEOUT(!git::InteractiveRebase::isActive(root), 15000);
    answer.stop();
    QCOMPARE(git(root, {"log", "-3", "--format=%s"}), QByteArray("three\ntwo\none"));
    if (abort) QCOMPARE(git(root, {"rev-parse", "HEAD"}), head);
    QVERIFY(!view->rebaseOngoing());
    dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    QTRY_VERIFY_WITH_TIMEOUT(dialog->findChild<QPushButton *>("ReloadInteractiveRebase")->isEnabled(), 15000);
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
  }
  void operationMessageDoesNotReplaceDraftOnRefresh() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    git(root, {"config", "commit.gpgsign", "false"});
    write(root, "file", "initial\n"); git(root, {"add", "file"}); git(root, {"commit", "-m", "Initial"});
    write(root, "file", "staged\n"); git(root, {"add", "file"});
    QPointer<MainWindow> window = new MainWindow(repo); window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView(); Test::refresh(view, true); view->focusPanel(RepoView::CommitPanel);
    auto editor = view->findChild<CommitEditor *>(); QVERIFY(editor);
    auto message = editor->findChild<QTextEdit *>("MessageEditor"); QVERIFY(message);
    message->setPlainText("My existing draft");
    write(root, ".git/MERGE_MSG", "Subtree merge\n\ngit-subtree-dir: vendor/lib\n");
    editor->setDiff(git::Diff()); QCOMPARE(message->toPlainText(), QString("My existing draft"));
    auto use = editor->findChild<QPushButton *>("UseUndoneCommitMessage"); QVERIFY(use && !use->isHidden());
    use->click(); QCOMPARE(message->toPlainText(), QString("Subtree merge\n\ngit-subtree-dir: vendor/lib\n"));
    message->undo(); QCOMPARE(message->toPlainText(), QString("My existing draft"));
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestNativeHistoryRoutes)
#include "NativeHistoryRoutes.moc"
