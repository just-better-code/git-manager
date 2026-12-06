// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "dialogs/CloneDialog.h"
#include "dialogs/MergeDialog.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/RemoteCallbacks.h"
#include "ui/BlameEditor.h"
#include "editor/TextEditor.h"
#include "git/AnnotatedCommit.h"
#include "git/Commit.h"
#include <QClipboard>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QSignalSpy>
#include <QThread>
#include <QTextEdit>
#include <memory>

class TestLogErrorDialogs : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
      qFatal("Fixture file write failed");
  }
  struct Fixture {
    Test::ScratchRepository repo;
    std::unique_ptr<MainWindow> window;
    Fixture() {
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
      window = std::make_unique<MainWindow>(repo);
      window->resize(1200, 800);
      window->show();
      Test::refresh(window->currentView(), false);
    }
    QMessageBox *dialog() const {
      return window->findChild<QMessageBox *>("GitOperationErrorDialog");
    }
  };
private slots:
  void editorSaveFailureKeepsDraftDirtyAndDoesNotEmitSaved() {
    QTemporaryDir temporary; QVERIFY(temporary.isValid()); QDir directory(temporary.path());
    QVERIFY(directory.mkdir("draft"));
    const auto path = directory.filePath("draft/file.txt"); write(path, "original bytes\n");
    BlameEditor editor; QVERIFY(editor.load(path, git::Blob(), git::Commit())); editor.show();
    editor.editor()->setText("unsaved replacement\n"); QVERIFY(editor.editor()->modify());
    const auto draft = editor.editor()->getText(editor.editor()->textLength());
    QSignalSpy saved(&editor, &BlameEditor::saved);
    // A missing parent fails for privileged test runners too; the original
    // file remains in the renamed directory as a byte-for-byte witness.
    QVERIFY(directory.rename("draft", "retained-original"));
    editor.save();
    QTRY_VERIFY(editor.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = editor.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->detailedText().contains(path)); QCOMPARE(saved.size(), 0);
    QVERIFY(editor.editor()->modify()); QCOMPARE(editor.editor()->getText(editor.editor()->textLength()), draft);
    QFile original(directory.filePath("retained-original/file.txt")); QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("original bytes\n"));
    QTest::mouseClick(error->button(QMessageBox::Close), Qt::LeftButton);
    QVERIFY(directory.mkdir("draft")); editor.save();
    QCOMPARE(saved.size(), 1); QVERIFY(!editor.editor()->modify());
    QFile written(path); QVERIFY(written.open(QIODevice::ReadOnly)); QVERIFY(written.readAll().contains("unsaved replacement"));
  }
  void longDiagnosticKeepsPrimaryTextShortAndFullDetailsCopyable() {
    QWidget owner;
    owner.show();
    const QString reason = QString(40, 'a') + " refs/heads/topic\n"
        "fatal: Unable to update the selected branch because its index could not be read. "
        + QString("Additional native diagnostic data. ").repeated(80)
        + "\nfinal native diagnostic marker";
    MainWindow::showOperationError(&owner, "Fixture operation", reason, "fixture repository");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    QPointer<QMessageBox> error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->informativeText().startsWith("fatal: Unable to update the selected branch"));
    QVERIFY(error->informativeText().size() <= 320);
    QVERIFY(!error->informativeText().contains("final native diagnostic marker"));
    QVERIFY(error->detailedText().contains(reason));
    QVERIFY(error->detailedText().contains("fixture repository"));
    auto copy = error->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy);
    QTest::mouseClick(copy, Qt::LeftButton);
    QVERIFY(QApplication::clipboard()->text().contains(reason));
    QVERIFY(error && error->isVisible());
    QTest::mouseClick(error->button(QMessageBox::Close), Qt::LeftButton);
    QTRY_VERIFY(error.isNull());
    QCOMPARE(MainWindow::summarizeOperationError("native failure: literal <file>.txt"),
        QString("native failure: literal <file>.txt"));
  }
  void actionableDiagnostics_data() {
    QTest::addColumn<QString>("reason");
    QTest::addColumn<QString>("nextStep");
    QTest::newRow("authentication")
        << QString("fatal: Authentication failed for 'https://example.test/team/repo.git'")
        << QString("credentials or SSH key");
    QTest::newRow("ssh") << QString("git@example.test: Permission denied (publickey).")
        << QString("credentials or SSH key");
    QTest::newRow("rejected") << QString(" ! [rejected] topic -> topic (non-fast-forward)")
        << QString("Fetch, review the remote branch");
    QTest::newRow("lock") << QString("fatal: Unable to create '/fixture/.git/index.lock': File exists.")
        << QString("no Git process");
    QTest::newRow("conflict") << QString("CONFLICT (content): Merge conflict in fixture.txt")
        << QString("Conflict Solver");
    QTest::newRow("unknown") << QString("native stage failure") << QString();
    QTest::newRow("conflict-path") << QString("cannot read 'unresolved conflicts.txt'") << QString();
    QTest::newRow("authentication-path") << QString("cannot read 'Authentication failed.txt'") << QString();
    QTest::newRow("lock-permission")
        << QString("fatal: Unable to create '/fixture/.git/index.lock': Permission denied") << QString();
  }
  void actionableDiagnostics() {
    QFETCH(QString, reason);
    QFETCH(QString, nextStep);
    QWidget owner;
    owner.show();
    MainWindow::showOperationError(&owner, "Fixture operation", reason, "fixture repository");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->detailedText().contains(reason));
    QVERIFY(error->informativeText().contains(MainWindow::summarizeOperationError(reason)));
    if (nextStep.isEmpty()) QCOMPARE(error->informativeText(), reason);
    else QVERIFY(error->informativeText().contains(nextStep));
    QTest::mouseClick(error->button(QMessageBox::Close), Qt::LeftButton);
  }
  void credentialsAreRedactedInOutputDetailsAndClipboard() {
    const QString raw = "Authentication failed for https://user:secret@example.test/team/repo.git"
        "?access_token=query-secret&ref=topic\nAuthorization: Bearer header-secret\n"
        "https://token-secret@example.test/team/other.git";
    LogEntry entry(LogEntry::Error, raw, "https://title-secret@example.test/team/repo.git");
    QVERIFY(!entry.text().contains("secret"));
    QVERIFY(!entry.title().contains("title-secret"));
    QVERIFY(entry.text().contains("example.test/team/repo.git"));
    QVERIFY(entry.text().contains("ref=topic"));
    entry.setText(raw);
    QVERIFY(!entry.text().contains("secret"));
    LogEntry remoteLog;
    RemoteCallbacks callbacks(RemoteCallbacks::Send, &remoteLog, QString(), "origin");
    callbacks.sideband(raw);
    callbacks.rejected("refs/heads/topic", raw);
    QVERIFY(!callbacks.diagnosticDetails().contains("secret"));
    QVERIFY(callbacks.diagnosticDetails().contains("refs/heads/topic"));
    callbacks.sideband("\nhttps://split-");
    callbacks.sideband("secret@example.test/team/repo.git?token=split-");
    callbacks.sideband("secret\n");
    QVERIFY(!callbacks.diagnosticDetails().contains("secret"));
    QWidget owner;
    owner.show();
    MainWindow::showOperationError(&owner, "Fetch", raw,
        "https://context-secret@example.test/team/repo.git");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(!error->informativeText().contains("secret"));
    QVERIFY(!error->detailedText().contains("secret"));
    auto copy = error->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy);
    QTest::mouseClick(copy, Qt::LeftButton);
    QVERIFY(!QApplication::clipboard()->text().contains("secret"));
    QVERIFY(QApplication::clipboard()->text().contains("example.test/team/repo.git"));
    auto close = error->button(QMessageBox::Close);
    QVERIFY(error->isVisible());
    QTest::mouseClick(close, Qt::LeftButton);
  }
  void copyKeepsDialogOpenAndAllCloseMethodsWork_data() {
    QTest::addColumn<int>("method");
    QTest::newRow("Close") << 0;
    QTest::newRow("Escape") << 1;
    QTest::newRow("window-close") << 2;
  }
  void copyKeepsDialogOpenAndAllCloseMethodsWork() {
    QFETCH(int, method);
    QWidget owner;
    owner.show();
    MainWindow::showOperationError(&owner, "Fetch", "fixture failure");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    QPointer<QMessageBox> error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    auto copy = error->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy);
    QTest::mouseClick(copy, Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(error && error->isVisible());
    if (method == 0) QTest::mouseClick(error->button(QMessageBox::Close), Qt::LeftButton);
    else if (method == 1) QTest::keyClick(error, Qt::Key_Escape);
    else QVERIFY(error->close());
    QTRY_VERIFY(error.isNull());
  }
  void actualOperationErrorsAlwaysClose_data() {
    QTest::addColumn<bool>("history");
    QTest::addColumn<QString>("operation");
    QTest::addColumn<int>("method");
    for (bool history : {false, true})
      for (const auto operation : {"log", "remote-rejection", "merge", "fetch", "push"})
        for (int method = 0; method < 3; ++method) {
          const auto name = QString("%1-%2-%3").arg(history ? "History" : "Main", operation)
              .arg(QStringList{"Close", "Escape", "window-close"}.at(method));
          QTest::newRow(qPrintable(name)) << history << QString(operation) << method;
        }
  }
  void actualOperationErrorsAlwaysClose() {
    QFETCH(bool, history);
    QFETCH(QString, operation);
    QFETCH(int, method);
    Fixture f;
    const auto path = f.repo->workdir().path();
    const auto file = QDir(path).filePath("merge.txt");
    write(file, "base\n");
    git(path, {"add", "merge.txt"});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    const auto branch = git(path, {"branch", "--show-current"});
    git(path, {"checkout", "-b", "topic"});
    write(file, "incoming\n");
    git(path, {"add", "merge.txt"});
    git(path, {"-c", "commit.gpgsign=false", "commit", "-m", "Incoming"});
    const auto target = git(path, {"rev-parse", "HEAD"});
    git(path, {"checkout", QString::fromUtf8(branch)});
    write(file, "uncommitted\n");
    const auto originalHead = git(path, {"rev-parse", "HEAD"});
    const auto originalStatus = git(path, {"status", "--porcelain"});
    auto view = f.window->currentView();
    Test::refresh(view);
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    view->setLogVisible(false);
    QDialog modal(f.window.get());
    modal.setWindowModality(Qt::WindowModal);
    modal.show();
    QTRY_COMPARE(QApplication::activeModalWidget(), &modal);
    QString dialogName = "GitOperationErrorDialog";
    if (operation == "log") {
      view->addLogEntry("selected files", "Stage")->addEntry(LogEntry::Error, "native stage failure");
    } else if (operation == "remote-rejection") {
      RemoteCallbacks callbacks(RemoteCallbacks::Send, view->addLogEntry("origin", "Push"),
          QString(), "origin", view, f.repo);
      callbacks.rejected("refs/heads/topic", "fixture rejection");
    } else if (operation == "merge") {
      view->merge(RepoView::MergeFlags(RepoView::Merge) | RepoView::NoFastForward,
          f.repo->lookupCommit(QString::fromLatin1(target)).annotatedCommit(),
          view->addLogEntry("topic into current", "Merge"));
    } else if (operation == "fetch") {
      dialogName = "FetchErrorDialog";
      auto remote = f.repo->addRemote("offline", QDir(path).filePath("missing.git"));
      QSignalSpy finished(view, &RepoView::remoteOperationFinished);
      view->fetch(remote);
      QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
      QVERIFY(!finished.first()[1].toBool());
    } else {
      dialogName = "PushErrorDialog";
      view->push();
    }
    QTRY_VERIFY(modal.findChild<QMessageBox *>(dialogName));
    QPointer<QMessageBox> error = modal.findChild<QMessageBox *>(dialogName);
    QTRY_VERIFY(error->isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), error.data());
    QCOMPARE(error->parentWidget(), &modal);
    auto close = error->button(QMessageBox::Close);
    QVERIFY(close && close->isVisible() && close->isEnabled());
    QCOMPARE(error->escapeButton(), close);
    auto copy = error->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy);
    QVERIFY(error->findChild<QPushButton *>("ShowOperationErrorOutput"));
    QTest::mouseClick(copy, Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(error && error->isVisible());
    QVERIFY(QApplication::clipboard()->text().contains(error->detailedText()));
    QTRY_COMPARE(QApplication::activeModalWidget(), error.data());
    if (operation == "merge") QVERIFY(error->findChild<QPushButton *>("StashBeforeMerge"));
    if (operation == "fetch") QVERIFY(error->findChild<QPushButton *>("ConfigureFetchRemotes"));
    if (operation == "push") QVERIFY(error->findChild<QPushButton *>("ConfigurePushRemotes"));
    if (method == 0) QTest::mouseClick(close, Qt::LeftButton);
    else if (method == 1) QTest::keyClick(error, Qt::Key_Escape);
    else QVERIFY(error->close());
    QTRY_VERIFY(error.isNull());
    QVERIFY(modal.isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), &modal);
    QCOMPARE(git(path, {"rev-parse", "HEAD"}), originalHead);
    QCOMPARE(git(path, {"status", "--porcelain"}), originalStatus);
    QFile working(file); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("uncommitted\n"));
    modal.reject();
  }
  void repositoryErrorCanCloseAboveMergeDialog_data() {
    QTest::addColumn<bool>("history");
    QTest::addColumn<int>("method");
    for (bool history : {false, true})
      for (int method = 0; method != 3; ++method) {
        const auto name = QString("%1-%2").arg(history ? "History" : "Main")
            .arg(QStringList{"Close", "Escape", "window-close"}.at(method));
        QTest::newRow(qPrintable(name)) << history << method;
      }
  }
  void repositoryErrorCanCloseAboveMergeDialog() {
    QFETCH(bool, history);
    QFETCH(int, method);
    Fixture f;
    auto view = f.window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    QPointer<MergeDialog> merge = new MergeDialog(RepoView::Merge, f.repo, view);
    merge->open();
    QTRY_COMPARE(QApplication::activeModalWidget(), merge.data());
    view->operationError(view->addLogEntry("target into current", "Merge"),
        "merge", "1 uncommitted change would be overwritten by merge", "current");
    QTRY_VERIFY(f.dialog() && f.dialog()->isVisible());
    QPointer<QMessageBox> error = f.dialog();
    QTRY_COMPARE(QApplication::activeModalWidget(), error.data());
    QCOMPARE(error->parentWidget(), merge.data());
    auto close = error->button(QMessageBox::Close);
    QVERIFY(close);
    QCOMPARE(error->escapeButton(), close);
    if (method == 0) QTest::mouseClick(close, Qt::LeftButton);
    else if (method == 1) QTest::keyClick(error, Qt::Key_Escape);
    else QVERIFY(error->close());
    QTRY_VERIFY(error.isNull());
    QVERIFY(merge && merge->isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), merge.data());
    merge->reject();
    QTRY_VERIFY(merge.isNull());
  }
  void nativeDetailsAndCloseRespondToMouseClicksWithQueuedErrors() {
    QWidget owner;
    owner.show();
    MainWindow::showOperationError(&owner, "Save Index", "first failure", "fixture repository");
    MainWindow::showOperationError(&owner, "Save Index", "first failure", "fixture repository");
    MainWindow::showOperationError(&owner, "Save Index", "second failure", "fixture repository");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    QPointer<QMessageBox> error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    QTRY_VERIFY(error->detailedText().contains("second failure"));
    QCOMPARE(owner.findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
    auto details = error->findChild<QTextEdit *>();
    QVERIFY(details);
    QVERIFY(!details->isVisible());
    QPushButton *toggle = nullptr;
    for (auto button : error->findChildren<QPushButton *>())
      if (button->text().contains("Details")) toggle = button;
    QVERIFY(toggle);
    QTest::mouseClick(toggle, Qt::LeftButton);
    QTRY_VERIFY(details->isVisible());
    QVERIFY(details->toPlainText().contains("second failure"));
    QVERIFY(details->toPlainText().contains("Repeated 2 time(s)."));
    MainWindow::showOperationError(&owner, "Save Index", "third failure", "fixture repository");
    QTRY_VERIFY(details->toPlainText().contains("third failure"));
    QVERIFY(details->isVisible());
    QTest::mouseClick(toggle, Qt::LeftButton);
    QTRY_VERIFY(!details->isVisible());
    auto close = error->button(QMessageBox::Close);
    QVERIFY(close);
    QTest::mouseClick(close, Qt::LeftButton);
    QTRY_VERIFY(error.isNull());
    QVERIFY(!owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
  }
  void errorInsideModalOperationRemainsInteractive() {
    QWidget owner;
    owner.show();
    QDialog operation(&owner);
    operation.setModal(true);
    operation.show();
    QTRY_COMPARE(QApplication::activeModalWidget(), &operation);
    MainWindow::showOperationError(&owner, "Commit", "commit failed", "fixture repository");
    QTRY_VERIFY(operation.findChild<QMessageBox *>("GitOperationErrorDialog"));
    QPointer<QMessageBox> error = operation.findChild<QMessageBox *>("GitOperationErrorDialog");
    QTRY_COMPARE(QApplication::activeModalWidget(), error.data());
    MainWindow::showOperationError(&owner, "Commit", "second failure", "fixture repository");
    QTRY_VERIFY(error->detailedText().contains("second failure"));
    QCOMPARE(owner.findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
    auto details = error->findChild<QTextEdit *>();
    QVERIFY(details);
    QPushButton *toggle = nullptr;
    for (auto button : error->findChildren<QPushButton *>())
      if (button->text().contains("Details")) toggle = button;
    QVERIFY(toggle);
    QTest::mouseClick(toggle, Qt::LeftButton);
    QTRY_VERIFY(details->isVisible());
    QTest::mouseClick(error->button(QMessageBox::Close), Qt::LeftButton);
    QTRY_VERIFY(error.isNull());
    QVERIFY(operation.isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), &operation);
  }
  void standaloneFailureUsesCommonSinkWithoutEmptyOutputAction() {
    QWidget owner;
    MainWindow::showOperationError(&owner, "Save Index", "native lock failure", "fixture repository");
    QTRY_VERIFY(owner.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = owner.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->property("commonOperationError").toBool());
    QCOMPARE(error->informativeText(), QString("native lock failure"));
    QVERIFY(error->detailedText().contains("fixture repository"));
    QVERIFY(error->findChild<QPushButton *>("CopyOperationError"));
    QVERIFY(!error->findChild<QPushButton *>("ShowOperationErrorOutput"));
    MainWindow::showOperationError(&owner, "Save Index", "second native failure");
    QTRY_VERIFY(error->detailedText().contains("second native failure"));
    QCOMPARE(owner.findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
  }
  void directLogErrorShowsReasonContextAndOutput() {
    Fixture f;
    auto view = f.window->currentView();
    view->setLogVisible(false);
    auto operation = view->addLogEntry("Selected files", "Stage");
    auto error = operation->addEntry(LogEntry::Error, "native failure: literal <file>.txt");
    error->addEntry(LogEntry::File, "conflicting <file>.txt")->setStatus('!');
    QTRY_VERIFY(f.dialog() && f.dialog()->isVisible());
    QCOMPARE(f.dialog()->informativeText(), QString("native failure: literal <file>.txt"));
    QVERIFY(f.dialog()->detailedText().contains(f.repo->workdir().absolutePath()));
    QVERIFY(f.dialog()->detailedText().contains("Operation: Stage"));
    QVERIFY(f.dialog()->detailedText().contains("conflicting <file>.txt"));
    auto copy = f.dialog()->findChild<QPushButton *>("CopyOperationError");
    QVERIFY(copy); copy->click();
    QVERIFY(QApplication::clipboard()->text().contains("native failure: literal <file>.txt"));
    auto output = f.dialog()->findChild<QPushButton *>("ShowOperationErrorOutput");
    QVERIFY(output); output->click();
    QTRY_VERIFY(view->isLogVisible());
  }
  void aggregatesEveryErrorAndCountsRepeats() {
    Fixture f;
    auto operation = f.window->currentView()->addLogEntry("Selected files", "Discard");
    operation->addEntry(LogEntry::Error, "first failure");
    operation->addEntry(LogEntry::Error, "first failure");
    operation->addEntry(LogEntry::Error, "second failure");
    QTRY_VERIFY(f.dialog() && f.dialog()->detailedText().contains("second failure"));
    QCOMPARE(f.window->findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
    QVERIFY(f.dialog()->detailedText().contains("Repeated 2 time(s)."));
    QCOMPARE(f.dialog()->detailedText().count("first failure"), 1);
    f.dialog()->accept();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    operation->addEntry(LogEntry::Error, "first failure");
    QTRY_VERIFY(f.dialog() && f.dialog()->isVisible());
    QVERIFY(f.dialog()->informativeText().contains("first failure"));
  }
  void attachingCompletedWorkerLogPresentsItsNestedError() {
    Fixture f;
    auto completed = new LogEntry;
    completed->addEntry("background", "Fetch")->addEntry(LogEntry::Error, "completed worker failure");
    auto operation = f.window->currentView()->addLogEntry("All remotes", "Fetch");
    operation->addEntries({completed});
    QTRY_VERIFY(f.dialog() && f.dialog()->isVisible());
    QVERIFY(f.dialog()->detailedText().contains("completed worker failure"));
  }
  void warningsProgressCancellationAndClaimedRecoveryHaveNoGenericDialog() {
    Fixture f;
    auto operation = f.window->currentView()->addLogEntry("Fetch", "Fetch");
    operation->addEntry(LogEntry::Warning, "warning");
    operation->addEntry(LogEntry::Entry, "Fetch canceled.");
    auto recovery = operation->addEntry(LogEntry::Error, "recovery already presented");
    recovery->setErrorDialogHandled();
    auto owned = f.window->currentView()->addLogEntry("Push", "Push");
    owned->setErrorDialogHandled();
    owned->addEntry(LogEntry::Error, "push recovery already presented");
    QCoreApplication::processEvents();
    QVERIFY(!f.dialog());
  }
  void clearingLogDoesNotLoseQueuedError() {
    Fixture f;
    auto operation = f.window->currentView()->addLogEntry("Selected files", "Stage");
    operation->addEntry(LogEntry::Error, "failure before Output was cleared");
    // An isolated observed log models destruction during a queued completion.
    auto root = new LogEntry;
    f.window->observeOperationLog(root, f.repo, nullptr);
    root->addEntry("background", "Fetch")->addEntry(LogEntry::Error, "detached failure");
    delete root;
    QTRY_VERIFY(f.dialog() && f.dialog()->detailedText().contains("detached failure"));
    QVERIFY(f.dialog()->detailedText().contains("failure before Output was cleared"));
  }
  void workerErrorIsPresentedOnUiThreadAfterWorkerLogIsDestroyed() {
    Fixture f;
    auto root = new LogEntry;
    f.window->observeOperationLog(root, f.repo, nullptr);
    std::unique_ptr<QThread> worker(QThread::create([root] {
      root->addEntry("background", "Fetch")->addEntry(LogEntry::Error, "worker transport failure");
      delete root;
    }));
    root->moveToThread(worker.get());
    worker->start();
    QVERIFY(worker->wait(5000));
    QTRY_VERIFY(f.dialog() && f.dialog()->isVisible());
    QCOMPARE(f.dialog()->thread(), qApp->thread());
    QVERIFY(f.dialog()->detailedText().contains("worker transport failure"));
  }
  void cloneFailureUsesCommonDialogWithoutMainWindow() {
    QTemporaryDir destination;
    auto wizard = std::make_unique<CloneDialog>(CloneDialog::Clone);
    wizard->show();
    wizard->setField("url", QDir(destination.path()).filePath("missing.git"));
    wizard->next();
    wizard->setField("path", destination.path());
    wizard->setField("name", "clone-result");
    wizard->next();
    QTRY_VERIFY_WITH_TIMEOUT(wizard->findChild<QMessageBox *>("GitOperationErrorDialog"), 10000);
    auto error = wizard->findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->property("commonOperationError").toBool());
    QVERIFY(error->isVisible());
    QVERIFY(error->detailedText().contains(QDir(destination.path()).filePath("clone-result")));
    QVERIFY(!error->informativeText().isEmpty());
    QVERIFY(error->findChild<QPushButton *>("CopyOperationError"));
    QVERIFY(error->findChild<QPushButton *>("ShowOperationErrorOutput"));
  }
  void initializationFailureUsesCommonDialogAndPreservesExistingFile() {
    QTemporaryDir destination;
    const auto path = QDir(destination.path()).filePath("existing-file");
    QFile existing(path); QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("preserved bytes"), qint64(15)); existing.close();
    auto wizard = std::make_unique<CloneDialog>(CloneDialog::Init);
    wizard->show();
    wizard->setField("path", destination.path());
    wizard->setField("name", "existing-file");
    wizard->accept();
    QTRY_VERIFY(wizard->findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto error = wizard->findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(error->property("commonOperationError").toBool());
    QVERIFY(error->informativeText().contains("initialize"));
    QVERIFY(error->detailedText().contains(path));
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("preserved bytes"));
  }
  void successfulInitializationDoesNotReportError() {
    QTemporaryDir destination;
    auto wizard = std::make_unique<CloneDialog>(CloneDialog::Init);
    wizard->setAttribute(Qt::WA_DeleteOnClose, false);
    wizard->show();
    wizard->setField("path", destination.path());
    wizard->setField("name", "new-repository");
    wizard->accept();
    QCOMPARE(wizard->result(), int(QDialog::Accepted));
    QCoreApplication::processEvents();
    QVERIFY(!wizard->findChild<QMessageBox *>("GitOperationErrorDialog"));
    QVERIFY(git::Repository::open(QDir(destination.path()).filePath("new-repository")).isValid());
  }
};

TEST_MAIN(TestLogErrorDialogs)
#include "LogErrorDialogs.moc"
