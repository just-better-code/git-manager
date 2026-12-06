// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/CommitList.h"
#include "ui/MainWindow.h"
#include "ui/MenuBar.h"
#include "ui/ReferenceView.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include "dialogs/DeleteBranchDialog.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QTimer>
#include <QDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QSignalSpy>
#include <QPushButton>
#include <QTreeWidget>
#include <QScopeGuard>
#include <QLabel>
#include <QPersistentModelIndex>

class TestClipboardActions : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(10000) || p.exitCode()) qFatal("Fixture git: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput().trimmed();
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QPointer<MainWindow> window;
    QByteArray id;
    const QString message = QString::fromUtf8("Clipboard fixture\n\nПовний опис <literal>\n");
    Fixture() {
      QFile f(QDir(root).filePath("base.txt"));
      if (!f.open(QIODevice::WriteOnly)) qFatal("Fixture write failed");
      f.write("base\n"); f.close();
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", message});
      git(root, {"branch", "-M", "feature/clipboard"});
      id = git(root, {"rev-parse", "HEAD"});
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
      window = new MainWindow(repo); window->resize(1400, 900); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window failed");
      Test::refresh(window->currentView(), false);
    }
    ~Fixture() { if (window) delete window; }
  };
  static QModelIndex branchIndex(QAbstractItemModel *model, const QModelIndex &parent = {}) {
    for (int row = 0; row < model->rowCount(parent); ++row) {
      auto index = model->index(row, 0, parent);
      const auto ref = index.data(Qt::UserRole).value<git::Reference>();
      if (ref.isValid() && ref.isLocalBranch()) return index;
      auto child = branchIndex(model, index); if (child.isValid()) return child;
    }
    return {};
  }
  static QModelIndex commitIndex(CommitList *list) {
    for (int row = 0; row < list->model()->rowCount(); ++row) {
      auto index = list->model()->index(row, 0);
      if (index.data(CommitList::CommitRole).value<git::Commit>().isValid()) return index;
    }
    return {};
  }
  static QModelIndex fileIndex(TreeView *tree, const QString &name) {
    const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, name, 1,
        Qt::MatchFixedString | Qt::MatchRecursive);
    return found.isEmpty() ? QModelIndex() : found.first();
  }
  static ReferenceView *persistentRefs(MainWindow *window) {
    for (auto refs : window->findChildren<ReferenceView *>())
      if (refs->isVisible() && !refs->isPopup()) return refs;
    return nullptr;
  }
private slots:
  void fileKeyboardActionsAndTextFocusRemainIndependent() {
    Fixture f;
    auto write = [&f](const QString &name, const QByteArray &bytes) {
      QFile file(QDir(f.root).filePath(name));
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
    };
    write("base.txt", "working\n"); write("new.txt", "new\n");
    auto view = f.window->currentView(); Test::refresh(view, true);
    auto files = view->findChild<TreeView *>("Unstaged"); QVERIFY(files);
    QTRY_VERIFY(fileIndex(files, "base.txt").isValid());
    QTRY_VERIFY(fileIndex(files, "new.txt").isValid());
    const auto beforeIndex = git(f.root, {"ls-files", "--stage", "-z"});
    const auto beforeStatus = git(f.root, {"status", "--porcelain=v1", "-z"});
    files->selectionModel()->select(fileIndex(files, "base.txt"), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    files->selectionModel()->select(fileIndex(files, "new.txt"), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    files->setCurrentIndex(fileIndex(files, "base.txt"));
    files->selectionModel()->select(fileIndex(files, "new.txt"), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    f.window->activateWindow(); files->setFocus(); QTRY_COMPARE(QApplication::focusWidget(), files);
    QTest::keyClick(files, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(files, Qt::Key_C, Qt::ControlModifier);
    const auto copied = QApplication::clipboard()->text().split('\n');
    QCOMPARE(copied.size(), 2); QVERIFY(copied.contains("base.txt")); QVERIFY(copied.contains("new.txt"));
    files->setCurrentIndex(fileIndex(files, "base.txt"));
    files->selectionModel()->select(fileIndex(files, "base.txt"), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QTest::keyClick(files, Qt::Key_F2);
    QTRY_VERIFY(view->findChild<QInputDialog *>("MoveRenameDialog"));
    auto rename = view->findChild<QInputDialog *>("MoveRenameDialog");
    QTRY_VERIFY(rename->isVisible()); rename->reject();
    QTRY_VERIFY(!view->findChild<QInputDialog *>("MoveRenameDialog"));
    f.window->activateWindow(); files->setFocus();
    QTest::keyClick(files, Qt::Key_Delete);
    QTRY_VERIFY(view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    view->findChild<QMessageBox *>("DiscardSelectionConfirmation")->reject();
    QTRY_VERIFY(!view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    files->setCurrentIndex(fileIndex(files, "new.txt"));
    files->selectionModel()->select(fileIndex(files, "new.txt"), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    f.window->activateWindow(); files->setFocus();
    QTest::keyClick(files, Qt::Key_Delete);
    QTRY_VERIFY(view->findChild<QPushButton *>("RemoveButton"));
    auto clean = qobject_cast<QMessageBox *>(view->findChild<QPushButton *>("RemoveButton")->window());
    QVERIFY(clean); clean->reject();
    QTRY_VERIFY(!view->findChild<QPushButton *>("RemoveButton"));
    auto input = f.window->findChild<QLineEdit *>("RepositoriesFilter"); QVERIFY(input);
    input->setText("native input"); input->setFocus(); input->selectAll();
    QTest::keyClick(input, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), QString("native input"));
    QTest::keyClick(input, Qt::Key_F2);
    QVERIFY(!view->findChild<QInputDialog *>("MoveRenameDialog"));
    QTest::keyClick(input, Qt::Key_Delete); QCOMPARE(input->text(), QString());
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), beforeIndex);
    QCOMPARE(git(f.root, {"status", "--porcelain=v1", "-z"}), beforeStatus);
    files->setCurrentIndex(fileIndex(files, "base.txt"));
    files->setFocus();
    QSignalSpy opened(files, &QTreeView::doubleClicked);
    QTest::keyClick(files, Qt::Key_Return);
    QCOMPARE(opened.size(), 1);
    for (auto dialog : view->findChildren<QDialog *>()) if (dialog->isVisible()) dialog->reject();
  }
  void referenceKeyboardActionsUseExistingConfirmations() {
    Fixture f;
    git(f.root, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Second keyboard commit"});
    git(f.root, {"branch", "other"});
    QFile work(QDir(f.root).filePath("base.txt")); QVERIFY(work.open(QIODevice::WriteOnly)); work.write("stash\n"); work.close();
    git(f.root, {"stash", "push", "-m", "Keyboard stash"});
    auto view = f.window->currentView(); Test::refresh(view, false);
    auto refs = persistentRefs(f.window); QVERIFY(refs);
    const auto beforeRefs = git(f.root, {"show-ref"});
    const auto beforeStash = git(f.root, {"stash", "list", "--format=%H"});
    const auto beforeIndex = git(f.root, {"ls-files", "--stage", "-z"});
    const auto beforeStatus = git(f.root, {"status", "--porcelain=v1", "-z"});
    QTRY_VERIFY(branchIndex(refs->model()).isValid());
    refs->setCurrentIndex(branchIndex(refs->model()));
    f.window->activateWindow(); refs->setFocus();
    QTest::keyClick(refs, Qt::Key_F2);
    QTRY_VERIFY(view->findChild<QDialog *>("RenameBranchDialog"));
    view->findChild<QDialog *>("RenameBranchDialog")->reject();
    QTRY_VERIFY(!view->findChild<QDialog *>("RenameBranchDialog"));
    const auto other = refs->model()->match(refs->model()->index(0, 0), ReferenceView::QualifiedNameRole,
        "refs/heads/other", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!other.isEmpty()); refs->setCurrentIndex(other.first());
    refs->selectionModel()->clearSelection();
    f.window->activateWindow(); refs->setFocus();
    QTest::keyClick(refs, Qt::Key_F2);
    QTest::keyClick(refs, Qt::Key_Delete);
    QVERIFY(!view->findChild<QDialog *>("RenameBranchDialog"));
    QVERIFY(!view->findChild<DeleteBranchDialog *>());
    refs->selectionModel()->select(other.first(), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    refs->selectionModel()->setCurrentIndex(branchIndex(refs->model()), QItemSelectionModel::NoUpdate);
    QTest::keyClick(refs, Qt::Key_F2);
    QTRY_VERIFY(view->findChild<QLineEdit *>("RenameBranchName"));
    QCOMPARE(view->findChild<QLineEdit *>("RenameBranchName")->text(), QString("other"));
    view->findChild<QDialog *>("RenameBranchDialog")->reject();
    QTRY_VERIFY(!view->findChild<QDialog *>("RenameBranchDialog"));
    f.window->activateWindow(); refs->setFocus();
    QTest::keyClick(refs, Qt::Key_Delete);
    QTRY_VERIFY(view->findChild<DeleteBranchDialog *>());
    view->findChild<DeleteBranchDialog *>()->reject();
    QTRY_VERIFY(!view->findChild<DeleteBranchDialog *>());
    const auto stash = refs->model()->match(refs->model()->index(0, 0), ReferenceView::StashIdRole,
        QString::fromLatin1(beforeStash), 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!stash.isEmpty()); refs->setCurrentIndex(stash.first());
    f.window->activateWindow(); refs->setFocus();
    QTest::keyClick(refs, Qt::Key_F2);
    QTRY_VERIFY(view->findChild<QDialog *>("RenameStashDialog"));
    view->findChild<QDialog *>("RenameStashDialog")->reject();
    QTRY_VERIFY(!view->findChild<QDialog *>("RenameStashDialog"));
    f.window->activateWindow(); refs->setFocus();
    QTest::keyClick(refs, Qt::Key_Delete);
    QTRY_VERIFY(view->findChild<QMessageBox *>("DropStashConfirmation"));
    view->findChild<QMessageBox *>("DropStashConfirmation")->reject();
    f.window->activateWindow(); refs->setFocus();
    // Copy immediately after Cancel, before deferred menu enablement catches up.
    QTest::keyClick(refs, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QApplication::clipboard()->text(), QString::fromLatin1(beforeStash));
    QTRY_VERIFY(!view->findChild<QMessageBox *>("DropStashConfirmation"));
    QTRY_COMPARE(QApplication::focusWidget(), refs);
    QTRY_COMPARE(QApplication::activeWindow(), f.window.data());
    {
      auto copy = f.window->findChild<QAction *>("command.copy"); QVERIFY(copy);
      const auto wasEnabled = copy->isEnabled();
      const auto restore = qScopeGuard([&] { copy->setEnabled(wasEnabled); });
      copy->setEnabled(false);
      QApplication::clipboard()->setText("sentinel");
      QTest::keyClick(refs, Qt::Key_C, Qt::ControlModifier);
      QCOMPARE(QApplication::clipboard()->text(), QString::fromLatin1(beforeStash));
    }
    refs->setCurrentIndex(branchIndex(refs->model()));
    auto commits = view->findChild<CommitList *>(); QVERIFY(commits);
    commits->setReference(f.repo->head());
    const auto headId = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD"}));
    const auto selectedId = QString::fromLatin1(f.id);
    QVERIFY(headId != selectedId);
    git(f.root, {"merge-base", "--is-ancestor", selectedId, headId});
    auto findCommitId = [&](const QString &id) {
      for (int row = 0; row < commits->model()->rowCount(); ++row) {
        const auto index = commits->model()->index(row, 0);
        const auto commit = index.data(CommitList::CommitRole).value<git::Commit>();
        if (commit.isValid() && commit.id().toString() == id) return index;
      }
      return QModelIndex();
    };
    // setReference is asynchronous: stale stash rows are valid QModelIndexes too.
    auto firstCommitId = [&] {
      const auto commit = commitIndex(commits).data(CommitList::CommitRole).value<git::Commit>();
      return commit.isValid() ? commit.id().toString() : QString();
    };
    QTRY_COMPARE(firstCommitId(), headId);
    QTRY_VERIFY(findCommitId(selectedId).isValid());
    QTRY_VERIFY(!commits->isLoading());
    const QPersistentModelIndex current(findCommitId(headId));
    const QPersistentModelIndex selectedCommit(findCommitId(selectedId));
    QVERIFY(current.isValid() && selectedCommit.isValid());
    commits->setCurrentIndex(current); commits->setFocus();
    commits->selectionModel()->clearSelection();
    QTest::keyClick(commits, Qt::Key_F2);
    QVERIFY(!view->findChild<QDialog *>("InteractiveRebaseDialog"));
    commits->selectionModel()->select(selectedCommit, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    commits->selectionModel()->setCurrentIndex(current, QItemSelectionModel::NoUpdate);
    QTest::keyClick(commits, Qt::Key_F2);
    QTRY_VERIFY(view->findChild<QDialog *>("InteractiveRebaseDialog"));
    auto plan = view->findChild<QTreeWidget *>("InteractiveRebasePlan"); QVERIFY(plan);
    auto planDiagnostics = [&] {
      QStringList detail{QString("current=%1 selected=%2 rows=%3").arg(headId, selectedId).arg(plan->topLevelItemCount())};
      if (auto status = view->findChild<QLabel *>("InteractiveRebaseStatus")) detail << status->text();
      for (auto error : view->findChildren<QMessageBox *>())
        detail << error->text() << error->informativeText() << error->detailedText();
      return detail.join('\n');
    };
    QTRY_VERIFY2(plan->currentItem(), qPrintable(planDiagnostics()));
    QTRY_COMPARE(plan->currentItem()->data(0, Qt::UserRole).toString(), selectedId);
    QCOMPARE(plan->currentItem()->data(0, Qt::UserRole + 1).toString(), QString("reword"));
    view->findChild<QDialog *>("InteractiveRebaseDialog")->reject();
    QCOMPARE(git(f.root, {"show-ref"}), beforeRefs);
    QCOMPARE(git(f.root, {"stash", "list", "--format=%H"}), beforeStash);
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), beforeIndex);
    QCOMPARE(git(f.root, {"status", "--porcelain=v1", "-z"}), beforeStatus);
  }
  void copyBranchAndCommitWithShortcut_data() {
    QTest::addColumn<int>("layout");
    QTest::newRow("main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("history") << int(RepoView::HistoryLayout);
  }
  void copyBranchAndCommitWithShortcut() {
    QFETCH(int, layout);
    Fixture f;
    f.window->currentView()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(layout));
    ReferenceView *refs = nullptr;
    for (auto candidate : f.window->findChildren<ReferenceView *>())
      if (candidate->isVisible() && !candidate->isPopup()) { refs = candidate; break; }
    QVERIFY(refs);
    QTRY_VERIFY(branchIndex(refs->model()).isValid());
    refs->setCurrentIndex(branchIndex(refs->model()));
    f.window->activateWindow(); refs->setFocus();
    QTRY_COMPARE(QApplication::focusWidget(), refs);
    QApplication::clipboard()->setText("sentinel");
    QTest::keyClick(refs, Qt::Key_C, Qt::ControlModifier);
    QTRY_COMPARE(QApplication::clipboard()->text(), QString("feature/clipboard"));
    auto commits = f.window->currentView()->findChild<CommitList *>(); QVERIFY(commits);
    QTRY_VERIFY(commitIndex(commits).isValid());
    commits->setCurrentIndex(commitIndex(commits)); commits->setFocus();
    QTRY_COMPARE(QApplication::focusWidget(), commits);
    QTest::keyClick(commits, Qt::Key_C, Qt::ControlModifier);
    QTRY_COMPARE(QApplication::clipboard()->text(), QString::fromLatin1(f.id));
    auto repositories = f.window->findChild<QTreeView *>("RepositoriesTree"); QVERIFY(repositories);
    QModelIndex repository;
    for (int section = 0; section < repositories->model()->rowCount(); ++section) {
      const auto parent = repositories->model()->index(section, 0);
      for (int row = 0; row < repositories->model()->rowCount(parent); ++row) {
        const auto index = repositories->model()->index(row, 0, parent);
        if (!index.data(Qt::UserRole).toString().isEmpty()) { repository = index; break; }
      }
      if (repository.isValid()) break;
    }
    QVERIFY(repository.isValid()); repositories->setCurrentIndex(repository); repositories->setFocus();
    QTest::keyClick(repositories, Qt::Key_C, Qt::ControlModifier);
    QTRY_COMPARE(QApplication::clipboard()->text(), QDir::toNativeSeparators(repository.data(Qt::UserRole).toString()));
    repositories->selectionModel()->clearSelection();
    QTest::keyClick(repositories, Qt::Key_F2);
    QTest::keyClick(repositories, Qt::Key_Delete);
    QVERIFY(f.window && f.window->currentView());
    QCOMPARE(f.window->currentView()->repo().workdir().path(), f.root);
    repositories->selectionModel()->select(repository, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QTest::keyClick(repositories, Qt::Key_Return);
    QCOMPARE(f.window->currentView()->repo().workdir().path(), f.root);
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots);
      QVERIFY(f.window->grab().save(QDir(shots).filePath(layout == int(RepoView::WorkingTreeLayout)
          ? "clipboard-main.png" : "clipboard-history.png")));
    }
  }
  void contextMenuCopiesTargetMessageAndId_data() { copyBranchAndCommitWithShortcut_data(); }
  void contextMenuCopiesTargetMessageAndId() {
    QFETCH(int, layout);
    Fixture f;
    f.window->currentView()->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(layout));
    auto commits = f.window->currentView()->findChild<CommitList *>(); QVERIFY(commits);
    QTRY_VERIFY(commitIndex(commits).isValid());
    auto index = commitIndex(commits);
    commits->scrollTo(index);
    for (const auto &name : {"commit.copyMessage", "commit.copyId"}) {
      bool found = false;
      QTimer::singleShot(0, [&] {
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto action : menu->actions()) if (action->objectName() == name) {
          found = true; action->trigger(); break;
        }
        menu->close();
      });
      const auto point = commits->visualRect(index).center();
      QContextMenuEvent event(QContextMenuEvent::Mouse, point, commits->viewport()->mapToGlobal(point));
      QApplication::sendEvent(commits->viewport(), &event);
      QVERIFY(found);
      QCOMPARE(QApplication::clipboard()->text(), name == QString("commit.copyMessage")
          ? f.repo->head().target().message() : QString::fromLatin1(f.id));
    }
  }
};
TEST_MAIN(TestClipboardActions)
#include "ClipboardActions.moc"
