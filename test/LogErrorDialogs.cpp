// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "dialogs/CloneDialog.h"
#include "dialogs/MergeDialog.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QClipboard>
#include <QFile>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>
#include <QTextEdit>
#include <memory>

class TestLogErrorDialogs : public QObject {
  Q_OBJECT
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
