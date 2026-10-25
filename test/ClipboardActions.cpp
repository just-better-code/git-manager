// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/CommitList.h"
#include "ui/MainWindow.h"
#include "ui/MenuBar.h"
#include "ui/ReferenceView.h"
#include "ui/RepoView.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFile>
#include <QMenu>
#include <QProcess>
#include <QTimer>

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
private slots:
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
