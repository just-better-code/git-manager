// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Branch.h"
#include "git/Commit.h"
#include "git/Config.h"
#include "git/Signature.h"
#include "git/Tree.h"
#include "git/CommitScope.h"
#include "log/LogEntry.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/CommitEditor.h"
#include "ui/ToolBar.h"
#include "ui/DoubleTreeWidget.h"
#include "ui/TreeView.h"
#include <QCheckBox>
#include <QDialog>
#include <QFile>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTextEdit>
#include <QToolButton>
#include <QLineEdit>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <functional>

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
  void open(bool dirty = true, bool openComposer = true) {
    window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window failed to open");
    Test::refresh(view(), dirty);
    if (auto files = view()->findChild<DoubleTreeWidget *>())
      for (auto tree : files->findChildren<TreeView *>()) tree->clearSelection();
    if (openComposer) view()->commit();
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
  void toolbarCommitStagesAndShowsOnlySelectedFiles_data() {
    QTest::addColumn<int>("perspective");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
  void toolbarCommitStagesAndShowsOnlySelectedFiles() {
    QFETCH(int, perspective);
    Fixture f;
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "unrelated working\n");
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    f.dialog()->reject();
    f.view()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    auto files = f.view()->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto working = files->findChild<TreeView *>("Unstaged"); QVERIFY(working);
    QModelIndex selected;
    std::function<void(const QModelIndex &)> find = [&](const QModelIndex &parent) {
      for (int row = 0; row < working->model()->rowCount(parent); ++row) {
        const auto index = working->model()->index(row, 0, parent);
        if (index.data(Qt::EditRole).toString() == "file.txt") selected = index;
        find(index);
      }
    };
    find({}); QVERIFY(selected.isValid());
    for (auto tree : files->findChildren<TreeView *>()) tree->clearSelection();
    working->setCurrentIndex(selected);
    working->selectionModel()->select(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(files->selectedFiles(), QStringList{"file.txt"});
    auto toolbar = f.window->toolBar(); toolbar->applyCommands({"commit"}, false);
    QVERIFY(!toolbar->actions().isEmpty());
    auto action = toolbar->actions().first();
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    f.window->activateWindow(); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    auto commitFiles = f.dialog()->findChild<TreeView *>("CommitFiles"); QVERIFY(commitFiles);
    QTRY_COMPARE(commitFiles->model()->rowCount(), 1);
    const auto row = commitFiles->model()->index(0, 0);
    QCOMPARE(row.data(Qt::EditRole).toString(), QString("file.txt"));
    QCOMPARE(row.data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("working"));
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    auto filesTemplate = f.dialog()->findChild<QAction *>("CommitTemplateExample8");
    QVERIFY(filesTemplate); filesTemplate->trigger();
    QVERIFY(f.message()->toPlainText().contains("file.txt"));
    QVERIFY(!f.message()->toPlainText().contains("other.txt"));
    f.message()->setPlainText("Selected from toolbar");
    f.dialog()->reject();
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("working"));
    // Staging moves this row out of Unstaged. The second command must again
    // have an explicit selection; an empty selection intentionally uses index.
    working = files->findChild<TreeView *>("Staged"); QVERIFY(working);
    selected = {}; find({}); QVERIFY(selected.isValid());
    for (auto tree : files->findChildren<TreeView *>()) tree->clearSelection();
    working->setCurrentIndex(selected);
    working->selectionModel()->select(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(files->selectedFiles(), QStringList{"file.txt"});
    f.window->activateWindow(); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    QTRY_COMPARE(commitFiles->model()->rowCount(), 1);
    QCOMPARE(f.message()->toPlainText(), QString("Selected from toolbar"));
    QTRY_VERIFY(f.submit()->isEnabled()); f.submit()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto commit = f.repo->head().target();
    QCOMPARE(commit.blob("file.txt").content(), QByteArray("working\n"));
    QVERIFY(!commit.blob("other.txt").isValid());
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    QFile other(f.repo->workdir().filePath("other.txt")); QVERIFY(other.open(QIODevice::ReadOnly));
    QCOMPARE(other.readAll(), QByteArray("unrelated working\n"));
  }
  void selectedInitialCommit() {
    Test::ScratchRepository repo;
    runGit(repo->workdir().path(), {"config", "user.name", "Initial Author"});
    runGit(repo->workdir().path(), {"config", "user.email", "initial@example.test"});
    write(repo->workdir().filePath("first.txt"), "first\n");
    write(repo->workdir().filePath("other.txt"), "other\n");
    runGit(repo->workdir().path(), {"add", "other.txt"});
    QVERIFY(git::CommitScope::stageSelected(repo, {"first.txt"}).isEmpty());
    const auto review = git::CommitScope::review(repo, {"first.txt"});
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto error = git::CommitScope::commit(review, "First selected commit", repo->defaultSignature(), repo->defaultSignature());
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(repo->head().target().parents().size(), 0);
    QCOMPARE(repo->head().target().blob("first.txt").content(), QByteArray("first\n"));
    QVERIFY(!repo->head().target().blob("other.txt").isValid());
    QCOMPARE(runGit(repo->workdir().path(), {"show", ":other.txt"}), QByteArray("other"));
  }
  void selectedCommitPreservesUnrelatedIndexAndWorking() {
    Fixture f;
    const auto old = f.repo->head().target();
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "unrelated working\n");
    QVERIFY2(git::CommitScope::stageSelected(f.repo, {"file.txt"}).isEmpty(), "stage selected");
    const auto review = git::CommitScope::review(f.repo, {"file.txt"});
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    QVERIFY(review.diff.contains("working"));
    QVERIFY(!review.diff.contains("other.txt"));
    write(f.repo->workdir().filePath("file.txt"), "later working draft\n");
    const auto error = git::CommitScope::commit(review, "Selected only", f.repo->defaultSignature(), f.repo->defaultSignature());
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto committed = f.repo->head().target();
    QVERIFY(committed.id() != old.id());
    QCOMPARE(committed.blob("file.txt").content(), QByteArray("working\n"));
    QVERIFY(!committed.blob("other.txt").isValid());
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    QCOMPARE(runGit(f.path(), {"diff", "--name-only", "--cached"}), QByteArray("other.txt"));
    QFile working(f.repo->workdir().filePath("file.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("later working draft\n"));
    QFile other(f.repo->workdir().filePath("other.txt")); QVERIFY(other.open(QIODevice::ReadOnly));
    QCOMPARE(other.readAll(), QByteArray("unrelated working\n"));
    QFile index(review.indexPath); QVERIFY(index.open(QIODevice::ReadOnly));
    QCOMPARE(index.readAll(), review.indexBytes);
  }
  void selectedCommitRejectsStaleReviewAndLocks() {
    Fixture f;
    const auto review = git::CommitScope::review(f.repo, {"file.txt"});
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto before = f.repo->head().target().id();
    write(f.repo->workdir().filePath("new.txt"), "other staging\n");
    runGit(f.path(), {"add", "new.txt"});
    QVERIFY(!git::CommitScope::commit(review, "Must refuse", f.repo->defaultSignature(), f.repo->defaultSignature()).isEmpty());
    QCOMPARE(f.repo->head().target().id(), before);
    const auto current = git::CommitScope::review(f.repo, {"file.txt"});
    write(current.indexPath + ".lock", "other operation\n");
    QVERIFY(!git::CommitScope::commit(current, "Must refuse", f.repo->defaultSignature(), f.repo->defaultSignature()).isEmpty());
    QVERIFY(QFile::remove(current.indexPath + ".lock"));
    write(f.repo->dir().filePath("refs/heads/main.lock"), "other operation\n");
    QVERIFY(!git::CommitScope::commit(current, "Must refuse", f.repo->defaultSignature(), f.repo->defaultSignature()).isEmpty());
    QVERIFY(QFile::remove(f.repo->dir().filePath("refs/heads/main.lock")));
    QCOMPARE(f.repo->head().target().id(), before);
    QCOMPARE(runGit(f.path(), {"show", ":new.txt"}), QByteArray("other staging"));
  }
  void selectedAmendPreservesRawParentsAndAuthor() {
    Fixture f(true, true);
    const auto original = f.repo->head().target();
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    const auto review = git::CommitScope::review(f.repo, {"file.txt"}, true);
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto error = git::CommitScope::commit(review, "Selected amend", original.author(), f.repo->defaultSignature(), true);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const auto changed = f.repo->head().target();
    QCOMPARE(changed.parents().size(), original.parents().size());
    for (int i = 0; i < original.parents().size(); ++i) QCOMPARE(changed.parents()[i].id(), original.parents()[i].id());
    QCOMPARE(changed.author().date(), original.author().date());
    QCOMPARE(changed.author().name(), original.author().name());
    QCOMPARE(changed.blob("file.txt").content(), QByteArray("staged\n"));
    QVERIFY(!changed.blob("other.txt").isValid());
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
  }
  void generatedMessageUsesReviewedIndexAndRequiresApply() {
    Fixture f;
    f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    f.message()->setPlainText("Existing draft");
    // Use an explicit index scope so the fixture also covers a partial file.
    auto editor = f.dialog()->findChild<CommitEditor *>(); QVERIFY(editor);
    QVERIFY(editor->beginSelectedCommit({}));
    QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
    editor->findChild<QPushButton *>("GenerateCommitMessage")->click();
    auto generateDialog = editor->findChild<QDialog *>("GenerateMessageDialog"); QVERIFY(generateDialog);
    generateDialog->findChild<QLineEdit *>("CommitLlmEndpoint")->setText(QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort()));
    generateDialog->findChild<QLineEdit *>("CommitLlmModel")->setText("local-test-model");
    generateDialog->findChild<QLineEdit *>("CommitLlmKeyEnvironment")->clear();
    generateDialog->findChild<QPushButton *>("SendCommitLlmRequest")->click();
    QTRY_VERIFY(server.hasPendingConnections());
    auto socket = server.nextPendingConnection(); QVERIFY(socket);
    QByteArray request;
    QTRY_VERIFY((request += socket->readAll()).contains("\r\n\r\n"));
    const auto headerEnd = request.indexOf("\r\n\r\n") + 4;
    int length = 0;
    for (const auto &line : request.left(headerEnd).split('\n'))
      if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toInt();
    QTRY_VERIFY((request += socket->readAll()).size() >= headerEnd + length);
    const auto object = QJsonDocument::fromJson(request.mid(headerEnd)).object();
    QCOMPARE(object.value("model").toString(), QString("local-test-model"));
    const auto sent = object.value("messages").toArray().last().toObject().value("content").toString();
    QVERIFY(sent.contains("+staged")); QVERIFY(!sent.contains("+working"));
    const QByteArray response = R"({"choices":[{"message":{"content":"Generated subject"},"finish_reason":"stop"}]})";
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response);
    socket->disconnectFromHost();
    auto apply = generateDialog->findChild<QPushButton *>("UseGeneratedCommitMessage");
    QTRY_VERIFY(apply->isEnabled());
    QCOMPARE(f.message()->toPlainText(), QString("Existing draft"));
    apply->click();
    QCOMPARE(f.message()->toPlainText(), QString("Generated subject"));
    f.message()->undo();
    QCOMPARE(f.message()->toPlainText(), QString("Existing draft"));
  }
  void generatedMessageRejectsChangedDraftAndCancels_data() {
    QTest::addColumn<int>("change");
    QTest::newRow("draft") << 0;
    QTest::newRow("staging") << 1;
    QTest::newRow("http-error") << 2;
  }
  void generatedMessageRejectsChangedDraftAndCancels() {
    QFETCH(int, change);
    Fixture f; f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    auto editor = f.dialog()->findChild<CommitEditor *>(); QVERIFY(editor);
    QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
    f.repo->appConfig().setValue("commit.llm.endpoint", QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort()));
    f.repo->appConfig().setValue("commit.llm.model", QString("test"));
    f.repo->appConfig().setValue("commit.llm.keyEnvironment", QString());
    f.message()->setPlainText("Before request");
    editor->findChild<QPushButton *>("GenerateCommitMessage")->click();
    auto dialog = editor->findChild<QDialog *>("GenerateMessageDialog"); QVERIFY(dialog);
    dialog->findChild<QPushButton *>("SendCommitLlmRequest")->click();
    QTRY_VERIFY(server.hasPendingConnections());
    auto socket = server.nextPendingConnection(); QVERIFY(socket);
    if (change == 0) f.message()->setPlainText("Newer draft");
    if (change == 1) runGit(f.path(), {"add", "file.txt"});
    const auto expectedDraft = f.message()->toPlainText();
    const QByteArray response = R"({"choices":[{"message":{"content":"Late message"},"finish_reason":"stop"}]})";
    socket->write(QByteArray(change == 2 ? "HTTP/1.1 401 Unauthorized" : "HTTP/1.1 200 OK") + "\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response);
    socket->disconnectFromHost();
    QTRY_VERIFY(dialog->findChild<QLabel *>("CommitLlmStatus")->text().contains(change == 2 ? "Generation failed" : "not applied"));
    if (change == 2) {
      QTRY_VERIFY(dialog->findChild<QMessageBox *>("GitOperationErrorDialog"));
      const auto error = dialog->findChild<QMessageBox *>("GitOperationErrorDialog");
      QVERIFY(error->text().contains("Generate Commit Message"));
      QVERIFY(error->informativeText().contains("401"));
      error->accept();
    } else QVERIFY(!dialog->findChild<QMessageBox *>("GitOperationErrorDialog"));
    QVERIFY(!dialog->findChild<QPushButton *>("UseGeneratedCommitMessage")->isEnabled());
    QCOMPARE(f.message()->toPlainText(), expectedDraft);
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const auto index = runGit(f.path(), {"write-tree"});
    editor->findChild<QPushButton *>("GenerateCommitMessage")->click();
    dialog = editor->findChild<QDialog *>("GenerateMessageDialog"); QVERIFY(dialog);
    dialog->findChild<QPushButton *>("SendCommitLlmRequest")->click();
    QTRY_VERIFY(server.hasPendingConnections());
    auto pending = server.nextPendingConnection(); QVERIFY(pending);
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(f.message()->toPlainText(), expectedDraft);
    QCOMPARE(runGit(f.path(), {"write-tree"}), index);
    QVERIFY(f.dialog()->isVisible());
  }
  void pendingGenerationSurvivesWindowDestruction() {
    Fixture f; f.open();
    QTRY_VERIFY(f.dialog()->isVisible() && !f.view()->isLoading());
    const auto originalHead = runGit(f.path(), {"rev-parse", "HEAD"});
    const auto originalIndex = runGit(f.path(), {"write-tree"});
    auto editor = f.dialog()->findChild<CommitEditor *>(); QVERIFY(editor);
    QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
    f.repo->appConfig().setValue("commit.llm.endpoint", QString("http://127.0.0.1:%1/v1/chat/completions").arg(server.serverPort()));
    f.repo->appConfig().setValue("commit.llm.model", QString("test"));
    f.repo->appConfig().setValue("commit.llm.keyEnvironment", QString());
    f.message()->setPlainText("Draft before closing");
    editor->findChild<QPushButton *>("GenerateCommitMessage")->click();
    auto dialog = editor->findChild<QDialog *>("GenerateMessageDialog"); QVERIFY(dialog);
    dialog->findChild<QPushButton *>("SendCommitLlmRequest")->click();
    QTRY_VERIFY(server.hasPendingConnections());
    auto socket = server.nextPendingConnection(); QVERIFY(socket);
    // Keep the HTTP request pending while QObject child teardown aborts it.
    f.window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!f.window);
    QTRY_COMPARE(socket->state(), QAbstractSocket::UnconnectedState);
    QCOMPARE(runGit(f.path(), {"rev-parse", "HEAD"}), originalHead);
    QCOMPARE(runGit(f.path(), {"write-tree"}), originalIndex);
  }
  void standaloneAmendUsesCommitDialog_data() {
    QTest::addColumn<int>("perspective");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
  void standaloneAmendUsesCommitDialog() {
    QFETCH(int, perspective);
    Fixture f;
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "unrelated working\n");
    const auto before = f.repo->head().target();
    f.open(true, false);
    f.view()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    auto files = f.view()->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto unstaged = files->findChild<TreeView *>("Unstaged"); QVERIFY(unstaged);
    QTRY_VERIFY(unstaged->model()->rowCount() > 0);
    QModelIndex selected;
    std::function<void(const QModelIndex &)> find = [&](const QModelIndex &parent) {
      for (int row = 0; row < unstaged->model()->rowCount(parent); ++row) {
        const auto index = unstaged->model()->index(row, 0, parent);
        if (index.data(Qt::EditRole).toString() == "file.txt") selected = index;
        find(index);
      }
    };
    find({}); QVERIFY(selected.isValid());
    unstaged->setCurrentIndex(selected);
    unstaged->selectionModel()->select(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(files->selectedFiles(), QStringList{"file.txt"});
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
    auto commitFiles = f.dialog()->findChild<TreeView *>("CommitFiles"); QVERIFY(commitFiles);
    QTRY_COMPARE(commitFiles->model()->rowCount(), 1);
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("working"));
    QVERIFY(f.submit()->isEnabled());
    QTest::mouseClick(f.submit(), Qt::LeftButton);
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto after = f.repo->head().target();
    QVERIFY(after.id() != before.id());
    QCOMPARE(after.message(), before.message());
    QCOMPARE(after.parents().size(), before.parents().size());
    for (int i = 0; i < before.parents().size(); ++i)
      QCOMPARE(after.parents()[i].id(), before.parents()[i].id());
    QCOMPARE(after.author().name(), before.author().name());
    QCOMPARE(after.author().email(), before.author().email());
    QCOMPARE(after.author().date(), before.author().date());
    QCOMPARE(after.blob("file.txt").content(), QByteArray("working\n"));
    QVERIFY(!after.blob("other.txt").isValid());
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    QFile working(f.repo->workdir().filePath("file.txt"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("working\n"));
    QFile other(f.repo->workdir().filePath("other.txt")); QVERIFY(other.open(QIODevice::ReadOnly));
    QCOMPARE(other.readAll(), QByteArray("unrelated working\n"));
  }
  void freshStandaloneAmendSubmits_data() {
    QTest::addColumn<int>("perspective");
    QTest::addColumn<int>("content");
    for (int perspective : {int(RepoView::WorkingTreeLayout), int(RepoView::HistoryLayout)}) {
      for (int content = 0; content < 3; ++content)
        QTest::newRow(qPrintable(QString("%1-%2").arg(perspective).arg(content)))
            << perspective << content;
    }
  }
  void freshStandaloneAmendSubmits() {
    QFETCH(int, perspective);
    QFETCH(int, content);
    Fixture f(content == 2);
    if (content != 0) {
      write(f.repo->workdir().filePath("other.txt"), "untracked bytes\n");
      if (content == 1) write(f.repo->workdir().filePath("file.txt"), "working only\n");
    }
    const auto before = f.repo->head().target();
    const auto index = runGit(f.path(), {"write-tree"});
    f.open(content != 0, false);
    f.view()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    QVERIFY(!f.dialog()->isVisible());
    auto toolbar = f.window->toolBar();
    toolbar->applyCommands({"amend"}, false);
    auto action = f.window->findChild<QAction *>("command.amend"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    f.window->activateWindow();
    QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    QVERIFY(f.amend()->isChecked());
    QCOMPARE(f.message()->toPlainText(), before.message());
    f.message()->setPlainText("Fresh standalone amend");
    QTRY_VERIFY(f.submit()->isEnabled());
    QTest::mouseClick(f.submit(), Qt::LeftButton);
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto after = f.repo->head().target();
    QVERIFY(after.id() != before.id());
    QCOMPARE(after.message(), QString("Fresh standalone amend"));
    QCOMPARE(after.parents().size(), before.parents().size());
    QCOMPARE(after.author().name(), before.author().name());
    QCOMPARE(after.author().email(), before.author().email());
    QCOMPARE(after.author().date(), before.author().date());
    QCOMPARE(runGit(f.path(), {"write-tree"}), index);
    QCOMPARE(runGit(f.path(), {"rev-parse", "HEAD^{tree}"}), index);
    QFile working(f.repo->workdir().filePath("file.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), content == 2 ? QByteArray("working\n") :
        content == 1 ? QByteArray("working only\n") : QByteArray("base\n"));
    if (content != 0) {
      QFile other(f.repo->workdir().filePath("other.txt")); QVERIFY(other.open(QIODevice::ReadOnly));
      QCOMPARE(other.readAll(), QByteArray("untracked bytes\n"));
    }
  }
  void standaloneAmendCommitsDialogStaging_data() {
    QTest::addColumn<bool>("stageFinal");
    QTest::newRow("stage") << true;
    QTest::newRow("unstage") << false;
  }
  void standaloneAmendCommitsDialogStaging() {
    QFETCH(bool, stageFinal);
    Fixture f(false);
    write(f.repo->workdir().filePath("file.txt"), "dialog staged bytes\n");
    write(f.repo->workdir().filePath("other.txt"), "other staged bytes\n");
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "other working bytes\n");
    write(f.repo->workdir().filePath("untracked.txt"), "untouched\n");
    f.repo->index().read();
    const auto before = f.repo->head().target();
    f.open(true, false);
    auto toolbar = f.window->toolBar();
    toolbar->applyCommands({"amend"}, false);
    auto action = f.window->findChild<QAction *>("command.amend"); QVERIFY(action);
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible() && button->isEnabled());
    f.window->activateWindow(); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    QVERIFY(f.amend()->isChecked());
    QCOMPARE(f.message()->toPlainText(), before.message());
    auto files = f.dialog()->findChild<TreeView *>("CommitFiles"); QVERIFY(files);
    auto row = [&] {
      for (int i = 0; i < files->model()->rowCount(); ++i) {
        const auto candidate = files->model()->index(i, 0);
        if (candidate.data(Qt::EditRole).toString() == "file.txt") return candidate;
      }
      return QModelIndex();
    };
    QTRY_VERIFY(row().isValid());
    QCOMPARE(row().data(Qt::CheckStateRole).toInt(), int(Qt::Unchecked));
    QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier,
                      files->checkRect(row()).center());
    QTRY_COMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("dialog staged bytes"));
    if (!stageFinal) {
      QTRY_COMPARE(row().data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
      QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier,
                        files->checkRect(row()).center());
      QTRY_COMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("base"));
    }
    const auto index = runGit(f.path(), {"write-tree"});
    QTRY_VERIFY(f.submit()->isEnabled());
    QTest::mouseClick(f.submit(), Qt::LeftButton);
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto after = f.repo->head().target();
    QVERIFY(after.id() != before.id());
    QCOMPARE(after.message(), before.message());
    QCOMPARE(runGit(f.path(), {"rev-parse", "HEAD^{tree}"}), index);
    QCOMPARE(runGit(f.path(), {"write-tree"}), index);
    QCOMPARE(after.blob("file.txt").content(), stageFinal ? QByteArray("dialog staged bytes\n") : QByteArray("base\n"));
    QCOMPARE(after.blob("other.txt").content(), QByteArray("other staged bytes\n"));
    for (const auto &entry : {qMakePair(QString("file.txt"), QByteArray("dialog staged bytes\n")),
                             qMakePair(QString("other.txt"), QByteArray("other working bytes\n")),
                             qMakePair(QString("untracked.txt"), QByteArray("untouched\n"))}) {
      QFile file(f.repo->workdir().filePath(entry.first)); QVERIFY(file.open(QIODevice::ReadOnly));
      QCOMPARE(file.readAll(), entry.second);
    }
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
    QVERIFY(!f.view()->isLogVisible());
    QVERIFY(f.view()->findChild<QMessageBox *>("PushErrorDialog"));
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
