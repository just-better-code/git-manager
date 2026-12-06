// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/NativeReplay.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/NativeReplayDialog.h"
#include "ui/CommitEditor.h"
#include <QFile>
#include <QApplication>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <functional>

class TestNativeReplayOwnership : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(30000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile f(path); if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile f(path); if (!f.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return f.readAll();
  }
private slots:
  void noCommitCheckpointRoutesMutatingStartsToItsOwner_data() {
    QTest::addColumn<bool>("history"); QTest::addColumn<bool>("abort");
    for (bool history : {false, true}) for (bool abort : {false, true})
      QTest::newRow(qPrintable(QString(history ? "History" : "Main") + (abort ? "-Abort" : "-Continue"))) << history << abort;
  }
  void noCommitCheckpointRoutesMutatingStartsToItsOwner() {
    QFETCH(bool, history); QFETCH(bool, abort);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    repo->appConfig().setValue("autofetch.enable", false); repo->appConfig().setValue("index.enable", false);
    const auto file = QDir(root).filePath("conflict.txt"); write(file, "base\n"); git(root, {"add", "conflict.txt"});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"}); const auto base = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    git(root, {"checkout", "-b", "source"}); write(file, "source\n"); git(root, {"add", "conflict.txt"}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Source"});
    const auto source = QString::fromLatin1(git(root, {"rev-parse", "HEAD"}));
    git(root, {"checkout", "-b", "target", base}); write(file, "target\n"); git(root, {"add", "conflict.txt"}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Target"});
    const auto original = git(root, {"rev-parse", "HEAD"});
    MainWindow window(repo); window.show(); Test::refresh(window.currentView(), false);
    auto view = window.currentView(); view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    // A CLI replay may begin while an existing modal composer holds a draft.
    view->commit();
    auto composer = view->findChild<QDialog *>("WorkspaceCommitDialog"); QVERIFY(composer);
    QTRY_VERIFY(composer->isVisible()); QTRY_COMPARE(QApplication::activeModalWidget(), composer);
    auto editor = composer->findChild<CommitEditor *>(); QVERIFY(editor);
    const QString draft = "Retain this existing composer draft"; editor->setMessage(draft);
    const auto replay = git::NativeReplay::start(git::NativeReplay::inspect(root, false, {source}), {source}, 0, true);
    QVERIFY2(replay.ok(), qPrintable(replay.error)); QVERIFY(replay.state.active && replay.state.conflicts && replay.state.noCommit);
    QCOMPARE(repo->state(), int(GIT_REPOSITORY_STATE_NONE));
    Test::refresh(view, true);
    const auto head = git(root, {"rev-parse", "HEAD"}), index = read(repo->dir().filePath("index")), working = read(file);
    const auto manifestPath = repo->dir().filePath("git-manager-native-replay.json");
    const auto manifest = read(manifestPath);
    editor->commit();
    QPointer<NativeReplayDialog> routedOwner = view->findChild<NativeReplayDialog *>();
    QVERIFY(routedOwner && routedOwner->isVisible()); QVERIFY(composer->isHidden());
    QCOMPARE(editor->message(), draft); QTRY_VERIFY(!QApplication::activeModalWidget());
    QVERIFY(routedOwner->findChild<QPushButton *>("ReplayAbort")->isEnabled());
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(repo->dir().filePath("index")), index); QCOMPARE(read(file), working);
    QPushButton *closeOwner = nullptr;
    for (auto button : routedOwner->findChildren<QPushButton *>()) if (button->text() == "Close") closeOwner = button;
    QVERIFY(closeOwner); QTest::mouseClick(closeOwner, Qt::LeftButton); QTRY_VERIFY(routedOwner.isNull());
    QVERIFY(!view->canStashChanges());
    const QList<std::function<void()>> attempts{
      [view] { view->undoLastCommit(); }, [view] { view->promptToReset(); },
      [view, &repo] { view->checkout(repo->lookupBranch("source", GIT_BRANCH_LOCAL)); },
      [view] { view->commit(); }, [view] { view->promptToStash(); },
      [view, &repo, base] { view->reset(repo->lookupCommit(base), GIT_RESET_HARD); },
      [view, &repo, source] { view->checkout(repo->lookupCommit(source), QStringList{"conflict.txt"}); },
      [view, &repo] { view->merge(RepoView::Merge, repo->lookupBranch("source", GIT_BRANCH_LOCAL)); },
      [view] { view->openInteractiveRebase(); }, [view] { view->openBisect(); },
      [view] { view->openSubtree(git::SubtreeWorkflow::Add); }
    };
    for (const auto &attempt : attempts) {
      attempt();
      QPointer<NativeReplayDialog> owner = view->findChild<NativeReplayDialog *>(); QVERIFY(owner && owner->isVisible());
      auto notice = owner->findChild<QLabel *>("NativeReplayOwnershipNotice"); QVERIFY(notice && notice->text().contains("Continue"));
      QCOMPARE(git(root, {"rev-parse", "HEAD"}), head); QCOMPARE(read(repo->dir().filePath("index")), index); QCOMPARE(read(file), working);
      QCOMPARE(read(manifestPath), manifest); QVERIFY(view->nativeReplayActive());
      owner->reject(); QTRY_VERIFY(owner.isNull());
    }
    auto owner = view->openNativeReplay();
    if (abort) {
      QTimer::singleShot(0, [] {
        if (auto question = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) question->button(QMessageBox::Yes)->click();
      });
      QTest::mouseClick(owner->findChild<QPushButton *>("ReplayAbort"), Qt::LeftButton);
    } else {
      write(file, "chosen resolution\n"); git(root, {"add", "conflict.txt"});
      QTest::mouseClick(owner->findChild<QPushButton *>("ReplayReload"), Qt::LeftButton);
      QVERIFY(owner->findChild<QPushButton *>("ReplayContinue")->isEnabled());
      QTest::mouseClick(owner->findChild<QPushButton *>("ReplayContinue"), Qt::LeftButton);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!view->nativeReplayActive(), 30000);
    QCOMPARE(git(root, {"rev-parse", "HEAD"}), original);
    if (abort) { QCOMPARE(read(file), QByteArray("target\n")); QVERIFY(git(root, {"diff", "--cached", "--name-only"}).isEmpty()); }
    else { QCOMPARE(read(file), QByteArray("chosen resolution\n")); QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("chosen resolution")); }
  }
};
TEST_MAIN(TestNativeReplayOwnership)
#include "NativeReplayOwnership.moc"
