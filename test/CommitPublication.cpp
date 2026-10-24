// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/CommitGraphPicker.h"
#include "ui/CommitList.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QAbstractItemModel>
#include <QFile>
#include <QLineEdit>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>

class TestCommitPublication : public QObject {
  Q_OBJECT
  static QByteArray git(const git::Repository &repo, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", repo.workdir().path()} + args);
    if (!process.waitForFinished() || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static QModelIndex find(QAbstractItemModel *model, const QString &oid) {
    for (int row = 0; row < model->rowCount(); ++row) {
      const auto index = model->index(row, 0);
      if (index.data(CommitList::CommitRole).value<git::Commit>().id().toString() == oid) return index;
    }
    return {};
  }
  static void drain(QAbstractItemModel *model) {
    while (model->canFetchMore({})) model->fetchMore({});
  }
  static QColor dot(const QModelIndex &index) {
    const auto columns = index.data(CommitList::GraphRole).toList();
    const auto colors = index.data(CommitList::GraphColorRole).toList();
    for (int c = 0; c < columns.size(); ++c) {
      const auto segments = columns[c].toList();
      for (int s = 0; s < segments.size(); ++s)
        if (segments[s].toInt() == 0) return colors[c].toList()[s].value<QColor>();
    }
    return {};
  }
  static void verifyPublication(const QModelIndex &index, bool localOnly) {
    QVERIFY(index.isValid());
    const auto value = index.data(CommitList::LocalOnlyRole);
    QVERIFY(value.isValid());
    QCOMPARE(value.toBool(), localOnly);
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto directory = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!directory.isEmpty()) widget->grab().save(QDir(directory).filePath(name));
  }
private slots:
  void cachedRemoteReachabilitySurvivesPagesFiltersAndPerspectives() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    QFile file(repo.workdir().filePath("sample.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("content\n"); file.close();
    git(repo, {"add", "sample.txt"});
    git(repo, {"-c", "commit.gpgsign=false", "commit", "-m", "Shared base"});
    git(repo, {"branch", "-M", "main"});
    const auto base = QString::fromUtf8(git(repo, {"rev-parse", "HEAD"}));
    const auto tree = QString::fromUtf8(git(repo, {"rev-parse", "HEAD^{tree}"}));
    QStringList local;
    QString parent = base;
    for (int i = 1; i <= 85; ++i) {
      parent = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", parent, "-m", QString("Local %1").arg(i)}));
      local << parent;
    }
    git(repo, {"update-ref", "refs/heads/main", parent});
    git(repo, {"remote", "add", "origin", repo.workdir().filePath("offline.git")});
    git(repo, {"update-ref", "refs/remotes/origin/main", base});
    const auto remoteOnly = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", base, "-m", "Remote only"}));
    git(repo, {"update-ref", "refs/remotes/origin/other", remoteOnly});
    const auto tagOnly = QString::fromUtf8(git(repo, {"commit-tree", tree, "-m", "Tag-only root"}));
    git(repo, {"update-ref", "refs/tags/isolated", tagOnly});
    const auto headBefore = git(repo, {"rev-parse", "HEAD"});
    const auto configBefore = git(repo, {"config", "--local", "--list", "-z"});
    QFile indexFile(repo.dir().filePath("index"));
    QVERIFY(indexFile.open(QIODevice::ReadOnly));
    const auto indexBefore = indexFile.readAll(); indexFile.close();

    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 900); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView();
    Test::refresh(view, false);
    auto commits = view->findChild<CommitList *>();
    QVERIFY(commits);
    QTRY_VERIFY(!commits->isLoading());
    drain(commits->model());
    const auto newest = find(commits->model(), local.last());
    const auto oldest = find(commits->model(), local.first());
    const auto shared = find(commits->model(), base);
    QVERIFY(newest.isValid() && oldest.isValid() && shared.isValid());
    QVERIFY(newest.data(CommitList::LocalOnlyRole).toBool());
    QVERIFY(oldest.data(CommitList::LocalOnlyRole).toBool());
    QVERIFY(!shared.data(CommitList::LocalOnlyRole).toBool());
    verifyPublication(find(commits->model(), remoteOnly), false);
    verifyPublication(find(commits->model(), tagOnly), false);
    QVERIFY(dot(newest).isValid());
    QCOMPARE(dot(newest), dot(oldest));
    QVERIFY(dot(newest) != dot(shared));
    QVERIFY(newest.data(Qt::ToolTipRole).toString().contains("known remote"));
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    screenshot(window, "publication-main.png");
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    screenshot(window, "publication-history.png");
    QVERIFY(find(commits->model(), local.last()).data(CommitList::LocalOnlyRole).toBool());

    CommitGraphPicker picker(repo);
    picker.resize(1100, 500);
    picker.setRoots({"refs/heads/main", "refs/remotes/origin/other", "refs/tags/isolated"});
    picker.show();
    QVERIFY(QTest::qWaitForWindowExposed(&picker));
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    auto graph = picker.findChild<QListView *>("CommitGraphView");
    QVERIFY(graph);
    while (graph->model()->canFetchMore({})) {
      graph->model()->fetchMore({});
      QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    }
    QVERIFY(find(graph->model(), local.first()).data(CommitList::LocalOnlyRole).toBool());
    QCOMPARE(dot(find(graph->model(), local.last())), dot(newest));
    verifyPublication(find(graph->model(), remoteOnly), false);
    auto filter = picker.findChild<QLineEdit *>("CommitGraphFilter");
    filter->setText("Local 42");
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading() && graph->model()->rowCount() == 1, 10000);
    QVERIFY(graph->model()->index(0, 0).data(CommitList::LocalOnlyRole).toBool());
    screenshot(&picker, "publication-picker.png");

    // A different cached remote also makes shared ancestors published.
    git(repo, {"update-ref", "refs/remotes/origin/backup", local[79]});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading());
    drain(commits->model());
    verifyPublication(find(commits->model(), local[41]), false);
    QVERIFY(find(commits->model(), local.last()).data(CommitList::LocalOnlyRole).toBool());
    picker.setRoots({"refs/heads/main"});
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading() && graph->model()->rowCount() == 1, 10000);
    verifyPublication(graph->model()->index(0, 0), false);
    QCOMPARE(git(repo, {"rev-parse", "HEAD"}), headBefore);
    QCOMPARE(git(repo, {"config", "--local", "--list", "-z"}), configBefore);
    QVERIFY(indexFile.open(QIODevice::ReadOnly));
    QCOMPARE(indexFile.readAll(), indexBefore);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("content\n"));
  }
};
TEST_MAIN(TestCommitPublication)

#include "CommitPublication.moc"
