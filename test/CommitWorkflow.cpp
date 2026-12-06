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
#include <QSplitter>
#include <QScrollBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QInputDialog>
#include <QApplication>
#include <QTimer>
#include <QComboBox>
#include <QTreeWidget>
#include <QPlainTextEdit>
#include <git2/errors.h>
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
  void hook(const QString &name, const QByteArray &body) {
    const auto directory = repo->dir().filePath("test-hooks");
    if (!QDir().mkpath(directory)) qFatal("Fixture hook directory failed");
    const auto path = QDir(directory).filePath(name);
    write(path, "#!/bin/sh\n" + body + '\n');
    if (!QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
      qFatal("Fixture hook permissions failed");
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
  void slowHooksKeepGuiResponsiveAndCommitOnce_data() {
    QTest::addColumn<int>("mode");
    QTest::newRow("ordinary") << 0;
    QTest::newRow("selected") << 1;
    QTest::newRow("amend") << 2;
  }
  void slowHooksKeepGuiResponsiveAndCommitOnce() {
    QFETCH(int, mode);
    Fixture f;
    f.hook("pre-commit", "printf running > hook-running.txt\nsleep 1");
    f.open(true, mode != 1);
    if (mode == 1) {
      auto tree = f.view()->findChild<DoubleTreeWidget *>()->findChild<TreeView *>("Staged"); QVERIFY(tree);
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          QString("file.txt"), 1, Qt::MatchExactly | Qt::MatchRecursive);
      QVERIFY(!matches.isEmpty());
      tree->selectionModel()->setCurrentIndex(matches.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      f.view()->commit();
    }
    if (mode == 2) f.amend()->setChecked(true);
    f.message()->setPlainText("Slow hook reviewed draft");
    int heartbeat = 0;
    QTimer timer; timer.setInterval(20);
    connect(&timer, &QTimer::timeout, this, [&] { ++heartbeat; }); timer.start();
    QSignalSpy committed(f.view(), &RepoView::commitCreated);
    QTRY_VERIFY(f.submit()->isEnabled()); f.submit()->click();
    QTRY_VERIFY(f.view()->isCommitJobRunning());
    QTRY_VERIFY(QFileInfo::exists(f.repo->workdir().filePath("hook-running.txt")));
    const auto before = heartbeat;
    QTest::qWait(120);
    QVERIFY(heartbeat > before + 2);
    QCOMPARE(committed.count(), 0);
    QCOMPARE(f.message()->toPlainText(), QString("Slow hook reviewed draft"));
    QVERIFY(!f.dialog()->close());
    f.dialog()->reject(); QVERIFY(f.dialog()->isVisible());
    QVERIFY(!f.window->close());
    auto editor = f.dialog()->findChild<CommitEditor *>(); QVERIFY(editor);
    editor->commit();
    QCOMPARE(f.view()->findChildren<QProcess *>("WorkspaceCommitJob").size(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!f.view()->isCommitJobRunning(), 15000);
    QTRY_VERIFY(!f.dialog()->isVisible());
    QCOMPARE(committed.count(), 1);
    QCOMPARE(f.repo->head().target().message().trimmed(), QString("Slow hook reviewed draft"));
    QCOMPARE(f.repo->head().target().blob("file.txt").content(), QByteArray("staged\n"));
  }
  void amendHooksReceiveRewriteMapping_data() {
    QTest::addColumn<bool>("selected");
    QTest::newRow("selected") << true;
    QTest::newRow("ordinary") << false;
  }
  void amendHooksReceiveRewriteMapping() {
    QFETCH(bool, selected);
    Fixture f;
    const auto before = f.repo->head().target();
    runGit(f.path(), {"config", "notes.rewriteRef", "refs/notes/commits"});
    runGit(f.path(), {"notes", "add", "-m", "Retain amend note"});
    f.hook("pre-commit", "printf pre > hook-pre.txt");
    f.hook("prepare-commit-msg", "test \"$2\" = commit || exit 1\nprintf 'hook amended\\n' > \"$1\"");
    f.hook("commit-msg", "printf 'checked\\n' >> \"$1\"");
    f.hook("post-rewrite", "test \"$1\" = amend || exit 1\ncat > hook-rewrite.txt");
    QString warning;
    if (selected) {
      const auto review = git::CommitScope::review(f.repo, {"file.txt"}, true);
      const auto error = git::CommitScope::commit(review, "Original amend", before.author(), f.repo->defaultSignature(), true, &warning);
      QVERIFY2(error.isEmpty(), qPrintable(error));
    } else QVERIFY(f.repo->amend(before, before.author(), f.repo->defaultSignature(), "Original amend", &warning));
    QVERIFY2(warning.isEmpty(), qPrintable(warning));
    const auto after = f.repo->head().target();
    QCOMPARE(after.message(), QString("hook amended\nchecked\n"));
    QCOMPARE(runGit(f.path(), {"notes", "show", "HEAD"}), QByteArray("Retain amend note"));
    QCOMPARE(after.blob("file.txt").content(), QByteArray("staged\n"));
    QVERIFY(QFileInfo::exists(f.repo->workdir().filePath("hook-pre.txt")));
    QFile mapping(f.repo->workdir().filePath("hook-rewrite.txt")); QVERIFY(mapping.open(QIODevice::ReadOnly));
    QCOMPARE(mapping.readAll(), before.id().toString().toLatin1() + ' ' + after.id().toString().toLatin1() + '\n');
  }
  void postCommitFailureKeepsCreatedCommit_data() {
    QTest::addColumn<bool>("selected");
    QTest::newRow("selected") << true;
    QTest::newRow("ordinary") << false;
  }
  void postCommitFailureKeepsCreatedCommit() {
    QFETCH(bool, selected);
    Fixture f;
    const auto before = f.repo->head().target().id();
    QFile index(f.repo->dir().filePath("index")); QVERIFY(index.open(QIODevice::ReadOnly));
    const auto bytes = index.readAll(); index.close();
    f.hook("post-commit", "git add file.txt\necho 'post hook diagnostic' >&2\nexit 1");
    QString warning;
    if (selected) {
      const auto review = git::CommitScope::review(f.repo, {"file.txt"});
      const auto error = git::CommitScope::commit(review, "Created despite post hook", f.repo->defaultSignature(), f.repo->defaultSignature(), false, &warning);
      QVERIFY2(error.isEmpty(), qPrintable(error));
    } else QVERIFY(f.repo->commit(f.repo->defaultSignature(), f.repo->defaultSignature(), "Created despite post hook", {}, &warning).isValid());
    QVERIFY(warning.contains("post hook diagnostic"));
    QVERIFY(f.repo->head().target().id() != before);
    QCOMPARE(f.repo->head().target().blob("file.txt").content(), QByteArray("staged\n"));
    QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), bytes);
    QVERIFY(!f.repo->dir().entryList({"undo-index-backup-hook-*"}, QDir::Files).isEmpty());
  }
  void hookRejectionKeepsCommitDialogDraft_data() {
    QTest::addColumn<bool>("selected");
    QTest::newRow("selected") << true;
    QTest::newRow("ordinary") << false;
  }
  void hookRejectionKeepsCommitDialogDraft() {
    QFETCH(bool, selected);
    Fixture f;
    f.hook("commit-msg", "printf 'hook recovery Working\\n' > file.txt\ngit add file.txt\necho 'Fix fixture commit message' >&2\nexit 1");
    f.open(true, false);
    if (selected) {
      auto tree = f.view()->findChild<DoubleTreeWidget *>()->findChild<TreeView *>("Staged"); QVERIFY(tree);
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          QString("file.txt"), 1, Qt::MatchExactly | Qt::MatchRecursive);
      QVERIFY(!matches.isEmpty());
      tree->selectionModel()->setCurrentIndex(matches.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    f.view()->commit(); QTRY_VERIFY(f.dialog()->isVisible());
    f.message()->setPlainText("Keep editable draft after hook rejection");
    const auto head = f.repo->head().target().id();
    QFile index(f.repo->dir().filePath("index")); QVERIFY(index.open(QIODevice::ReadOnly));
    const auto bytes = index.readAll(); index.close();
    QTRY_VERIFY(f.submit()->isEnabled()); f.submit()->click();
    QPointer<QMessageBox> error;
    QTRY_VERIFY((error = f.view()->findChild<QMessageBox *>("GitOperationErrorDialog")) && error->isVisible());
    QCOMPARE(f.view()->findChildren<QMessageBox *>("GitOperationErrorDialog").size(), 1);
    QVERIFY((error->text() + error->informativeText() + error->detailedText()).contains("commit-msg"));
    QVERIFY(f.dialog()->isVisible());
    QCOMPARE(f.message()->toPlainText(), QString("Keep editable draft after hook rejection"));
    QCOMPARE(f.repo->head().target().id(), head);
    QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), bytes);
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("staged"));
    auto recover = error->findChild<QPushButton *>("RecoverHookStaging"); QVERIFY(recover);
    recover->click();
    QPointer<QDialog> recovery;
    QTRY_VERIFY((recovery = f.view()->findChild<QDialog *>("UndoIndexRecoveryDialog")) && recovery->isVisible());
    auto backups = recovery->findChild<QComboBox *>("UndoIndexBackups"); QVERIFY(backups);
    QTRY_VERIFY(backups->count() > 0);
    QVERIFY(backups->currentData().toString().contains("undo-index-backup-hook-"));
    auto paths = recovery->findChild<QTreeWidget *>("UndoIndexPaths"); QVERIFY(paths);
    QTRY_VERIFY(paths->topLevelItemCount() > 0);
    auto preview = recovery->findChild<QPlainTextEdit *>("UndoIndexPreview"); QVERIFY(preview);
    QTRY_VERIFY(preview->toPlainText().contains("hook recovery Working"));
    recovery->reject();
    QCOMPARE(f.message()->toPlainText(), QString("Keep editable draft after hook rejection"));
  }
  void detachedSelectedCommitRequiresConfirmation() {
    Fixture f;
    runGit(f.path(), {"checkout", "--detach"});
    f.open(true, false);
    auto tree = f.view()->findChild<DoubleTreeWidget *>()->findChild<TreeView *>("Staged"); QVERIFY(tree);
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        QString("file.txt"), 1, Qt::MatchExactly | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->selectionModel()->setCurrentIndex(matches.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    f.view()->commit(); QTRY_VERIFY(f.dialog()->isVisible());
    f.message()->setPlainText("Detached selected commit");
    const auto before = f.repo->head().target().id();
    f.submit()->click();
    QPointer<QMessageBox> confirm;
    QTRY_VERIFY((confirm = f.view()->findChild<QMessageBox *>("DetachedSelectedCommitConfirmation")) && confirm->isVisible());
    confirm->button(QMessageBox::Cancel)->click();
    QTRY_VERIFY(!confirm || !confirm->isVisible());
    QCOMPARE(f.repo->head().target().id(), before);
    QCOMPARE(f.message()->toPlainText(), QString("Detached selected commit"));
    f.submit()->click();
    QTRY_VERIFY((confirm = f.view()->findChild<QMessageBox *>("DetachedSelectedCommitConfirmation")) && confirm->isVisible());
    for (auto button : confirm->buttons())
      if (confirm->buttonRole(button) == QMessageBox::AcceptRole) { button->click(); break; }
    QTRY_VERIFY(!f.dialog()->isVisible());
    QVERIFY(f.repo->head().isDetachedHead());
    QVERIFY(f.repo->head().target().id() != before);
    QCOMPARE(f.repo->head().target().blob("file.txt").content(), QByteArray("staged\n"));
  }
  void selectedCommitRunsHooksWithoutUnrelatedStaging_data() {
    QTest::addColumn<bool>("selected");
    QTest::newRow("selected") << true;
    QTest::newRow("ordinary") << false;
  }
  void selectedCommitRunsHooksWithoutUnrelatedStaging() {
    QFETCH(bool, selected);
    Fixture f;
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    f.hook("pre-commit", "git diff --cached --name-only > hook-visible.txt\ngit show :file.txt > hook-content.txt\nprintf '%s <%s>|%s <%s>' \"$GIT_AUTHOR_NAME\" \"$GIT_AUTHOR_EMAIL\" \"$GIT_COMMITTER_NAME\" \"$GIT_COMMITTER_EMAIL\" > hook-identity.txt");
    f.hook("prepare-commit-msg", "printf 'prepared message\\n' > \"$1\"");
    f.hook("commit-msg", "printf 'message hook\\n' >> \"$1\"");
    f.hook("post-commit", "printf post > hook-post.txt");
    const auto review = git::CommitScope::review(f.repo, {"file.txt"});
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto author = f.repo->signature("Reviewed Author", "reviewed-author@example.test");
    const auto committer = f.repo->signature("Reviewed Committer", "reviewed-committer@example.test");
    if (selected) {
      const auto error = git::CommitScope::commit(review, "Original draft", author, committer);
      QVERIFY2(error.isEmpty(), qPrintable(error));
    } else QVERIFY(f.repo->commit(author, committer, "Original draft").isValid());
    const auto commit = f.repo->head().target();
    QCOMPARE(commit.message(), QString("prepared message\nmessage hook\n"));
    QCOMPARE(commit.blob("file.txt").content(), QByteArray("staged\n"));
    QCOMPARE(commit.blob("other.txt").isValid(), !selected);
    QFile visible(f.repo->workdir().filePath("hook-visible.txt")); QVERIFY(visible.open(QIODevice::ReadOnly));
    QCOMPARE(visible.readAll(), selected ? QByteArray("file.txt\n") : QByteArray("file.txt\nother.txt\n"));
    QFile content(f.repo->workdir().filePath("hook-content.txt")); QVERIFY(content.open(QIODevice::ReadOnly));
    QCOMPARE(content.readAll(), QByteArray("staged\n"));
    QFile identity(f.repo->workdir().filePath("hook-identity.txt")); QVERIFY(identity.open(QIODevice::ReadOnly));
    QCOMPARE(identity.readAll(), QByteArray("Reviewed Author <reviewed-author@example.test>|Reviewed Committer <reviewed-committer@example.test>"));
    QVERIFY(QFileInfo::exists(f.repo->workdir().filePath("hook-post.txt")));
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    QFile index(review.indexPath); QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), review.indexBytes);
  }
  void commitHookFailurePreservesStaging_data() {
    QTest::addColumn<bool>("selected");
    QTest::addColumn<int>("scenario");
    for (const auto selected : {true, false})
      for (int scenario = 0; scenario < 5; ++scenario)
        QTest::newRow(qPrintable(QString("%1-%2").arg(selected ? "selected" : "ordinary").arg(scenario))) << selected << scenario;
  }
  void commitHookFailurePreservesStaging() {
    QFETCH(bool, selected); QFETCH(int, scenario);
    Fixture f;
    write(f.repo->workdir().filePath("other.txt"), "unrelated staged\n");
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "unrelated Working\n");
    const auto head = f.repo->head().target().id();
    QFile index(f.repo->dir().filePath("index")); QVERIFY(index.open(QIODevice::ReadOnly));
    const auto bytes = index.readAll(); index.close();
    const auto name = scenario == 0 ? "pre-commit" : scenario == 1 ? "prepare-commit-msg" : "commit-msg";
    if (scenario < 3) f.hook(name, "echo 'Fix fixture hook failure' >&2\nexit 1");
    else f.hook("pre-commit", scenario == 3 ? "printf 'hook Working\\n' > file.txt\ngit add file.txt"
                                                        : "git add other.txt");
    QString error;
    if (selected) {
      const auto review = git::CommitScope::review(f.repo, {"file.txt"});
      QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
      error = git::CommitScope::commit(review, "Retain original draft", f.repo->defaultSignature(), f.repo->defaultSignature());
    } else {
      const auto commit = f.repo->commit(f.repo->defaultSignature(), f.repo->defaultSignature(), "Retain original draft");
      QVERIFY(!commit.isValid());
      const auto last = git_error_last(); if (last) error = QString::fromUtf8(last->message);
    }
    QVERIFY2(!error.isEmpty(), "A rejected or changed hook must stop commit");
    QCOMPARE(f.repo->head().target().id(), head);
    QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), bytes);
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("staged"));
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    QFile working(f.repo->workdir().filePath("file.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), scenario == 3 ? QByteArray("hook Working\n") : QByteArray("working\n"));
    QVERIFY(!f.repo->dir().entryList({"undo-index-backup-hook-*"}, QDir::Files).isEmpty());
  }
  void commitFileKeyboardUsesWorkingContextOverHistoricalSelection_data() {
    QTest::addColumn<int>("perspective");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
  void commitFileKeyboardUsesWorkingContextOverHistoricalSelection() {
    QFETCH(int, perspective);
    Fixture f;
    f.open(true, false);
    f.view()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    const auto selectedCommit = f.repo->head().target();
    f.view()->selectCommit(selectedCommit, QString());
    QTRY_VERIFY(!f.view()->isLoading() && !f.view()->commits().isEmpty());
    QCOMPARE(f.view()->commits().first().id(), selectedCommit.id());
    f.view()->commit();
    QTRY_VERIFY(f.dialog()->isVisible());
    QTRY_VERIFY(!f.view()->findChild<DoubleTreeWidget *>()->isLoadingDiff());
    f.message()->setPlainText("Keep this draft and prepared content");
    auto files = f.dialog()->findChild<TreeView *>("CommitFiles"); QVERIFY(files);
    QTRY_VERIFY(files->model()->rowCount() > 0);
    const auto matches = files->model()->match(files->model()->index(0, 0), Qt::EditRole,
        QString("file.txt"), 1, Qt::MatchExactly | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    files->selectionModel()->setCurrentIndex(matches.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QFile index(f.repo->dir().filePath("index")); QVERIFY(index.open(QIODevice::ReadOnly));
    const auto originalIndex = index.readAll(); index.close();
    QFile working(f.repo->workdir().filePath("file.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    const auto originalWorking = working.readAll(); working.close();
    files->setFocus(); QTest::keyClick(files, Qt::Key_F2);
    QPointer<QInputDialog> move;
    QTRY_VERIFY((move = f.dialog()->findChild<QInputDialog *>("MoveRenameDialog")) && move->isVisible());
    QCOMPARE(move->parentWidget(), f.dialog());
    move->reject();
    QTRY_VERIFY(!move || !move->isVisible());
    QTRY_COMPARE(QApplication::activeModalWidget(), static_cast<QWidget *>(f.dialog()));
    files->setFocus(); QTest::keyClick(files, Qt::Key_Delete);
    QPointer<QMessageBox> discard;
    QTRY_VERIFY((discard = f.dialog()->findChild<QMessageBox *>("DiscardSelectionConfirmation")) && discard->isVisible());
    QCOMPARE(discard->parentWidget(), f.dialog());
    QVERIFY(discard->button(QMessageBox::Cancel)); discard->button(QMessageBox::Cancel)->click();
    QTRY_VERIFY(!discard || !discard->isVisible());
    QCOMPARE(f.message()->toPlainText(), QString("Keep this draft and prepared content"));
    QCOMPARE(files->currentIndex().data(Qt::EditRole).toString(), QString("file.txt"));
    QCOMPARE(f.view()->commits().size(), 1);
    QCOMPARE(f.view()->commits().first().id(), selectedCommit.id());
    QVERIFY(index.open(QIODevice::ReadOnly)); QCOMPARE(index.readAll(), originalIndex);
    QVERIFY(working.open(QIODevice::ReadOnly)); QCOMPARE(working.readAll(), originalWorking);
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("staged"));
  }
  void loadingKeepsInventoryReadOnlyAndNewestSelection() {
    Fixture f;
    write(f.repo->workdir().filePath("other.txt"), "other Working\n");
    f.open(true, false);
    auto files = f.view()->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto details = f.view()->findChild<DetailView *>(); QVERIFY(details);
    auto staged = files->findChild<TreeView *>("Staged"); QVERIFY(staged);
    auto unstaged = files->findChild<TreeView *>("Unstaged"); QVERIFY(unstaged);
    auto locate = [](TreeView *tree, const QString &path) {
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          path, 1, Qt::MatchExactly | Qt::MatchRecursive);
      return matches.isEmpty() ? QModelIndex() : matches.first();
    };
    QVERIFY(locate(staged, "file.txt").isValid());
    QVERIFY(locate(unstaged, "other.txt").isValid());
    auto toolbar = f.window->toolBar(); toolbar->applyCommands({"stage", "unstage"}, false);
    // This newer staging must not be overwritten by the retained model's Index.
    runGit(f.path(), {"add", "other.txt"});
    write(f.repo->workdir().filePath("other.txt"), "newer other Working\n");
    QFile indexFile(f.repo->dir().filePath("index")); QVERIFY(indexFile.open(QIODevice::ReadOnly));
    const auto externalIndex = indexFile.readAll(); indexFile.close();
    const auto rows = staged->model()->rowCount();
    details->setLoading();
    QVERIFY(files->isLoadingDiff());
    QCOMPARE(staged->model()->rowCount(), rows);
    const auto oldRow = locate(staged, "file.txt"); QVERIFY(oldRow.isValid());
    QVERIFY(!(staged->model()->flags(oldRow) & Qt::ItemIsUserCheckable));
    QVERIFY(!oldRow.data(Qt::ToolTipRole).toString().isEmpty());
    QVERIFY(!staged->model()->setData(oldRow, Qt::Unchecked, Qt::CheckStateRole));
    QVERIFY(!f.view()->isStageEnabled());
    QVERIFY(!f.view()->isUnstageEnabled());
    for (const auto &name : {QString("toolbar.stage"), QString("toolbar.unstage")}) {
      auto action = toolbar->findChild<QAction *>(name); QVERIFY(action);
      QVERIFY2(!action->isEnabled(), qPrintable(name));
    }
    for (auto tree : {staged, unstaged}) tree->clearSelection();
    const auto newSelection = locate(unstaged, "other.txt"); QVERIFY(newSelection.isValid());
    unstaged->selectionModel()->setCurrentIndex(newSelection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    files->stageSelection(false);
    QVERIFY(indexFile.open(QIODevice::ReadOnly)); QCOMPARE(indexFile.readAll(), externalIndex); indexFile.close();
    Test::refresh(f.view());
    QTRY_VERIFY(!files->isLoadingDiff());
    QCOMPARE(files->selectedFiles(), QStringList{"other.txt"});
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("staged"));
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("other Working"));
    QVERIFY(indexFile.open(QIODevice::ReadOnly)); QCOMPARE(indexFile.readAll(), externalIndex);
    QVERIFY(locate(staged, "file.txt").flags() & Qt::ItemIsUserCheckable);
  }
  void preparedCommitSurvivesExternalEdits_data() {
    QTest::addColumn<int>("perspective");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
  void preparedCommitSurvivesExternalEdits() {
    QFETCH(int, perspective);
    Fixture f(false);
    for (int i = 0; i < 80; ++i)
      write(f.repo->workdir().filePath(QString("item%1.txt").arg(i, 2, 10, QChar('0'))), "prepared\n");
    runGit(f.path(), {"add", "."});
    f.open(true, false);
    f.view()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    Test::refresh(f.view());
    auto files = f.view()->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto staged = files->findChild<TreeView *>("Staged"); QVERIFY(staged);
    auto locate = [&](const QString &path) {
      const auto matches = staged->model()->match(staged->model()->index(0, 0), Qt::EditRole,
          path, 1, Qt::MatchExactly | Qt::MatchRecursive);
      return matches.isEmpty() ? QModelIndex() : matches.first();
    };
    QTRY_VERIFY(locate("item40.txt").isValid());
    for (auto tree : files->findChildren<TreeView *>()) tree->clearSelection();
    staged->selectionModel()->setCurrentIndex(locate("item40.txt"), QItemSelectionModel::NoUpdate);
    for (const auto &path : {QString("item40.txt"), QString("item41.txt")})
      staged->selectionModel()->select(locate(path), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    staged->scrollTo(locate("item35.txt"), QAbstractItemView::PositionAtTop);
    const auto topPath = staged->indexAt(QPoint(1, 1)).data(Qt::EditRole).toString();
    QVERIFY(!topPath.isEmpty());
    QStringList expected{"item40.txt", "item41.txt"};
    auto selected = files->selectedFiles(); selected.sort(); QCOMPARE(selected, expected);
    auto geometries = [&] {
      QList<QRect> result;
      for (auto panel : {RepoView::FilesPanel, RepoView::ChangesPanel, RepoView::JournalPanel}) {
        auto widget = f.view()->panelWidget(panel);
        result << QRect(widget->mapTo(f.window, QPoint()), widget->size());
      }
      return result;
    };
    const auto initialGeometry = geometries();
    // External saves may happen before the status worker has observed them.
    write(f.repo->workdir().filePath("item40.txt"), "external before Commit\n");
    QFile indexFile(f.repo->dir().filePath("index")); QVERIFY(indexFile.open(QIODevice::ReadOnly));
    const auto preparedIndex = indexFile.readAll(); indexFile.close();
    auto toolbar = f.window->toolBar(); toolbar->applyCommands({"commit"}, false);
    auto action = toolbar->actions().first();
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action)); QVERIFY(button);
    f.window->activateWindow(); QTest::mouseClick(button, Qt::LeftButton);
    QTRY_VERIFY(f.dialog()->isVisible());
    QTRY_COMPARE(geometries(), initialGeometry);
    QCOMPARE(runGit(f.path(), {"show", ":item40.txt"}), QByteArray("prepared"));
    QVERIFY(indexFile.open(QIODevice::ReadOnly)); QCOMPARE(indexFile.readAll(), preparedIndex); indexFile.close();
    write(f.repo->workdir().filePath("item40.txt"), "external after Commit\n");
    write(f.repo->workdir().filePath("new.txt"), "new unrelated Working file\n");
    Test::refresh(f.view());
    QTRY_COMPARE(geometries(), initialGeometry);
    selected = files->selectedFiles(); selected.sort(); QCOMPARE(selected, expected);
    QTRY_COMPARE(staged->indexAt(QPoint(1, 1)).data(Qt::EditRole).toString(), topPath);
    QCOMPARE(locate("item40.txt").data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
    QVERIFY(indexFile.open(QIODevice::ReadOnly)); QCOMPARE(indexFile.readAll(), preparedIndex); indexFile.close();
    auto review = f.dialog()->findChild<TreeView *>("CommitFiles"); QVERIFY(review);
    QCOMPARE(review->model()->rowCount(), 2);
    f.message()->setPlainText("Keep prepared content");
    QTRY_VERIFY(f.submit()->isEnabled()); f.submit()->click();
    QTRY_VERIFY(!f.dialog()->isVisible());
    const auto commit = f.repo->head().target();
    QCOMPARE(commit.blob("item40.txt").content(), QByteArray("prepared\n"));
    QCOMPARE(commit.blob("item41.txt").content(), QByteArray("prepared\n"));
    QVERIFY(!commit.blob("item39.txt").isValid());
    QVERIFY(!commit.blob("new.txt").isValid());
    QFile working(f.repo->workdir().filePath("item40.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("external after Commit\n"));
  }
  void toolbarCommitStagesAndShowsOnlySelectedFiles_data() {
    QTest::addColumn<int>("perspective");
    QTest::addColumn<bool>("prepared");
    QTest::newRow("Main-prepared") << int(RepoView::WorkingTreeLayout) << true;
    QTest::newRow("History-prepared") << int(RepoView::HistoryLayout) << true;
    QTest::newRow("Main-unstaged") << int(RepoView::WorkingTreeLayout) << false;
    QTest::newRow("History-unstaged") << int(RepoView::HistoryLayout) << false;
  }
  void toolbarCommitStagesAndShowsOnlySelectedFiles() {
    QFETCH(int, perspective);
    QFETCH(bool, prepared);
    Fixture f(prepared);
    if (!prepared) write(f.repo->workdir().filePath("file.txt"), "working\n");
    const QByteArray expectedContent = prepared ? "staged" : "working";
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
    QCOMPARE(row.data(Qt::CheckStateRole).toInt(), int(prepared ? Qt::PartiallyChecked : Qt::Checked));
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), expectedContent);
    QCOMPARE(runGit(f.path(), {"show", ":other.txt"}), QByteArray("unrelated staged"));
    auto filesTemplate = f.dialog()->findChild<QAction *>("CommitTemplateExample8");
    QVERIFY(filesTemplate); filesTemplate->trigger();
    QVERIFY(f.message()->toPlainText().contains("file.txt"));
    QVERIFY(!f.message()->toPlainText().contains("other.txt"));
    f.message()->setPlainText("Selected from toolbar");
    f.dialog()->reject();
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), expectedContent);
    // The same partial file can be reviewed from its prepared Index side.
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
    QCOMPARE(commit.blob("file.txt").content(), expectedContent + '\n');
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
    QCOMPARE(runGit(f.path(), {"show", ":file.txt"}), QByteArray("staged"));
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
    QCOMPARE(after.blob("file.txt").content(), QByteArray("staged\n"));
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
