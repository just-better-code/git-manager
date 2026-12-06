// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "dialogs/MergeDialog.h"
#include "git/AnnotatedCommit.h"
#include "git/Commit.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/CommitGraphPicker.h"
#include "ui/CommitList.h"
#include <QFile>
#include <QLabel>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QListView>
#include <QTimer>

class TestMergeTarget : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
      qFatal("Fixture write failed");
  }
  static QString prepare(const QTemporaryDir &dir, bool diverged = true) {
    const auto path = dir.path();
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Merge Target Test"});
    git(path, {"config", "user.email", "merge@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"});
    git(path, {"config", "core.hooksPath", dir.filePath("no-hooks")});
    write(dir.filePath("base.txt"), "base\n");
    write(dir.filePath("main.txt"), "main changes\n");
    git(path, {"add", "."});
    git(path, {"commit", "-m", "Base"});
    git(path, {"checkout", "-b", "topic"});
    write(dir.filePath("selected.txt"), "selected commit\n");
    git(path, {"add", "."});
    git(path, {"commit", "-m", "Selected non-tip target"});
    const auto target = git(path, {"rev-parse", "HEAD"});
    write(dir.filePath("later.txt"), "must not be merged\n");
    git(path, {"add", "."});
    git(path, {"commit", "-m", "Later topic commit"});
    git(path, {"checkout", "main"});
    if (diverged) {
      write(dir.filePath("main-only.txt"), "local branch change\n");
      git(path, {"add", "."});
      git(path, {"commit", "-m", "Main changes"});
    }
    return QString::fromLatin1(target);
  }
private slots:
  void selectedCommitAndExplicitModes_data() {
    QTest::addColumn<QString>("buttonName");
    QTest::addColumn<bool>("diverged");
    for (const auto name : {"CreateMergeCommit", "MergeToWorkingTree", "SquashMergeTarget", "RebaseOntoTarget"})
      QTest::newRow(name) << QString::fromLatin1(name) << true;
    QTest::newRow("force merge commit instead of fast-forward") << QString("CreateMergeCommit") << false;
    QTest::newRow("pending merge instead of fast-forward") << QString("MergeToWorkingTree") << false;
  }
  void selectedCommitAndExplicitModes() {
    QFETCH(QString, buttonName);
    QFETCH(bool, diverged);
    QTemporaryDir dir;
    const auto target = prepare(dir, diverged);
    const auto oldHead = git(dir.path(), {"rev-parse", "HEAD"});
    auto settings = Settings::instance();
    const auto prompt = settings->prompt(Prompt::Kind::Merge);
    const auto immediate = settings->value(Setting::Id::CommitMergeImmediately);
    const auto restore = qScopeGuard([&] {
      settings->setPrompt(Prompt::Kind::Merge, prompt);
      settings->setValue(Setting::Id::CommitMergeImmediately, immediate);
    });
    settings->setPrompt(Prompt::Kind::Merge, false);
    settings->setValue(Setting::Id::CommitMergeImmediately, false);
    auto repo = git::Repository::open(dir.path());
    QPointer<MainWindow> window = new MainWindow(repo);
    const auto close = qScopeGuard([&] {
      if (window) window->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    });
    window->show();
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    const bool rebase = buttonName == "RebaseOntoTarget";
    QPointer<MergeDialog> dialog = new MergeDialog(rebase ? RepoView::Rebase : RepoView::Merge, repo, view);
    dialog->setCommit(repo.lookupCommit(target));
    dialog->show();
    auto button = dialog->findChild<QPushButton *>(buttonName);
    QVERIFY(button);
    QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->findChild<CommitGraphPicker *>()->isLoading(), 15000);
    auto graph = dialog->findChild<QListView *>("CommitGraphView"); QVERIFY(graph);
    QModelIndex selected;
    for (int row = 0; row < graph->model()->rowCount(); ++row) {
      const auto index = graph->model()->index(row, 0);
      if (index.data(CommitList::CommitRole).value<git::Commit>().id().toString() == target) selected = index;
    }
    QVERIFY(selected.isValid());
    graph->setCurrentIndex({}); graph->setCurrentIndex(selected);
    QCOMPARE(dialog->target().id().toString(), target);
    QVERIFY(!dialog->reference().isValid());
    connect(dialog, &QDialog::accepted, view, [dialog, view] {
      auto ref = dialog->reference();
      auto upstream = ref.isValid() ? git::AnnotatedCommit() : dialog->target().annotatedCommit();
      const auto flags = dialog->flags();
      QTimer::singleShot(0, view, [view, flags, ref, upstream] { view->merge(flags, ref, upstream); });
    });
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(dialog->grab().save(QDir(shots).filePath(rebase ? "rebase-target.png" : "merge-target.png")));
    }
    QSignalSpy committed(view, &RepoView::commitCreated);
    button->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(dialog.isNull());
    QList<QByteArray> churn;
    for (int i = 0; i < 1000; ++i) churn << QByteArray(256, char(i));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("selected.txt")), 15000);
    // The merge updates Working and Index before the asynchronous commit job
    // finishes. Waiting for the graph alone can observe the pre-merge HEAD.
    if (buttonName == "CreateMergeCommit") {
      QTRY_COMPARE_WITH_TIMEOUT(committed.size(), 1, 15000);
      QVERIFY(!view->isCommitJobRunning());
    }
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QVERIFY(QFileInfo::exists(dir.filePath("selected.txt")));
    QVERIFY(!QFileInfo::exists(dir.filePath("later.txt")));
    QCOMPARE(git(dir.path(), {"show", ":main.txt"}), QByteArray("main changes"));
    QCOMPARE(QFileInfo::exists(dir.filePath("main-only.txt")), diverged);
    if (buttonName == "CreateMergeCommit") {
      const auto parents = git(dir.path(), {"rev-list", "--parents", "-n", "1", "HEAD"}).split(' ');
      QCOMPARE(parents.size(), 3);
      QCOMPARE(parents[1], oldHead);
      QCOMPARE(parents[2], target.toLatin1());
      QVERIFY(git(dir.path(), {"status", "--porcelain"}).isEmpty());
    } else if (rebase) {
      QCOMPARE(git(dir.path(), {"rev-parse", "HEAD^"}), target.toLatin1());
      QVERIFY(git(dir.path(), {"status", "--porcelain"}).isEmpty());
    } else {
      QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), oldHead);
      QCOMPARE(git(dir.path(), {"diff", "--cached", "--name-only"}), QByteArray("selected.txt"));
      const bool pending = QFileInfo::exists(dir.filePath(".git/MERGE_HEAD"));
      QCOMPARE(pending, buttonName == "MergeToWorkingTree");
      if (pending) QCOMPARE(git(dir.path(), {"rev-parse", "MERGE_HEAD"}), target.toLatin1());
    }
  }
  void cancelAndChangedHeadKeepRepositoryUntouched() {
    QTemporaryDir dir;
    const auto target = prepare(dir);
    auto repo = git::Repository::open(dir.path());
    const auto head = git(dir.path(), {"rev-parse", "HEAD"});
    QPointer<MergeDialog> cancelled = new MergeDialog(RepoView::Merge, repo);
    cancelled->setCommit(repo.lookupCommit(target));
    cancelled->show();
    cancelled->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), head);
    QVERIFY(git(dir.path(), {"status", "--porcelain"}).isEmpty());
    QPointer<MergeDialog> dialog = new MergeDialog(RepoView::Merge, repo);
    dialog->setCommit(repo.lookupCommit(target));
    dialog->show();
    auto button = dialog->findChild<QPushButton *>("CreateMergeCommit");
    QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 15000);
    git(dir.path(), {"commit", "--allow-empty", "-m", "External commit"});
    const auto newer = git(dir.path(), {"rev-parse", "HEAD"});
    QSignalSpy accepted(dialog, &QDialog::accepted);
    button->click();
    QCOMPARE(accepted.size(), 0);
    QVERIFY(dialog->findChild<QLabel *>("MergeTargetSummary")->text().contains("changed"));
    QCOMPARE(git(dir.path(), {"rev-parse", "HEAD"}), newer);
    QVERIFY(git(dir.path(), {"status", "--porcelain"}).isEmpty());
    dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};

TEST_MAIN(TestMergeTarget)
#include "MergeTarget.moc"
