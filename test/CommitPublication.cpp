// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/ReflogRecovery.h"
#include "ui/CommitGraphPicker.h"
#include "ui/CommitList.h"
#include "ui/ConfigKeys.h"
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
  void privateStashRecoveryRefsStayOutOfHistory() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    git(repo, {"-c", "commit.gpgsign=false", "commit", "--allow-empty", "-m", "Base"});
    git(repo, {"branch", "-M", "main"});
    git(repo, {"tag", "base-tag"});
    const QString base = QString::fromUtf8(git(repo, {"rev-parse", "HEAD"}));
    QFile file(repo.workdir().filePath("untracked.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("saved\n"), 6);
    file.close();
    git(repo, {"stash", "push", "-u", "-m", "Pull backup"});
    const QString stash = QString::fromUtf8(git(repo, {"rev-parse", "refs/stash"}));
    const QString indexParent = QString::fromUtf8(git(repo, {"rev-parse", "refs/stash^2"}));
    const QString untrackedParent = QString::fromUtf8(git(repo, {"rev-parse", "refs/stash^3"}));
    const QString anchor = "refs/git-manager/pull-stash/test";
    const QString shared = "refs/git-manager/pull-recovery/test";
    git(repo, {"update-ref", anchor, stash});
    git(repo, {"update-ref", shared, base});
    git(repo, {"stash", "drop"});
    QVERIFY(!repo.stashRef().isValid());
    QVERIFY(repo.appConfig().setValue(ConfigKeys::kRefsKey,
                                      static_cast<int>(CommitList::RefsFilter::AllRefs)));

    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 900);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto close = qScopeGuard([&] {
      if (window) window->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    });
    auto view = window->currentView();
    Test::refresh(view, false);
    auto commits = view->findChild<CommitList *>();
    QVERIFY(commits);
    for (const auto perspective : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(perspective);
      QTRY_VERIFY(!commits->isLoading());
      drain(commits->model());
      const auto visible = find(commits->model(), base);
      QVERIFY(visible.isValid());
      const auto labels = visible.data(CommitList::ReferenceLabelsRole).toStringList();
      QVERIFY(labels.contains("refs/heads/main"));
      QVERIFY(labels.contains("refs/tags/base-tag"));
      QVERIFY(!labels.contains(shared));
      for (const auto &hidden : {stash, indexParent, untrackedParent})
        QVERIFY(!find(commits->model(), hidden).isValid());
      QCoreApplication::processEvents();
      screenshot(window, perspective == RepoView::WorkingTreeLayout
                             ? "private-stash-main.png" : "private-stash-history.png");
    }
    QCOMPARE(repo.lookupRef(anchor).target().id().toString(), stash);
    const auto recovery = git::ReflogRecovery::inspect(repo.workdir().path());
    QVERIFY2(recovery.error.isEmpty(), qPrintable(recovery.error));
    bool found = false;
    for (const auto &entry : recovery.entries)
      if (entry.privateRef == anchor && entry.oid == stash && entry.available)
        found = true;
    QVERIFY(found);
  }
  void unpublishedBranchesWithoutUpstreamAndOutsideActivePair() {
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    QFile file(repo.workdir().filePath("sample.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("base\n"); file.close();
    git(repo, {"add", "sample.txt"});
    git(repo, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    git(repo, {"branch", "-M", "main"});
    const auto base = QString::fromUtf8(git(repo, {"rev-parse", "HEAD"}));
    const auto tree = QString::fromUtf8(git(repo, {"rev-parse", "HEAD^{tree}"}));
    const auto active = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", base, "-m", "Active unpublished"}));
    const auto other = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", base, "-m", "Other unpublished"}));
    git(repo, {"update-ref", "refs/heads/main", active});
    git(repo, {"update-ref", "refs/heads/feature/other", other});
    git(repo, {"remote", "add", "origin", repo.workdir().filePath("offline.git")});
    git(repo, {"update-ref", "refs/remotes/origin/main", base});
    // Neither local branch has an upstream. Cached remote reachability still
    // distinguishes unpublished local commits from the shared base.
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 900); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView(); Test::refresh(view, false);
    auto commits = view->findChild<CommitList *>(); QVERIFY(commits);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), active), true);
    verifyPublication(find(commits->model(), other), true);
    verifyPublication(find(commits->model(), base), false);
    QCOMPARE(dot(find(commits->model(), other)), QColor(226, 137, 55));
    screenshot(window, "publication-without-upstream.png");
    // Adding an active pair must retain unpublished work outside that pair.
    git(repo, {"config", "branch.main.remote", "origin"});
    git(repo, {"config", "branch.main.merge", "refs/heads/main"});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), other), true);
    // A new unrelated cached remote tip invalidates the global classification.
    git(repo, {"update-ref", "refs/remotes/origin/other", other});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), other), false);
    verifyPublication(find(commits->model(), active), true);
    git(repo, {"update-ref", "-d", "refs/remotes/origin/other"});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), other), true);
    // Reconfigure the upstream without moving any refs. Incoming remains green
    // even for a local upstream also eligible for unpublished orange.
    git(repo, {"config", "branch.main.remote", "."});
    git(repo, {"config", "branch.main.merge", "refs/heads/feature/other"});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    const auto incoming = find(commits->model(), other);
    verifyPublication(incoming, false);
    QVERIFY(incoming.data(CommitList::UpstreamOnlyRole).toBool());
    QCOMPARE(dot(incoming), QColor(57, 158, 92));
    QCOMPARE(git(repo, {"rev-parse", "HEAD"}), active.toUtf8());
    QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("base\n"));
  }
  void deepeningWithoutRefMovesInvalidatesPublicationCache() {
    Test::ScratchRepository sourceScratch, targetScratch;
    const git::Repository source = sourceScratch;
    git::Repository repo = targetScratch;
    QFile file(source.workdir().filePath("sample.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("base\n"); file.close();
    git(source, {"add", "sample.txt"});
    git(source, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
    git(source, {"branch", "-M", "main"});
    const auto base = QString::fromUtf8(git(source, {"rev-parse", "HEAD"}));
    const auto tree = QString::fromUtf8(git(source, {"rev-parse", "HEAD^{tree}"}));
    const auto middle = QString::fromUtf8(git(source, {"commit-tree", tree, "-p", base, "-m", "Newly revealed outgoing"}));
    const auto tip = QString::fromUtf8(git(source, {"commit-tree", tree, "-p", middle, "-m", "Shallow outgoing tip"}));
    git(source, {"update-ref", "refs/heads/main", tip});
    git(source, {"branch", "base", base});
    git(repo, {"remote", "add", "origin", "file://" + source.workdir().path()});
    git(repo, {"fetch", "--depth=1", "origin", "+refs/heads/main:refs/remotes/origin/main", "+refs/heads/base:refs/remotes/origin/base"});
    git(repo, {"checkout", "-B", "main", "refs/remotes/origin/main"});
    git(repo, {"config", "branch.main.remote", "origin"});
    git(repo, {"config", "branch.main.merge", "refs/heads/base"});
    // Open the completed shallow fixture as the application opens a clone.
    // The ScratchRepository handle predates the native Fetch's shallow file.
    repo = git::Repository::open(repo.workdir().path());
    QVERIFY(repo.isValid());
    const auto refs = git(repo, {"show-ref"});
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 900); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView(); Test::refresh(view, false);
    auto commits = view->findChild<CommitList *>(); QVERIFY(commits);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), tip), true);
    QVERIFY(!find(commits->model(), middle).isValid());
    git(repo, {"fetch", "--deepen=2", "origin", "+refs/heads/main:refs/remotes/origin/main"});
    QCOMPARE(git(repo, {"show-ref"}), refs);
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    verifyPublication(find(commits->model(), middle), true);
    verifyPublication(find(commits->model(), base), false);
    const auto retained = find(commits->model(), middle).data(CommitList::CommitRole).value<git::Commit>();
    // A second boundary refresh replaces the reader while Details may still
    // hold a Commit from the first reader, without having promoted repo().
    QFile boundary(repo.dir().filePath("shallow"));
    QVERIFY(boundary.open(QIODevice::WriteOnly));
    QCOMPARE(boundary.write(base.toUtf8() + '\n'), qint64(base.size() + 1));
    boundary.close();
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    QCOMPARE(retained.repo().lookupCommit(tip).id().toString(), tip);
    QCOMPARE(retained.parents().first().id().toString(), base);
  }
  void activeUpstreamDifference_data() {
    QTest::addColumn<int>("scenario");
    QTest::newRow("same-tip") << 0;
    QTest::newRow("outgoing") << 1;
    QTest::newRow("incoming") << 2;
    QTest::newRow("diverged") << 3;
  }
  void activeUpstreamDifference() {
    QFETCH(int, scenario);
    Test::ScratchRepository scratch;
    const git::Repository repo = scratch;
    QFile file(repo.workdir().filePath("sample.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("base\n"); file.close();
    git(repo, {"add", "sample.txt"});
    git(repo, {"-c", "commit.gpgsign=false", "commit", "-m", "Shared base"});
    git(repo, {"branch", "-M", "main"});
    const auto base = QString::fromUtf8(git(repo, {"rev-parse", "HEAD"}));
    const auto tree = QString::fromUtf8(git(repo, {"rev-parse", "HEAD^{tree}"}));
    const auto outgoing = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", base, "-m", "Outgoing"}));
    const auto incoming = QString::fromUtf8(git(repo, {"commit-tree", tree, "-p", base, "-m", "Incoming"}));
    const auto localTip = scenario == 1 || scenario == 3 ? outgoing : base;
    const auto remoteTip = scenario == 2 || scenario == 3 ? incoming : base;
    git(repo, {"update-ref", "refs/heads/main", localTip});
    git(repo, {"remote", "add", "origin", repo.workdir().filePath("offline.git")});
    git(repo, {"config", "branch.main.remote", "origin"});
    git(repo, {"config", "branch.main.merge", "refs/heads/main"});
    git(repo, {"update-ref", "refs/remotes/origin/main", remoteTip});
    // This unrelated remote already contains outgoing work. It cannot override
    // the active branch's configured upstream classification.
    git(repo, {"update-ref", "refs/remotes/origin/backup", outgoing});
    git(repo, {"update-ref", "refs/heads/other", incoming});
    git(repo, {"update-ref", "refs/heads/reviewed", localTip});
    git(repo, {"tag", "base-tag", base});
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 900); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto close = qScopeGuard([&] { if (window) window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); });
    auto view = window->currentView();
    Test::refresh(view, false);
    auto commits = view->findChild<CommitList *>(); QVERIFY(commits);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    for (const auto perspective : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(perspective);
      const auto local = find(commits->model(), localTip);
      const auto remote = find(commits->model(), remoteTip);
      QVERIFY(local.isValid() && remote.isValid());
      QCOMPARE(local.data(CommitList::LocalOnlyRole).toBool(), scenario == 1 || scenario == 3);
      QCOMPARE(remote.data(CommitList::UpstreamOnlyRole).toBool(), scenario == 2 || scenario == 3);
      QVERIFY(local.data(CommitList::ReferenceLabelsRole).toStringList().contains("refs/heads/main"));
      QVERIFY(remote.data(CommitList::ReferenceLabelsRole).toStringList().contains("refs/remotes/origin/main"));
      const auto shared = find(commits->model(), base); QVERIFY(shared.isValid());
      QVERIFY(!shared.data(CommitList::LocalOnlyRole).toBool());
      QVERIFY(!shared.data(CommitList::UpstreamOnlyRole).toBool());
      QVERIFY(shared.data(CommitList::ReferenceLabelsRole).toStringList().contains("refs/tags/base-tag"));
      if (scenario == 1 || scenario == 3) QCOMPARE(dot(local), QColor(226, 137, 55));
      if (scenario == 2 || scenario == 3) QCOMPARE(dot(remote), QColor(57, 158, 92));
    }
    commits->setReference(repo.lookupRef("refs/heads/reviewed"));
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    QCOMPARE(find(commits->model(), localTip).data(CommitList::LocalOnlyRole).toBool(), scenario == 1 || scenario == 3);
    commits->setReference(repo.head());
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    // A fetch-like ref update converges the two active tips and invalidates
    // the cached graph classification without moving the local branch.
    git(repo, {"update-ref", "refs/remotes/origin/main", localTip});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading()); drain(commits->model());
    const auto converged = find(commits->model(), localTip);
    QVERIFY(converged.isValid());
    QVERIFY(!converged.data(CommitList::LocalOnlyRole).toBool());
    QVERIFY(!converged.data(CommitList::UpstreamOnlyRole).toBool());
    const auto labels = converged.data(CommitList::ReferenceLabelsRole).toStringList();
    QVERIFY(labels.contains("refs/heads/main"));
    QVERIFY(labels.contains("refs/remotes/origin/main"));
    QCOMPARE(git(repo, {"rev-parse", "HEAD"}), localTip.toUtf8());
    QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), QByteArray("base\n"));
  }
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
    git(repo, {"config", "branch.main.remote", "origin"});
    git(repo, {"config", "branch.main.merge", "refs/heads/main"});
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
    QVERIFY(newest.data(Qt::ToolTipRole).toString().contains("active local branch"));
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

    // An unrelated remote ref must not hide outgoing commits of main/origin/main.
    git(repo, {"update-ref", "refs/remotes/origin/backup", local[79]});
    Test::refresh(view, false);
    QTRY_VERIFY(!commits->isLoading());
    drain(commits->model());
    verifyPublication(find(commits->model(), local[41]), true);
    QVERIFY(find(commits->model(), local.last()).data(CommitList::LocalOnlyRole).toBool());
    picker.setRoots({"refs/heads/main"});
    QTRY_VERIFY_WITH_TIMEOUT(!picker.isLoading() && graph->model()->rowCount() == 1, 10000);
    verifyPublication(graph->model()->index(0, 0), true);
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
