// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "ui/DiffTreeModel.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include <QFile>
#include <QHeaderView>
#include <QProcess>
#include <QSettings>
#include <QScopeGuard>

class TestFilePresentation : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(10000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QPointer<MainWindow> window;
    Fixture() {
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
      for (const auto &path : {"modified.txt", "partial.txt", "staged.txt"}) write(QDir(root).filePath(path), "base\n");
      git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      write(QDir(root).filePath("staged.txt"), "staged\n");
      write(QDir(root).filePath("partial.txt"), "partial staged\n");
      git(root, {"add", "staged.txt", "partial.txt"});
      write(QDir(root).filePath("partial.txt"), "partial working\n");
      write(QDir(root).filePath("modified.txt"), "modified\n");
    }
    RepoView *open() {
      window = new MainWindow(repo); window->resize(1500, 950); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window failed");
      auto view = window->currentView(); Test::refresh(view, true); return view;
    }
    void close() { if (window) delete window; }
    ~Fixture() { close(); }
  };
  static QModelIndex file(TreeView *tree, const QString &path) {
    const auto list = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
    return list.isEmpty() ? QModelIndex() : list.first();
  }
private slots:
  void widthsSurviveRestartAndPerspectiveSwitch() {
    const auto previous = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] { Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previous); });
    Fixture f;
    auto view = f.open();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_COMPARE(tree->model()->columnCount(), 3);
    tree->header()->resizeSection(0, 247);
    tree->header()->resizeSection(2, 193);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    tree->header()->resizeSection(0, 174);
    tree->header()->resizeSection(2, 157);
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QCOMPARE(tree->header()->sectionSize(0), 247);
    QCOMPARE(tree->header()->sectionSize(2), 193);
    f.close();
    view = f.open();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QCOMPARE(tree->header()->sectionSize(0), 247);
    QCOMPARE(tree->header()->sectionSize(2), 193);
    QCOMPARE(tree->header()->logicalIndex(1), 2);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QCOMPARE(tree->header()->sectionSize(0), 174);
    QCOMPARE(tree->header()->sectionSize(2), 157);
  }
  void stateWordsPreserveGitContent() {
    const auto previous = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] { Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previous); });
    Fixture f;
    const auto index = git(f.root, {"ls-files", "--stage", "-z"});
    auto view = f.open();
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(file(tree, "modified.txt").isValid());
    QCOMPARE(file(tree, "modified.txt").siblingAtColumn(2).data().toString(), QString("Modified"));
    auto staged = view->findChild<TreeView *>("Staged"); QVERIFY(staged);
    QTRY_VERIFY(file(staged, "staged.txt").isValid());
    QVERIFY(file(staged, "staged.txt").siblingAtColumn(2).data().toString().contains("Staged"));
    const auto partial = file(tree, "partial.txt"); QVERIFY(partial.isValid());
    QVERIFY(partial.siblingAtColumn(2).data().toString().contains("Partially staged"));
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), index);
    for (const auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QDir().mkpath(shots);
        QVERIFY(f.window->grab().save(QDir(shots).filePath(layout == RepoView::WorkingTreeLayout
            ? "file-states-main.png" : "file-states-history.png")));
      }
    }
  }
};
TEST_MAIN(TestFilePresentation)
#include "FilePresentation.moc"
