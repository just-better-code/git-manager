// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include <git2/merge.h>
#include "git/AnnotatedCommit.h"
#include "ui/CommitGraphPicker.h"
#include "ui/CommitList.h"
#include <QDialog>
#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

class TestCommitGraphPicker : public QObject {
  Q_OBJECT
  struct Fixture { QString base, middle, main, feature, remote, tag; };
  static QByteArray git(const git::Repository &repo, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", repo.workdir().path()} + args);
    if (!process.waitForFinished() || process.exitCode())
      qFatal("Fixture git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static Fixture prepare(const git::Repository &repo) {
    auto commit = [&repo](const QByteArray &text, const QString &subject, bool ada = false) {
      QFile file(repo.workdir().filePath("sample.txt"));
      if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) qFatal("Fixture write failed");
      file.close();
      git(repo, {"add", "sample.txt"});
      QStringList args{"-c", "commit.gpgsign=false", "commit", "-m", subject};
      if (ada) args << "--author" << "Ada Lovelace <ada@example.test>";
      git(repo, args);
      return QString::fromUtf8(git(repo, {"rev-parse", "HEAD"})).trimmed();
    };
    Fixture fixture;
    fixture.base = commit("base\n", "Shared foundation");
    git(repo, {"branch", "-M", "main"});
    git(repo, {"checkout", "-b", "feature/alpha"});
    fixture.feature = commit("feature\n", "Alpha feature", true);
    fixture.remote = commit("remote advance\n", "Remote advance");
    git(repo, {"checkout", "main"});
    fixture.middle = commit("main middle\n", "Historical middle commit");
    fixture.main = commit("main latest\n", "Main update");
    git(repo, {"update-ref", "refs/heads/feature/alpha", fixture.feature});
    git(repo, {"remote", "add", "origin", repo.workdir().filePath("unused-remote.git")});
    git(repo, {"update-ref", "refs/remotes/origin/feature/alpha", fixture.remote});
    git(repo, {"branch", "--set-upstream-to=origin/feature/alpha", "feature/alpha"});
    git(repo, {"checkout", "--orphan", "isolated"});
    fixture.tag = commit("isolated\n", "Tagged isolated root");
    git(repo, {"tag", "isolated-tag"});
    git(repo, {"checkout", "main"});
    git(repo, {"branch", "-D", "isolated"});
    return fixture;
  }
  static QStringList ids(QListView *view) {
    QStringList result;
    for (int row = 0; row < view->model()->rowCount(); ++row)
      result << view->model()->index(row, 0).data(CommitList::CommitRole).value<git::Commit>().id().toString();
    return result;
  }
private slots:
  void exportedGraphTargetAndAnnotationOutlivePrivateReaders() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    const auto fixture = prepare(repo);
    auto picker = new CommitGraphPicker(repo);
    picker->resize(1100, 520); picker->show();
    QVERIFY(QTest::qWaitForWindowExposed(picker));
    QTRY_VERIFY_WITH_TIMEOUT(!picker->isLoading(), 10000);
    auto graph = picker->findChild<QListView *>("CommitGraphView");
    const auto row = ids(graph).indexOf(fixture.feature); QVERIFY(row >= 0);
    graph->setCurrentIndex(graph->model()->index(row, 0));
    const auto target = picker->target();
    QCOMPARE(target.repo().notifier(), repo.notifier());
    auto annotation = target.annotatedCommit();
    delete picker;
    QCOMPARE(annotation.commit().id().toString(), fixture.feature);
    QVERIFY(annotation.analysis() & GIT_MERGE_ANALYSIS_NORMAL);
    git::AnnotatedCommit escaped;
    {
      const auto reader = git::Repository::open(repo.workdir().path());
      escaped = reader.lookupCommit(fixture.feature).annotatedCommit();
    }
    QList<QByteArray> churn;
    for (int i = 0; i < 1000; ++i) churn << QByteArray(256, char(i));
    QCOMPARE(escaped.commit().id().toString(), fixture.feature);
    QVERIFY(escaped.analysis() & GIT_MERGE_ANALYSIS_NORMAL);
  }
  void explicitHistoricalCommitLoadsLaterPagesWithoutFilteringContext() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    const auto fixture = prepare(repo);
    scratch->index().read();
    for (int i = 0; i < 80; ++i) {
      QFile file(repo.workdir().filePath("sample.txt"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      const auto bytes = QByteArray::number(i) + '\n';
      QCOMPARE(file.write(bytes), bytes.size());
      file.close();
      scratch->index().setStaged({"sample.txt"}, true);
      QVERIFY(scratch->commit(QString("History page %1").arg(i)));
    }
    CommitGraphPicker picker(repo);
    picker.resize(1100, 520);
    picker.show();
    QVERIFY(QTest::qWaitForWindowExposed(&picker));
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    auto graph = picker.findChild<QListView *>("CommitGraphView");
    QVERIFY(!ids(graph).contains(fixture.middle));
    picker.setCommit(repo.lookupCommit(fixture.middle));
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QCOMPARE(picker.target().id().toString(), fixture.middle);
    QCOMPARE(graph->currentIndex().data(CommitList::CommitRole).value<git::Commit>().id().toString(), fixture.middle);
    QVERIFY(graph->model()->rowCount() > 65);
    QVERIFY(picker.findChild<QLineEdit *>("CommitGraphFilter")->text().isEmpty());
  }
  void rootsTrackingAndGroupedSelectionControlReachability() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    const auto fixture = prepare(repo);
    const auto head = git(repo, {"rev-parse", "HEAD"});
    const auto index = read(repo.dir().filePath("index"));
    const auto working = read(repo.workdir().filePath("sample.txt"));
    const auto config = git(repo, {"config", "--local", "--list", "-z"});
    CommitGraphPicker picker(repo);
    picker.resize(1100, 520);
    picker.setIncludeTrackedRemoteBranches(false);
    picker.setRoots({"refs/heads/feature/alpha"});
    picker.show();
    QVERIFY(QTest::qWaitForWindowExposed(&picker));
    auto graph = picker.findChild<QListView *>("CommitGraphView");
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QCOMPARE(ids(graph).size(), 2);
    QVERIFY(ids(graph).contains(fixture.base));
    QVERIFY(ids(graph).contains(fixture.feature));
    QVERIFY(!ids(graph).contains(fixture.remote));
    QVERIFY(!picker.target().isValid());
    picker.setIncludeTrackedRemoteBranches(true);
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QVERIFY(ids(graph).contains(fixture.remote));
    QVERIFY(!ids(graph).contains(fixture.main));
    picker.setRoots({"refs/tags/isolated-tag"});
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QCOMPARE(ids(graph), QStringList{fixture.tag});
    picker.setIncludeTrackedRemoteBranches(false);
    picker.setRoots({"refs/heads/main"});
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    auto roots = picker.findChild<QTreeWidget *>("CommitGraphRoots");
    QTreeWidgetItem *feature = nullptr;
    for (QTreeWidgetItemIterator it(roots); *it; ++it)
      if ((*it)->data(0, Qt::UserRole).toString() == "refs/heads/feature/alpha") feature = *it;
    QVERIFY(feature);
    feature->setCheckState(0, Qt::Checked);
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QVERIFY(ids(graph).contains(fixture.main));
    QVERIFY(ids(graph).contains(fixture.feature));
    QVERIFY(!ids(graph).contains(fixture.tag));
    bool multipleColumns = false;
    for (int row = 0; row < graph->model()->rowCount(); ++row) {
      const auto index = graph->model()->index(row, 0);
      QVERIFY(index.data(CommitList::CommitRole).value<git::Commit>().isValid());
      QVERIFY(!index.data(CommitList::DiffRole).isValid());
      multipleColumns |= index.data(CommitList::GraphRole).toList().size() > 1;
    }
    QVERIFY(multipleColumns);
    QCOMPARE(graph->contextMenuPolicy(), Qt::NoContextMenu);
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(picker.grab().save(QDir(shots).filePath("commit-graph-picker.png")));
      picker.findChild<QPushButton *>("CommitGraphBranches")->click();
      auto dialog = picker.findChild<QDialog *>("CommitGraphBranchesDialog");
      QVERIFY(dialog->isVisible());
      QVERIFY(dialog->grab().save(QDir(shots).filePath("commit-graph-roots.png")));
      dialog->close();
    }
    QCOMPARE(git(repo, {"rev-parse", "HEAD"}), head);
    QCOMPARE(read(repo.dir().filePath("index")), index);
    QCOMPARE(read(repo.workdir().filePath("sample.txt")), working);
    QCOMPARE(git(repo, {"config", "--local", "--list", "-z"}), config);
  }
  void filtersAndExplicitTargetsSelectRealCommitsWithoutDiffs() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    const auto fixture = prepare(repo);
    CommitGraphPicker picker(repo);
    picker.resize(1100, 520);
    picker.show();
    QVERIFY(QTest::qWaitForWindowExposed(&picker));
    auto graph = picker.findChild<QListView *>("CommitGraphView");
    auto filter = picker.findChild<QLineEdit *>("CommitGraphFilter");
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    for (const auto &query : {QString("Remote advance"), QString("ada@example.test"), fixture.main.left(10)}) {
      filter->setText(query);
      QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
      QCOMPARE(graph->model()->rowCount(), 1);
      const auto expected = query.startsWith("Remote") ? fixture.remote : query.startsWith("ada") ? fixture.feature : fixture.main;
      QCOMPARE(ids(graph), QStringList{expected});
      const auto columns = graph->model()->index(0, 0).data(CommitList::GraphRole).toList();
      QCOMPARE(columns.size(), 1);
      QCOMPARE(columns.first().toList().size(), 1);
    }
    filter->clear();
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    const int row = ids(graph).indexOf(fixture.middle);
    QVERIFY(row >= 0);
    const auto historical = graph->model()->index(row, 0);
    graph->scrollTo(historical);
    QTest::mouseClick(graph->viewport(), Qt::LeftButton, Qt::NoModifier, graph->visualRect(historical).center());
    QCOMPARE(picker.target().id().toString(), fixture.middle);
    QVERIFY(!picker.reference().isValid());
    picker.setReference(repo.lookupRef("refs/heads/feature/alpha"));
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QCOMPARE(picker.target().id().toString(), fixture.feature);
    QCOMPARE(picker.reference().qualifiedName(), QString("refs/heads/feature/alpha"));
    picker.setCommit(repo.lookupCommit(fixture.middle));
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading(), 10000);
    QCOMPARE(picker.target().id().toString(), fixture.middle);
    QVERIFY(!picker.reference().isValid());
    QVERIFY(filter->text().isEmpty());
    QVERIFY(graph->model()->rowCount() > 1);
    auto input = picker.findChild<QLineEdit *>("CommitGraphTarget");
    input->setText("isolated-tag");
    picker.findChild<QPushButton *>("CommitGraphResolve")->click();
    QCOMPARE(picker.target().id().toString(), fixture.tag);
    QCOMPARE(picker.reference().qualifiedName(), QString("refs/tags/isolated-tag"));
    input->setText("no-such-reference");
    picker.findChild<QPushButton *>("CommitGraphResolve")->click();
    QVERIFY(!picker.target().isValid());
  }
};
TEST_MAIN(TestCommitGraphPicker)
#include "CommitGraphPicker.moc"
