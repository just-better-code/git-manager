// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/DiscardWorkflow.h"
#include "git/Patch.h"
#include "ui/DiffTreeModel.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/SideBySideDiff.h"
#include "ui/TreeView.h"
#include "ui/TreeProxy.h"
#include <QFile>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QMessageBox>
#include <QPushButton>

class TestRenameTracking : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &data) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
      qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static QByteArray original() {
    QByteArray bytes;
    for (int i = 0; i < 30; ++i) bytes += "original line " + QByteArray::number(i) + '\n';
    return bytes;
  }
  static git::Repository prepare(const QString &root) {
    git(root, {"init", "--initial-branch=main"});
    git(root, {"config", "user.name", "Rename Fixture"});
    git(root, {"config", "user.email", "rename@example.invalid"});
    git(root, {"config", "commit.gpgsign", "false"});
    git(root, {"config", "core.autocrlf", "false"});
    git(root, {"config", "core.hooksPath", QDir(root).filePath("no-hooks")});
    // Rename identity belongs to the application even when CLI detection is off.
    git(root, {"config", "diff.renames", "false"});
    write(QDir(root).filePath("old[1].txt"), original());
    write(QDir(root).filePath("other.txt"), "other base\n");
    git(root, {"add", "."}); git(root, {"commit", "-m", "Base"});
    auto repo = git::Repository::open(root);
    repo.appConfig().setValue("autofetch.enable", false);
    return repo;
  }
  static QModelIndex find(TreeView *tree, const QString &path) {
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
    return matches.isEmpty() ? QModelIndex() : matches.first();
  }
private slots:
  void unstagedRenameStageUnstageAndDiscard() {
    QTemporaryDir directory; auto repo = prepare(directory.path());
    const auto base = original();
    QVERIFY(QFile::rename(directory.filePath("old[1].txt"), directory.filePath("new[2].txt")));
    write(directory.filePath("new[2].txt"), base + "working addition\n");
    write(directory.filePath("other.txt"), "other staging\n");
    git(directory.path(), {"add", "--", "other.txt"});
    write(directory.filePath("other.txt"), "other working\n");
    const auto unrelated = git(directory.path(), {"ls-files", "--stage", "--", "other.txt"});
    auto index = repo.index();
    auto status = repo.status(index);
    const auto rename = status.indexOf("new[2].txt"); QVERIFY(rename >= 0);
    QCOMPARE(status.status(rename), GIT_DELTA_RENAMED);
    QCOMPARE(status.paths(rename), (QStringList{"new[2].txt", "old[1].txt"}));
    QCOMPARE(status.indexOf("old[1].txt"), rename);
    const auto scoped = repo.diffIndexToWorkdir(index, nullptr, false, status.paths(rename));
    QCOMPARE(scoped.count(), 1);
    QCOMPARE(scoped.status(0), GIT_DELTA_RENAMED);
    const auto display = status.patch(rename).forDisplay(1000, false);
    QVERIFY(display.isValid());
    // Buffer-backed display patches deliberately have no repository/blob for
    // apply()'s index preimage. Inspect native lines for both complete sides.
    QByteArray displayedOld, displayedNew;
    for (int h = 0; h < display.count(); ++h) {
      for (int line = 0; line < display.lineCount(h); ++line) {
        const auto kind = display.lineOrigin(h, line);
        if (kind == ' ' || kind == '-') displayedOld += display.lineContent(h, line);
        if (kind == ' ' || kind == '+') displayedNew += display.lineContent(h, line);
      }
    }
    QCOMPARE(displayedOld, base);
    QCOMPARE(displayedNew, base + "working addition\n");
    index.setStaged({"new[2].txt"}, true, false);
    QCOMPARE(git(directory.path(), {"show", ":new[2].txt"}), base + "working addition\n");
    QVERIFY(!git(directory.path(), {"ls-files", "--", "old[1].txt"}).contains("old[1].txt"));
    auto staged = repo.stagedDiff(index);
    QCOMPARE(staged.status(staged.indexOf("new[2].txt")), GIT_DELTA_RENAMED);
    const auto stagedScoped = repo.diffTreeToIndex(repo.head().target().tree(), index,
                                                  false, staged.paths(staged.indexOf("new[2].txt")));
    QCOMPARE(stagedScoped.count(), 1);
    QCOMPARE(stagedScoped.status(0), GIT_DELTA_RENAMED);
    QCOMPARE(git(directory.path(), {"ls-files", "--stage", "--", "other.txt"}), unrelated);
    // Further working edits remain separate from staged rename bytes.
    write(directory.filePath("new[2].txt"), base + "working addition\nsecond edit\n");
    status = repo.status(index);
    QCOMPARE(status.status(status.indexOf("new[2].txt")), GIT_DELTA_RENAMED);
    DiffTreeModel model(repo); model.setDiff(status);
    QCOMPARE(model.index("new[2].txt").data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
    model.setInventory({git::WorkingTreeFile{"old[1].txt", true},
                        git::WorkingTreeFile{"new[2].txt", false}});
    QVERIFY(!model.index("old[1].txt").isValid());
    TreeProxy proxy(false, &model, nullptr);
    proxy.setFilterRole(Qt::EditRole);
    proxy.setFilterFixedString("old[1]");
    QCOMPARE(proxy.rowCount(), 1);
    QCOMPARE(proxy.index(0, 0).data(Qt::EditRole).toString(), QString("new[2].txt"));
    index.setStaged({"new[2].txt"}, false, false);
    QCOMPARE(git(directory.path(), {"show", ":old[1].txt"}), base);
    QVERIFY(git(directory.path(), {"ls-files", "--", "new[2].txt"}).isEmpty());
    QCOMPARE(read(directory.filePath("new[2].txt")), base + "working addition\nsecond edit\n");
    status = repo.status(index);
    QCOMPARE(status.status(status.indexOf("new[2].txt")), GIT_DELTA_RENAMED);
    // The UI pins both reviewed paths before opening its confirmation.
    auto snapshot = git::DiscardWorkflow::inspect(directory.path(), status.paths(status.indexOf("new[2].txt")));
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 2);
    const auto error = git::DiscardWorkflow::apply(snapshot);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(read(directory.filePath("old[1].txt")), base);
    QVERIFY(!QFile::exists(directory.filePath("new[2].txt")));
    QCOMPARE(read(directory.filePath("other.txt")), QByteArray("other working\n"));
    QCOMPARE(git(directory.path(), {"ls-files", "--stage", "--", "other.txt"}), unrelated);
  }

  void unrelatedDeletionAndAdditionStaySeparate() {
    QTemporaryDir directory; auto repo = prepare(directory.path());
    QVERIFY(QFile::remove(directory.filePath("old[1].txt")));
    write(directory.filePath("unrelated.txt"), "wholly different bytes and lines\n");
    const auto status = repo.status(repo.index());
    QCOMPARE(status.count(), 2);
    QCOMPARE(status.status(status.indexOf("old[1].txt")), GIT_DELTA_DELETED);
    QCOMPARE(status.status(status.indexOf("unrelated.txt")), GIT_DELTA_UNTRACKED);
  }

  void stagedRenameAndHistory() {
    QTemporaryDir directory; auto repo = prepare(directory.path());
    const auto parent = repo.head().target();
    git(directory.path(), {"mv", "--", "old[1].txt", "new[2].txt"});
    auto index = repo.index(); auto status = repo.status(index);
    QCOMPARE(status.count(), 1);
    QCOMPARE(status.status(0), GIT_DELTA_RENAMED);
    DiffTreeModel model(repo); model.setDiff(status);
    QCOMPARE(model.index("new[2].txt").data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
    const auto snapshot = git::DiscardWorkflow::inspect(directory.path(), {"new[2].txt"});
    QVERIFY2(snapshot.error.isEmpty(), qPrintable(snapshot.error));
    QCOMPARE(snapshot.paths.size(), 2);
    git(directory.path(), {"commit", "-m", "Rename"});
    auto historical = repo.head().target().diff(parent);
    QCOMPARE(historical.count(), 1);
    QCOMPARE(historical.status(0), GIT_DELTA_RENAMED);
    QCOMPARE(historical.patch(0).name(git::Diff::OldFile), QString("old[1].txt"));
    QCOMPARE(historical.patch(0).name(), QString("new[2].txt"));
  }

  void workspaceShowsOneRenameAndBothDiffSides() {
    QTemporaryDir directory; auto repo = prepare(directory.path());
    QVERIFY(QFile::rename(directory.filePath("old[1].txt"), directory.filePath("new[2].txt")));
    write(directory.filePath("new[2].txt"), original() + "working addition\n");
    const auto previousMode = QSettings().value("workspace/diffMode");
    QSettings().setValue("workspace/diffMode", 2);
    const auto restore = qScopeGuard([&] {
      if (previousMode.isValid()) QSettings().setValue("workspace/diffMode", previousMode);
      else QSettings().remove("workspace/diffMode");
    });
    QPointer<MainWindow> window = new MainWindow(repo); window->resize(1500, 1000); window->show();
    const auto close = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    for (const auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
      QTRY_VERIFY(find(tree, "new[2].txt").isValid());
      const auto selected = find(tree, "new[2].txt");
      QVERIFY(selected.data().toString().contains(QStringLiteral("old[1].txt → new[2].txt")));
      QVERIFY(!find(tree, "old[1].txt").isValid());
      tree->selectionModel()->setCurrentIndex(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      auto side = view->findChild<SideBySideDiff *>(); QVERIFY(side);
      auto oldEditor = side->findChild<QPlainTextEdit *>("DiffOld");
      auto newEditor = side->findChild<QPlainTextEdit *>("DiffNew");
      QVERIFY(oldEditor && newEditor);
      QTRY_VERIFY(oldEditor->toPlainText().contains("original line"));
      QTRY_VERIFY(newEditor->toPlainText().contains("working addition"));
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QDir().mkpath(shots);
        QVERIFY(window->grab().save(QDir(shots).filePath(layout == RepoView::WorkingTreeLayout
            ? "rename-main.png" : "rename-history.png")));
      }
    }
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(find(tree, "new[2].txt").isValid());
    tree->selectionModel()->setCurrentIndex(find(tree, "new[2].txt"),
        QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->discardSelection();
    QTRY_VERIFY(view->findChild<QMessageBox *>("DiscardSelectionConfirmation"));
    auto confirmation = view->findChild<QMessageBox *>("DiscardSelectionConfirmation");
    QVERIFY(confirmation->detailedText().contains("old[1].txt"));
    QVERIFY(confirmation->detailedText().contains("new[2].txt"));
    auto discard = confirmation->findChild<QPushButton *>("DiscardButton"); QVERIFY(discard);
    discard->click();
    QTRY_VERIFY(QFile::exists(directory.filePath("old[1].txt")));
    QTRY_VERIFY(!QFile::exists(directory.filePath("new[2].txt")));
    QCOMPARE(read(directory.filePath("old[1].txt")), original());
  }
};

TEST_MAIN(TestRenameTracking)
#include "RenameTracking.moc"
