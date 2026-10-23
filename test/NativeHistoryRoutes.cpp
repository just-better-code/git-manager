// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/InteractiveRebase.h"
#include "git/Diff.h"
#include "ui/CommitEditor.h"
#include "ui/InteractiveRebaseDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QFile>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTextEdit>
#include <QTimer>
#include <QScopeGuard>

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
