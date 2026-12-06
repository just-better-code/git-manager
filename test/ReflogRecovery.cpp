// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "git/ReflogRecovery.h"
#include "git/UndoLastCommit.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ReflogDialog.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QTextEdit>
#include <QTreeWidget>
#include <QScopeGuard>

class TestReflogRecovery : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &directory, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", directory} + args);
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
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QByteArray initial, lost;
    Fixture() {
      repo->appConfig().setValue("autofetch.enable", false); repo->appConfig().setValue("index.enable", false);
      write(QDir(root).filePath("base.txt"), "base\n"); git(root, {"add", "base.txt"});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Initial recovery fixture"});
      git(root, {"branch", "-M", "main"}); initial = git(root, {"rev-parse", "HEAD"});
    }
    void loseCommit() {
      write(QDir(root).filePath("base.txt"), "lost committed bytes\n"); git(root, {"add", "base.txt"});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Lost recovery commit\n\nRecovery message body"});
      lost = git(root, {"rev-parse", "HEAD"}); git(root, {"reset", "--hard", QString::fromLatin1(initial)});
    }
    git::ReflogEntry entry(const QByteArray &oid, const QString &privateRef = {}) const {
      const auto snapshot = git::ReflogRecovery::inspect(root);
      if (!snapshot.error.isEmpty()) qFatal("Fixture recovery list: %s", qPrintable(snapshot.error));
      for (const auto &entry : snapshot.entries) if (entry.oid.toLatin1() == oid && entry.privateRef == privateRef) return entry;
      qFatal("Expected reflog entry missing"); return {};
    }
  };
private slots:
  void recoveryCreatesOnlyExactBranchAndPreservesDirtyIndexWorking() {
    Fixture f; f.loseCommit();
    write(QDir(f.root).filePath("base.txt"), "staged bytes\r\n"); git(f.root, {"add", "base.txt"});
    write(QDir(f.root).filePath("base.txt"), "working bytes\r\n"); write(QDir(f.root).filePath("untracked.txt"), "untracked bytes\n");
    const auto index = read(f.repo->dir().filePath("index")); const auto entry = f.entry(f.lost); QVERIFY(entry.available);
    const auto result = git::ReflogRecovery::recover(f.root, entry, "recovered/exact");
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(result.created);
    QCOMPARE(git(f.root, {"rev-parse", "recovered/exact"}), f.lost); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.initial);
    QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath("base.txt")), QByteArray("working bytes\r\n"));
    QCOMPARE(read(QDir(f.root).filePath("untracked.txt")), QByteArray("untracked bytes\n"));
    const auto duplicate = git::ReflogRecovery::recover(f.root, entry, "main"); QVERIFY(!duplicate.error.isEmpty()); QVERIFY(!duplicate.created);
    QCOMPARE(git(f.root, {"rev-parse", "main"}), f.initial);
    QString error; const auto details = git::ReflogRecovery::details(f.root, QString::fromLatin1(f.lost), error);
    QVERIFY(error.isEmpty()); QVERIFY(details.contains("Recovery message body")); QVERIFY(details.contains(QString::fromLatin1(f.lost)));
  }
  void initialCommitUndoWithUnbornHeadRemainsRecoverable() {
    Fixture f;
    const auto review = git::UndoLastCommit::inspect(f.root); QVERIFY2(review.ok(), qPrintable(review.error));
    const auto undo = git::UndoLastCommit::apply(review.snapshot); QVERIFY2(undo.ok(), qPrintable(undo.error)); QVERIFY(undo.changed);
    QVERIFY(!f.repo->lookupBranch("main", GIT_BRANCH_LOCAL).isValid());
    const auto bytes = read(QDir(f.root).filePath("base.txt")), index = read(f.repo->dir().filePath("index"));
    const auto entry = f.entry(f.initial); QVERIFY(entry.available);
    const auto recovered = git::ReflogRecovery::recover(f.root, entry, "recovered/initial");
    QVERIFY2(recovered.error.isEmpty(), qPrintable(recovered.error)); QVERIFY(recovered.created);
    QCOMPARE(git(f.root, {"rev-parse", "recovered/initial"}), f.initial);
    QCOMPARE(git(f.root, {"symbolic-ref", "HEAD"}), QByteArray("refs/heads/main"));
    QVERIFY(!f.repo->lookupBranch("main", GIT_BRANCH_LOCAL).isValid());
    QCOMPARE(read(QDir(f.root).filePath("base.txt")), bytes); QCOMPARE(read(f.repo->dir().filePath("index")), index);
  }
  void linkedHeadAndPrivateRewordAnchorsUseExactOid() {
    Fixture f; QTemporaryDir destination; const auto linked = QDir(destination.path()).filePath("linked recovery");
    git(f.root, {"worktree", "add", "--detach", linked, "HEAD"});
    const auto tree = QString::fromLatin1(git(f.root, {"rev-parse", "HEAD^{tree}"}));
    const auto unique = git(f.root, {"commit-tree", tree, "-p", QString::fromLatin1(f.initial), "-m", "Unique linked HEAD"});
    git(linked, {"checkout", "--detach", QString::fromLatin1(unique)});
    const auto ref = QString("refs/git-manager/reword-stash/11111111-2222-3333-4444-555555555555");
    git(f.root, {"update-ref", ref, QString::fromLatin1(unique)});
    const auto snapshot = git::ReflogRecovery::inspect(linked); QVERIFY(snapshot.error.isEmpty());
    bool linkedSeen = false, commonSeen = false; git::ReflogEntry anchor;
    for (const auto &entry : snapshot.entries) {
      if (entry.oid.toLatin1() == unique && entry.source.contains(linked)) linkedSeen = true;
      if (entry.source == "refs/heads/main") commonSeen = true;
      if (entry.privateRef == ref) anchor = entry;
    }
    QVERIFY(linkedSeen && commonSeen && anchor.available);
    const auto recovered = git::ReflogRecovery::recover(linked, anchor, "recovered/reword"); QVERIFY(recovered.created);
    QCOMPARE(git(f.root, {"rev-parse", "recovered/reword"}), unique);
    QCOMPARE(git(linked, {"rev-parse", "HEAD"}), unique); QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.initial);
    git(f.root, {"update-ref", ref, QString::fromLatin1(f.initial)});
    const auto changed = git::ReflogRecovery::recover(linked, anchor, "recovered/stale-anchor"); QVERIFY(!changed.created); QVERIFY(!changed.error.isEmpty());
    QVERIFY(!f.repo->lookupBranch("recovered/stale-anchor", GIT_BRANCH_LOCAL).isValid());
  }
  void expiredRecordAndPrunedObjectDoNotCreateBranches() {
    Fixture f; f.loseCommit(); const auto reviewed = f.entry(f.lost);
    const auto logPath = reviewed.sourcePath;
    const auto original = read(logPath);
    write(logPath, {});
    auto result = git::ReflogRecovery::recover(f.root, reviewed, "recovered/expired"); QVERIFY(!result.created); QVERIFY(!result.error.isEmpty());
    write(logPath, original);
    const auto missing = QByteArray(40, 'f');
    QFile log(f.repo->dir().filePath("logs/HEAD")); QVERIFY(log.open(QIODevice::Append));
    log.write(f.initial + ' ' + missing + " Recovery Test <recovery@example.invalid> 1730000000 +0000\tpruned recovery fixture\n"); log.close();
    const auto unavailable = f.entry(missing); QVERIFY(!unavailable.available);
    result = git::ReflogRecovery::recover(f.root, unavailable, "recovered/pruned"); QVERIFY(!result.created);
    QVERIFY(!f.repo->lookupBranch("recovered/pruned", GIT_BRANCH_LOCAL).isValid());
  }
  void managerKeyboardPreviewExactJournalAndRecovery_data() {
    QTest::addColumn<bool>("history"); QTest::newRow("Main") << false; QTest::newRow("History") << true;
  }
  void managerKeyboardPreviewExactJournalAndRecovery() {
    QFETCH(bool, history);
    Fixture f; f.loseCommit();
    write(QDir(f.root).filePath("base.txt"), "staged\n"); git(f.root, {"add", "base.txt"});
    write(QDir(f.root).filePath("base.txt"), "working\n");
    const auto refs = git(f.root, {"show-ref"});
    MainWindow window(f.repo); window.show(); Test::refresh(window.currentView(), true);
    const auto index = read(f.repo->dir().filePath("index"));
    auto view = window.currentView(); view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    auto action = window.findChild<QAction *>("command.recoverCommits"); QVERIFY(action && action->isEnabled()); action->trigger();
    QPointer<ReflogDialog> dialog = view->findChild<ReflogDialog *>(); QVERIFY(dialog);
    auto list = dialog->findChild<QTreeWidget *>("ReflogEntries");
    QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItemCount() > 0 && list->isEnabled(), 10000);
    auto search = dialog->findChild<QLineEdit *>("ReflogSearch"); search->setText(QString::fromLatin1(f.lost));
    QTreeWidgetItem *selected = nullptr;
    for (int i = 0; i < list->topLevelItemCount(); ++i) if (!list->topLevelItem(i)->isHidden()) { selected = list->topLevelItem(i); break; }
    QVERIFY(selected); list->setCurrentItem(selected); selected->setSelected(true);
    QTRY_VERIFY(dialog->findChild<QPlainTextEdit *>("ReflogCommitDetails")->toPlainText().contains("Recovery message body"));
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QVERIFY(QDir().mkpath(screenshots));
      QVERIFY(dialog->grab().save(QDir(screenshots).filePath(history ? "reflog-history.png" : "reflog-main.png")));
    }
    list->setFocus(); QTest::keyClick(list, Qt::Key_C, Qt::ControlModifier); QCOMPARE(QApplication::clipboard()->text(), QString::fromLatin1(f.lost));
    search->clear(); QTest::keyClick(list, Qt::Key_A, Qt::ControlModifier); QCOMPARE(list->selectedItems().size(), list->topLevelItemCount());
    list->clearSelection(); list->setCurrentItem(selected); selected->setSelected(true); list->setFocus();
    QTest::keyClick(list, Qt::Key_Return);
    QTRY_COMPARE(view->commits().size(), 1); QCOMPARE(view->commits().first().id().toString(), QString::fromLatin1(f.lost));
    QVERIFY(view->diff().print().contains("+lost committed bytes"));
    QTRY_VERIFY([&] {
      auto details = view->findChild<QWidget *>("HistoricalCommitDetails");
      if (!details) return false;
      for (auto text : details->findChildren<QTextEdit *>()) if (text->toPlainText().contains("Recovery message body")) return true;
      return false;
    }());
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("index")), index); QCOMPARE(read(QDir(f.root).filePath("base.txt")), QByteArray("working\n"));
    dialog->activateWindow();
    auto recover = dialog->findChild<QPushButton *>("RecoverReflogCommit"); QVERIFY(recover->isEnabled()); QTest::mouseClick(recover, Qt::LeftButton);
    QTRY_VERIFY(dialog->findChild<QDialog *>("RecoverCommitBranchDialog"));
    auto confirmation = dialog->findChild<QDialog *>("RecoverCommitBranchDialog"); confirmation->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QCOMPARE(git(f.root, {"show-ref"}), refs);
    QTest::mouseClick(recover, Qt::LeftButton); QTRY_VERIFY(dialog->findChild<QDialog *>("RecoverCommitBranchDialog"));
    confirmation = dialog->findChild<QDialog *>("RecoverCommitBranchDialog");
    confirmation->findChild<QLineEdit *>("RecoveryBranchName")->setText("recovered/from-ui");
    QTest::mouseClick(confirmation->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(f.repo->lookupBranch("recovered/from-ui", GIT_BRANCH_LOCAL).isValid(), 10000);
    QTRY_VERIFY(list->isEnabled()); QCOMPARE(git(f.root, {"rev-parse", "recovered/from-ui"}), f.lost);
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), f.initial); QCOMPARE(read(f.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(f.root).filePath("base.txt")), QByteArray("working\n"));
    dialog->reject(); QTRY_VERIFY(dialog.isNull());
  }
  void unavailableRowDisablesOpenAndRecover() {
    Fixture f; const auto missing = QByteArray(40, 'e');
    QFile log(f.repo->dir().filePath("logs/HEAD")); QVERIFY(log.open(QIODevice::Append));
    log.write(f.initial + ' ' + missing + " Recovery Test <recovery@example.invalid> 1730000000 +0000\tmissing fixture\n"); log.close();
    MainWindow window(f.repo); window.show(); Test::refresh(window.currentView(), false); window.currentView()->recoverCommits();
    auto dialog = window.findChild<ReflogDialog *>(); QVERIFY(dialog); auto list = dialog->findChild<QTreeWidget *>("ReflogEntries");
    QTRY_VERIFY(list->isEnabled() && list->topLevelItemCount() > 0);
    dialog->findChild<QLineEdit *>("ReflogSearch")->setText(QString::fromLatin1(missing));
    for (int i = 0; i < list->topLevelItemCount(); ++i) if (!list->topLevelItem(i)->isHidden()) { list->setCurrentItem(list->topLevelItem(i)); break; }
    QVERIFY(!dialog->findChild<QPushButton *>("OpenReflogCommit")->isEnabled());
    QVERIFY(!dialog->findChild<QPushButton *>("RecoverReflogCommit")->isEnabled());
    QVERIFY(dialog->findChild<QPlainTextEdit *>("ReflogCommitDetails")->toPlainText().contains("unavailable"));
  }
};
TEST_MAIN(TestReflogRecovery)
#include "ReflogRecovery.moc"
