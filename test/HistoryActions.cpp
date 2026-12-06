// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/CommitList.h"
#include "ui/InteractiveRebaseDialog.h"
#include "ui/MainWindow.h"
#include "ui/MenuBar.h"
#include "ui/RepoView.h"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDateTime>
#include <QFile>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QTimer>
#include <QTreeWidget>

class TestHistoryActions : public QObject {
  Q_OBJECT
  struct Saved {
    QByteArray head, refs, index, config, tracked, untracked, remote;
  };
  static QByteArray git(const QString &path, const QStringList &args,
                        const QMap<QString, QString> &extra = {}) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) environment.insert(it.key(), it.value());
    process.setProcessEnvironment(environment);
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static QStringList prepare(const QString &root, const QString &remote) {
    git(root, {"init", "--initial-branch=main"});
    git(root, {"config", "user.name", "Fixture Committer"}); git(root, {"config", "user.email", "committer@example.invalid"});
    git(root, {"config", "commit.gpgsign", "false"}); git(root, {"config", "core.autocrlf", "false"});
    git(root, {"config", "core.hooksPath", QDir(root).filePath("no-hooks")});
    const QStringList messages{"Root", "Selected historical commit\n\nOriginal body retained during review.", "Later child", "Current tip"};
    const QStringList dates{"2020-01-01T03:04:05+02:00", "2020-01-04T03:04:05+02:00",
                            "2020-01-03T03:04:05+02:00", "2020-01-02T03:04:05+02:00"};
    QStringList ids;
    for (int i = 0; i < messages.size(); ++i) {
      write(QDir(root).filePath("file.txt"), QByteArray("content ") + QByteArray::number(i) + '\n');
      git(root, {"add", "file.txt"});
      git(root, {"commit", "-m", messages[i]}, {{"GIT_AUTHOR_NAME", i == 1 ? "Historical Author" : "Other Author"},
          {"GIT_AUTHOR_EMAIL", i == 1 ? "historical@example.invalid" : "other@example.invalid"},
          {"GIT_AUTHOR_DATE", dates[i]}, {"GIT_COMMITTER_DATE", dates[i]}});
      ids << QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    }
    git(remote, {"init", "--bare", "--initial-branch=main"});
    git(root, {"remote", "add", "origin", remote});
    git(root, {"push", "origin", ids.first() + ":refs/heads/main"});
    write(QDir(root).filePath("untracked.bin"), QByteArray("user\0draft\r\n", 12));
    return ids;
  }
  static Saved save(const QString &root, const QString &remote) {
    return {read(QDir(root).filePath(".git/HEAD")), git(root, {"for-each-ref", "--format=%(refname) %(objectname)"}),
            read(QDir(root).filePath(".git/index")), read(QDir(root).filePath(".git/config")),
            read(QDir(root).filePath("file.txt")), read(QDir(root).filePath("untracked.bin")),
            git(remote, {"for-each-ref", "--format=%(refname) %(objectname)"})};
  }
  static void unchanged(const QString &root, const QString &remote, const Saved &before) {
    const auto after = save(root, remote);
    QCOMPARE(after.head, before.head); QCOMPARE(after.refs, before.refs); QCOMPARE(after.index, before.index);
    QCOMPARE(after.config, before.config); QCOMPARE(after.tracked, before.tracked); QCOMPARE(after.untracked, before.untracked);
    QCOMPARE(after.remote, before.remote);
    QVERIFY(!QFileInfo::exists(QDir(root).filePath(".git/rebase-merge")));
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto dir = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!dir.isEmpty()) { QDir().mkpath(dir); widget->grab().save(QDir(dir).filePath(name)); }
  }
private slots:
  void f2RewordsSelectedMergeWithoutFlatteningOrStashing() {
    QTemporaryDir dir, remote; const auto ids = prepare(dir.path(), remote.path());
    git(dir.path(), {"switch", "-c", "feature/fixture", ids.first()});
    write(dir.filePath("feature"), "feature bytes\n"); git(dir.path(), {"add", "feature"}); git(dir.path(), {"commit", "-m", "Feature"});
    git(dir.path(), {"switch", "main"}); git(dir.path(), {"merge", "--no-ff", "feature/fixture", "-m", "Finish feature"});
    const auto merge = QString::fromLatin1(git(dir.path(), {"rev-parse", "HEAD"}));
    const auto parents = git(dir.path(), {"show", "-s", "--format=%P", "HEAD"});
    write(dir.filePath("file.txt"), "staged draft\n"); git(dir.path(), {"add", "file.txt"});
    write(dir.filePath("file.txt"), "working draft\n");
    const auto index = read(dir.filePath(".git/index")), working = read(dir.filePath("file.txt")), untracked = read(dir.filePath("untracked.bin"));
    auto repository = git::Repository::open(dir.path()); repository.appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    view->setWorkspaceLayout(RepoView::HistoryLayout); view->selectCommit(repository.lookupCommit(merge), "feature");
    QTRY_VERIFY(view->commits().size() == 1 && view->commits().first().id().toString() == merge);
    auto list = view->findChild<CommitList *>(); QVERIFY(list); list->setFocus(); QTest::keyClick(list, Qt::Key_F2);
    QPointer<InteractiveRebaseDialog> dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    auto save = dialog->findChild<QPushButton *>("StartInteractiveRebase"); auto message = dialog->findChild<QPlainTextEdit *>("InteractiveRebaseMessage");
    QTRY_VERIFY_WITH_TIMEOUT(save->isEnabled(), 15000); QCOMPARE(save->text(), QString("Save Message"));
    QVERIFY(dialog->findChild<QTreeWidget *>("InteractiveRebasePlan")->isHidden());
    message->setPlainText("Renamed feature finish"); QTest::mouseClick(save, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 30000);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%P", "HEAD"}), parents);
    QCOMPARE(git(dir.path(), {"show", "-s", "--format=%s", "HEAD"}), QByteArray("Renamed feature finish"));
    QCOMPARE(read(dir.filePath(".git/index")), index); QCOMPARE(read(dir.filePath("file.txt")), working); QCOMPARE(read(dir.filePath("untracked.bin")), untracked);
    QVERIFY(git(dir.path(), {"stash", "list"}).isEmpty());
  }
  void quickHistoricalActionPrefillsReviewWithoutWrites_data() {
    QTest::addColumn<QString>("command"); QTest::addColumn<QString>("action"); QTest::addColumn<bool>("context");
    QTest::newRow("Branch Modify Commit") << QString("modifyCommit") << QString("edit") << false;
    QTest::newRow("Branch Split Commit") << QString("splitCommit") << QString("split") << false;
    QTest::newRow("Branch Edit Commit Message") << QString("editCommitMessage") << QString("reword") << false;
    QTest::newRow("Branch Edit Commit Author") << QString("editCommitAuthor") << QString("author") << false;
    QTest::newRow("History context Edit Commit Message") << QString("editCommitMessage") << QString("reword") << true;
  }
  void quickHistoricalActionPrefillsReviewWithoutWrites() {
    QFETCH(QString, command); QFETCH(QString, action); QFETCH(bool, context);
    QTemporaryDir dir, remote; const auto ids = prepare(dir.path(), remote.path());
    auto repository = git::Repository::open(dir.path()); repository.appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    view->selectCommit(repository.lookupCommit(ids[1]), "file.txt");
    QTRY_VERIFY(view->commits().size() == 1 && view->commits().first().id().toString() == ids[1]);
    const auto before = save(dir.path(), remote.path());
    if (!context) {
      auto trigger = window->findChild<QAction *>("command." + command); QVERIFY(trigger && trigger->isEnabled()); trigger->trigger();
    } else {
      auto list = view->findChild<CommitList *>(); QVERIFY(list);
      const auto index = list->selectionModel()->selectedRows().first();
      list->scrollTo(index);
      QTRY_VERIFY(!list->visualRect(index).isEmpty() &&
          list->viewport()->rect().contains(list->visualRect(index).center()));
      const auto pos = list->visualRect(index).center();
      QTRY_COMPARE(list->indexAt(pos), index);
      bool triggered = false;
      QTimer::singleShot(0, window, [&] {
        auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto item : menu->actions()) {
          if (item->objectName() == "commit." + command && item->isEnabled()) {
            triggered = true; item->trigger(); break;
          }
        }
        menu->close();
      });
      QContextMenuEvent event(QContextMenuEvent::Mouse, pos, list->viewport()->mapToGlobal(pos));
      QApplication::sendEvent(list->viewport(), &event); QVERIFY(triggered);
    }
    QPointer<InteractiveRebaseDialog> dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    auto plan = dialog->findChild<QTreeWidget *>("InteractiveRebasePlan");
    auto reload = dialog->findChild<QPushButton *>("ReloadInteractiveRebase");
    QVERIFY(plan && reload);
    QTRY_VERIFY_WITH_TIMEOUT(reload->isEnabled() && plan->topLevelItemCount() == 3, 15000);
    QTRY_COMPARE(plan->topLevelItem(0)->data(0, Qt::UserRole + 1).toString(), action);
    for (int i = 0; i < 3; ++i) {
      QCOMPARE(plan->topLevelItem(i)->data(0, Qt::UserRole).toString(), ids[i + 1]);
      QCOMPARE(plan->topLevelItem(i)->data(0, Qt::UserRole + 1).toString(), i == 0 ? action : QString("pick"));
    }
    QCOMPARE(plan->currentItem()->data(0, Qt::UserRole).toString(), ids[1]);
    const auto message = dialog->findChild<QPlainTextEdit *>("InteractiveRebaseMessage");
    QVERIFY(message); QCOMPARE(message->toPlainText().trimmed(), QString::fromUtf8(git(dir.path(), {"show", "-s", "--format=%B", ids[1]})));
    if (action == "author") {
      auto name = dialog->findChild<QLineEdit *>("InteractiveRebaseAuthorName");
      auto email = dialog->findChild<QLineEdit *>("InteractiveRebaseAuthorEmail");
      auto date = dialog->findChild<QLineEdit *>("InteractiveRebaseAuthorDate");
      QVERIFY(name && email && date && name->isEnabled() && email->isEnabled() && date->isEnabled());
      QCOMPARE(name->text(), QString("Historical Author")); QCOMPARE(email->text(), QString("historical@example.invalid"));
      QCOMPARE(QDateTime::fromString(date->text(), Qt::ISODate).toUTC(),
               QDateTime::fromString(QString::fromLatin1(git(dir.path(), {"show", "-s", "--format=%aI", ids[1]})), Qt::ISODate).toUTC());
    }
    unchanged(dir.path(), remote.path(), before);
    screenshot(dialog, "history-action-" + command + (context ? "-context.png" : "-branch.png"));
    QVERIFY(dialog->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    unchanged(dir.path(), remote.path(), before);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
  }
  void squashUsesSelectedAncestryRatherThanRowOrCommitDateOrder() {
    QTemporaryDir dir, remote; const auto ids = prepare(dir.path(), remote.path());
    auto repository = git::Repository::open(dir.path()); repository.appConfig().setValue("autofetch.enable", false);
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto list = view->findChild<CommitList *>(); QVERIFY(list);
    // Query/filter result rows can have a different order from commit ancestry.
    list->setCommits({repository.lookupCommit(ids[2]), repository.lookupCommit(ids[1]), repository.lookupCommit(ids[3])});
    list->selectionModel()->clearSelection();
    for (int row = 0; row < 3; ++row)
      list->selectionModel()->select(list->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    QTRY_COMPARE(view->commits().size(), 3);
    QCOMPARE(view->commits().last().id().toString(), ids[3]);
    auto squash = window->findChild<QAction *>("command.squashCommits"); QVERIFY(squash && squash->isEnabled());
    const auto before = save(dir.path(), remote.path()); squash->trigger();
    QPointer<InteractiveRebaseDialog> dialog = view->findChild<InteractiveRebaseDialog *>(); QVERIFY(dialog);
    auto plan = dialog->findChild<QTreeWidget *>("InteractiveRebasePlan");
    auto reload = dialog->findChild<QPushButton *>("ReloadInteractiveRebase");
    QTRY_VERIFY_WITH_TIMEOUT(reload->isEnabled() && plan->topLevelItemCount() == 3, 15000);
    QTRY_COMPARE(plan->topLevelItem(1)->data(0, Qt::UserRole + 1).toString(), QString("squash"));
    for (int i = 0; i < 3; ++i) {
      QCOMPARE(plan->topLevelItem(i)->data(0, Qt::UserRole).toString(), ids[i + 1]);
      QCOMPARE(plan->topLevelItem(i)->data(0, Qt::UserRole + 1).toString(), i == 0 ? QString("pick") : QString("squash"));
    }
    unchanged(dir.path(), remote.path(), before); screenshot(dialog, "history-action-squash-selected.png");
    QVERIFY(dialog->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(dialog.isNull());
    unchanged(dir.path(), remote.path(), before);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
  }
};
TEST_MAIN(TestHistoryActions)
#include "HistoryActions.moc"
