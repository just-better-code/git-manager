// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/SubtreeDiscovery.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ReferenceWidget.h"
#include "ui/ReferenceModel.h"
#include "ui/SubtreeDialog.h"
#include "ui/CommitList.h"
#include "ui/Icons.h"
#include "watcher/RepositoryWatcher.h"
#include <QAbstractItemModelTester>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QFile>
#include <QLineEdit>
#include <QMenu>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QComboBox>

class TestSubtreeNavigation : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process; auto env = QProcessEnvironment::systemEnvironment(); env.insert("GIT_OPTIONAL_LOCKS", "0");
    process.setProcessEnvironment(env); process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  struct Fixture {
    Test::ScratchRepository repo, library;
    QTemporaryDir storage;
    QString root, bare, prefix = "vendor/lib.foo", libraryRoot, tip;
    QPointer<MainWindow> window;
    Fixture(bool localBranch = true, bool squash = false) {
      root = repo->workdir().path(); const auto source = library->workdir().path();
      for (const auto &path : {root, source}) git(path, {"symbolic-ref", "HEAD", "refs/heads/main"});
      write(QDir(root).filePath("app.txt"), "application\r\nlast"); git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Application"});
      write(QDir(source).filePath("lib.txt"), "library base\n"); git(source, {"add", "."});
      git(source, {"-c", "commit.gpgsign=false", "commit", "-m", "Library root"});
      libraryRoot = QString::fromLatin1(git(source, {"rev-parse", "HEAD"}));
      write(QDir(source).filePath("lib.txt"), "library tip\n"); git(source, {"add", "."});
      git(source, {"-c", "commit.gpgsign=false", "commit", "-m", "Library tip"});
      tip = QString::fromLatin1(git(source, {"rev-parse", "HEAD"})); bare = storage.filePath("library.git");
      git(storage.path(), {"clone", "--bare", source, bare}); git(root, {"remote", "add", "vendor", bare});
      QStringList args{"-c", "commit.gpgsign=false", "subtree", "add", "--prefix=" + prefix}; if (squash) args << "--squash";
      git(root, args + QStringList{"vendor", "main"}); git(root, {"fetch", "vendor"});
      if (localBranch) git(root, {"subtree", "split", "--prefix=" + prefix, "--branch=split/library"});
      repo->appConfig().setValue("autofetch.enable", false);
    }
    ~Fixture() { close(); }
    void close() { if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); } }
    RepoView *open() {
      window = new MainWindow(repo); window->resize(1500, 1000); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window did not open");
      auto view = window->currentView(); Test::refresh(view, false); return view;
    }
  };
  static QModelIndex find(ReferenceView *tree, int role, const QString &text) {
    return tree->model()->match(tree->model()->index(0, 0), role, text, 1, Qt::MatchFixedString | Qt::MatchRecursive).value(0);
  }
  static bool graphHasRoot(CommitList *list) {
    for (int row = 0; row < list->model()->rowCount(); ++row)
      if (list->model()->index(row, 0).data(CommitList::SubtreeRootRole).toBool()) return true;
    return false;
  }
private slots:
  void nativeImportsMoveGenuineBranchFilterAndMarkGraph_data() {
    QTest::addColumn<bool>("squash"); QTest::newRow("full history") << false; QTest::newRow("squash synthetic root") << true;
  }
  void nativeImportsMoveGenuineBranchFilterAndMarkGraph() {
    QFETCH(bool, squash); Fixture f(true, squash);
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = read(f.repo->dir().filePath("index"));
    const auto config = read(f.repo->dir().filePath("config"));
    auto view = f.open(); auto tree = view->navigationWidget()->findChild<ReferenceView *>(); QVERIFY(tree);
    auto widget = qobject_cast<ReferenceWidget *>(tree->parentWidget()); QVERIFY(widget);
    QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
    QTRY_VERIFY_WITH_TIMEOUT(find(tree, ReferenceView::SubtreePrefixRole, f.prefix).isValid(), 15000);
    auto subtree = find(tree, ReferenceView::SubtreePrefixRole, f.prefix);
    QCOMPARE(subtree.parent().data(Qt::EditRole).toString(), QString(":subtrees"));
    QCOMPARE(subtree.data(Qt::UserRole).value<git::Reference>().qualifiedName(), QString("refs/heads/split/library"));
    QCOMPARE(tree->model()->match(tree->model()->index(0, 0), ReferenceView::QualifiedNameRole, "refs/heads/split/library", -1, Qt::MatchFixedString | Qt::MatchRecursive).size(), 1);
    const auto remote = find(tree, ReferenceView::QualifiedNameRole, "refs/remotes/vendor/main"); QVERIFY(remote.isValid());
    QCOMPARE(remote.data(ReferenceView::SubtreeRecordRole).value<git::SubtreeWorkflow::Record>().prefix, f.prefix);
    QCOMPARE(remote.data(Qt::DecorationRole).value<QIcon>().pixmap(16).toImage(), Icons::get("folder-open").pixmap(16).toImage());
    tree->setCurrentIndex(subtree); QCOMPARE(widget->currentSubtree().prefix, f.prefix);
    QCOMPARE(tree->currentReference().qualifiedName(), QString("refs/heads/split/library"));
    auto field = tree->findChild<QLineEdit *>(); QVERIFY(field); field->setText("VENDOR/LIB.FOO");
    QVERIFY(find(tree, ReferenceView::SubtreePrefixRole, f.prefix).isValid()); QVERIFY(find(tree, ReferenceView::QualifiedNameRole, "refs/remotes/vendor/main").isValid());
    field->setText("main"); QVERIFY(find(tree, ReferenceView::QualifiedNameRole, "refs/heads/main").isValid()); field->clear();
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout); QTRY_VERIFY_WITH_TIMEOUT(graphHasRoot(view->findChild<CommitList *>("CommitGraph")), 15000);
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QVERIFY(QDir().mkpath(shots)); QCoreApplication::processEvents();
        QVERIFY(f.window->grab().save(QDir(shots).filePath(QString("subtree-%1-%2.png")
            .arg(squash ? "squash" : "full", layout == RepoView::HistoryLayout ? "history" : "main"))));
      }
      QVERIFY(find(tree, ReferenceView::SubtreePrefixRole, f.prefix).isValid());
    }
    tree->setCurrentIndex(find(tree, ReferenceView::SubtreePrefixRole, f.prefix));
    auto source = qobject_cast<ReferenceModel *>(qobject_cast<QSortFilterProxyModel *>(tree->model())->sourceModel()); QVERIFY(source);
    QSignalSpy roots(widget, &ReferenceWidget::subtreeRootsChanged); source->update(); source->update();
    QTRY_VERIFY_WITH_TIMEOUT(!roots.isEmpty(), 15000); QCOMPARE(widget->currentSubtree().prefix, f.prefix);
    QCOMPARE(tree->currentReference().qualifiedName(), QString("refs/heads/split/library"));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(f.repo->dir().filePath("index")), index); QCOMPARE(read(f.repo->dir().filePath("config")), config);
    tree->setCurrentIndex(find(tree, ReferenceView::QualifiedNameRole, "refs/heads/main"));
    const auto historical = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD^1"}));
    view->selectCommit(f.repo->lookupCommit(historical), "app.txt");
    QTRY_VERIFY_WITH_TIMEOUT(view->commits().size() == 1 && view->commits().first().id().toString() == historical, 10000);
    QSignalSpy navigationChanges(widget, &ReferenceWidget::referenceChanged);
    const int metadataBefore = roots.size(); source->update();
    QTRY_VERIFY_WITH_TIMEOUT(roots.size() > metadataBefore, 15000);
    QVERIFY(navigationChanges.isEmpty());
    QCOMPARE(view->commits().size(), 1); QCOMPARE(view->commits().first().id().toString(), historical);
    for (int i = 0; i < 2; ++i) {
      write(QDir(f.root).filePath("app.txt"), "stash variant " + QByteArray::number(i) + '\n');
      git(f.root, {"stash", "push", "-m", "Navigation stash " + QString::number(i)});
    }
    const auto older = QString::fromLatin1(git(f.root, {"rev-parse", "stash@{1}"}));
    emit f.repo->notifier()->referenceUpdated(f.repo->stashRef());
    QTRY_VERIFY_WITH_TIMEOUT(find(tree, ReferenceView::StashIdRole, older).isValid(), 10000);
    tree->setCurrentIndex(find(tree, ReferenceView::StashIdRole, older));
    const int before = roots.size(); source->update();
    QTRY_VERIFY_WITH_TIMEOUT(roots.size() > before, 15000);
    QCOMPARE(tree->currentIndex().data(ReferenceView::StashIdRole).toString(), older);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    f.close(); view = f.open(); tree = view->navigationWidget()->findChild<ReferenceView *>();
    QTRY_VERIFY_WITH_TIMEOUT(find(tree, ReferenceView::SubtreePrefixRole, f.prefix).isValid(), 15000);
  }
  void purePrefixContextTargetsExactRecordWithoutCheckout() {
    Fixture f(false); auto view = f.open(); auto tree = view->navigationWidget()->findChild<ReferenceView *>();
    auto widget = qobject_cast<ReferenceWidget *>(tree->parentWidget()); QVERIFY(widget);
    QTRY_VERIFY_WITH_TIMEOUT(find(tree, ReferenceView::SubtreePrefixRole, f.prefix).isValid(), 15000);
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = read(f.repo->dir().filePath("index"));
    const auto config = read(f.repo->dir().filePath("config"));
    auto subtree = find(tree, ReferenceView::SubtreePrefixRole, f.prefix); QVERIFY(!subtree.data(Qt::UserRole).isValid()); QVERIFY(subtree.flags() & Qt::ItemIsSelectable);
    QSignalSpy selected(widget, &ReferenceWidget::subtreeSelected), references(widget, &ReferenceWidget::referenceChanged);
    tree->setCurrentIndex(subtree); QVERIFY(!selected.isEmpty()); QVERIFY(references.isEmpty()); QCOMPARE(widget->currentSubtree().prefix, f.prefix);
    tree->scrollTo(subtree); QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(subtree).center());
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QSignalSpy operations(widget, &ReferenceWidget::subtreeOperationRequested);
    for (const auto &name : {"subtree.pull", "subtree.split", "subtree.push"}) {
      subtree = find(tree, ReferenceView::SubtreePrefixRole, f.prefix); tree->scrollTo(subtree); const auto pos = tree->visualRect(subtree).center(); bool triggered = false;
      QTimer::singleShot(0, tree, [&triggered, name] {
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto action : menu->actions()) if (action->objectName() == name) { action->trigger(); triggered = true; break; }
        menu->close();
      });
      QContextMenuEvent event(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos)); QApplication::sendEvent(tree->viewport(), &event);
      QVERIFY(triggered); const auto record = operations.last()[1].value<git::SubtreeWorkflow::Record>(); QCOMPARE(record.prefix, f.prefix); QCOMPARE(record.remote, QString("vendor")); QCOMPARE(record.branch, QString("main"));
      QPointer<SubtreeDialog> dialog = view->findChild<SubtreeDialog *>(); QVERIFY(dialog); QCOMPARE(dialog->findChild<QComboBox *>("SubtreePrefix")->currentText(), f.prefix);
      dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(!dialog);
    }
    auto source = qobject_cast<ReferenceModel *>(qobject_cast<QSortFilterProxyModel *>(tree->model())->sourceModel()); QSignalSpy roots(widget, &ReferenceWidget::subtreeRootsChanged);
    source->update(); QTRY_VERIFY_WITH_TIMEOUT(!roots.isEmpty(), 15000); QCOMPARE(widget->currentSubtree().prefix, f.prefix);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(f.repo->dir().filePath("index")), index); QCOMPARE(read(f.repo->dir().filePath("config")), config);
  }
  void discoveryCacheAmbiguityCancellationAndShallowRoots() {
    qRegisterMetaType<git::Reference>("Reference");
    Fixture f(false);
    auto discovery = git::SubtreeDiscovery::read(f.root); QVERIFY2(discovery.error.isEmpty(), qPrintable(discovery.error)); QCOMPARE(discovery.records.size(), 1);
    QVERIFY(discovery.records.first().localBranch.isEmpty()); QVERIFY(discovery.rootCommits.contains(f.libraryRoot));
    QVERIFY(git::SubtreeDiscovery::cached(f.root).cacheHit);
    git(f.root, {"branch", "one", f.tip}); git(f.root, {"branch", "two", f.tip});
    discovery = git::SubtreeDiscovery::read(f.root); QVERIFY(!discovery.cacheHit); QVERIFY(discovery.records.first().localBranch.isEmpty()); QVERIFY(!discovery.refs.contains("refs/heads/one")); QVERIFY(!discovery.refs.contains("refs/heads/two"));
    const auto key = "gitmanager.subtree-" + QString::fromLatin1(QCryptographicHash::hash(f.prefix.toUtf8(), QCryptographicHash::Sha256).toHex());
    git(f.root, {"config", key + ".path", f.prefix}); git(f.root, {"config", key + ".localbranch", "one"});
    discovery = git::SubtreeDiscovery::read(f.root); QVERIFY(!discovery.cacheHit); QCOMPARE(discovery.refs.value("refs/heads/one").size(), 1); QVERIFY(!discovery.refs.contains("refs/heads/two"));
    ReferenceWidget watched(f.repo); watched.setPersistent(true);
    auto watcher = RepositoryWatcher::create(f.repo, &watched); watcher->setDebounceInterval(50); watcher->cancelPendingNotification();
    QSignalSpy updated(f.repo->notifier(), &git::RepositoryNotifier::referenceUpdated), roots(&watched, &ReferenceWidget::subtreeRootsChanged);
    QTRY_VERIFY_WITH_TIMEOUT(!roots.isEmpty(), 10000);
    const auto initialHead = git(f.root, {"rev-parse", "HEAD"}), initialRefs = git(f.root, {"show-ref"});
    int referencesBefore = updated.size(), rootsBefore = roots.size();
    const auto shallow = f.repo->dir().filePath("shallow"); write(shallow, f.tip.toLatin1() + '\n');
    QTRY_VERIFY_WITH_TIMEOUT(updated.size() > referencesBefore, 10000); QTRY_VERIFY_WITH_TIMEOUT(roots.size() > rootsBefore, 10000);
    QVERIFY(!roots.last()[0].value<QSet<QString>>().contains(f.tip)); QVERIFY(!roots.last()[0].value<QSet<QString>>().contains(f.libraryRoot));
    discovery = git::SubtreeDiscovery::read(f.root); QVERIFY(!discovery.rootCommits.contains(f.tip)); QVERIFY(!discovery.rootCommits.contains(f.libraryRoot));
    referencesBefore = updated.size(); rootsBefore = roots.size(); QVERIFY(QFile::remove(shallow));
    QTRY_VERIFY_WITH_TIMEOUT(updated.size() > referencesBefore, 10000); QTRY_VERIFY_WITH_TIMEOUT(roots.size() > rootsBefore, 10000);
    QVERIFY(roots.last()[0].value<QSet<QString>>().contains(f.libraryRoot));
    discovery = git::SubtreeDiscovery::read(f.root); QVERIFY(discovery.rootCommits.contains(f.libraryRoot));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), initialHead); QCOMPARE(git(f.root, {"show-ref"}), initialRefs);
    auto cancel = std::make_shared<std::atomic_bool>(true); QVERIFY(git::SubtreeDiscovery::read(f.root, cancel).canceled);
    const auto head = git(f.root, {"rev-parse", "HEAD"}), index = read(f.repo->dir().filePath("index"));
    for (int i = 0; i < 3; ++i) { auto widget = new ReferenceWidget(f.repo); widget->setPersistent(true); delete widget; }
    QTest::qWait(100); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(f.repo->dir().filePath("index")), index);
    ReferenceView popup(f.repo, ReferenceView::AllRefs, true); QVERIFY(popup.isPopup()); QVERIFY(!find(&popup, ReferenceView::SubtreePrefixRole, f.prefix).isValid());
  }
};
TEST_MAIN(TestSubtreeNavigation)
#include "SubtreeNavigation.moc"
