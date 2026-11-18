// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/ReferenceModel.h"
#include "ui/ReferenceView.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "dialogs/DeleteBranchDialog.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QSortFilterProxyModel>
#include <QSignalSpy>
#include <QMap>
#include <QIcon>
#include <QDialog>
#include <QMessageBox>
#include <QMenu>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include "git/BranchCleanup.h"
#include "git/BranchDeletion.h"
#include "git/Branch.h"
#include "git/Config.h"

class TestBranchTracking : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root, "-c", "user.name=Tracking Test",
        "-c", "user.email=tracking@example.invalid", "-c", "commit.gpgsign=false"} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root;
    QByteArray base, ahead, index, config, refs, working;
    Fixture() {
      root = repo->workdir().path();
      QFile file(QDir(root).filePath("sample.txt"));
      if (!file.open(QIODevice::WriteOnly) || file.write("working bytes\r\n") != 15) qFatal("Fixture write failed");
      file.close();
      git(root, {"add", "sample.txt"});
      git(root, {"commit", "-m", "Base"});
      base = git(root, {"rev-parse", "HEAD"});
      const auto tree = QString::fromLatin1(git(root, {"rev-parse", "HEAD^{tree}"}));
      const auto child = git(root, {"commit-tree", tree, "-p", QString::fromLatin1(base), "-m", "Child"});
      ahead = git(root, {"commit-tree", tree, "-p", QString::fromLatin1(child), "-m", "Ahead"});
      const auto fork = git(root, {"commit-tree", tree, "-p", QString::fromLatin1(base), "-m", "Fork"});
      git(root, {"remote", "add", "origin", QDir(root).filePath("offline-unavailable.git")});
      git(root, {"remote", "add", "backup", QDir(root).filePath("other-offline.git")});
      tracked("equal", base, base);
      tracked("ahead", ahead, base);
      tracked("behind", base, ahead);
      tracked("diverged", child, fork);
      tracked("feature/topic", base, base);
      tracked("different", base, base, "backup", "other");
      tracked("missing", base, {});
      git(root, {"update-ref", "refs/heads/untracked", QString::fromLatin1(base)});
      git(root, {"tag", "releases/v1", QString::fromLatin1(base)});
      index = read(repo->dir().filePath("index"));
      config = read(repo->dir().filePath("config"));
      refs = git(root, {"show-ref"});
      working = read(QDir(root).filePath("sample.txt"));
    }
    void tracked(const QString &name, const QByteArray &local, const QByteArray &remote,
                 const QString &remoteName = "origin", const QString &remoteBranch = {}) {
      const auto upstream = remoteBranch.isEmpty() ? name : remoteBranch;
      git(root, {"update-ref", "refs/heads/" + name, QString::fromLatin1(local)});
      if (!remote.isEmpty()) git(root, {"update-ref", "refs/remotes/" + remoteName + "/" + upstream, QString::fromLatin1(remote)});
      git(root, {"config", "branch." + name + ".remote", remoteName});
      git(root, {"config", "branch." + name + ".merge", "refs/heads/" + upstream});
    }
  };
  static QModelIndex find(QAbstractItemModel *model, const QString &name, const QModelIndex &parent = {}) {
    for (int row = 0; row < model->rowCount(parent); ++row) {
      const auto index = model->index(row, 0, parent);
      if (index.data(ReferenceView::QualifiedNameRole).toString() == name) return index;
      const auto child = find(model, name, index);
      if (child.isValid()) return child;
    }
    return {};
  }
  static ReferenceModel *source(ReferenceView &view) {
    return qobject_cast<ReferenceModel *>(qobject_cast<QSortFilterProxyModel *>(view.model())->sourceModel());
  }
  static git::MissingUpstreamBranch candidate(const git::BranchCleanupResult &result, const QString &name) {
    for (const auto &branch : result.branches) if (branch.name == "refs/heads/" + name) return branch;
    qFatal("Missing branch cleanup fixture candidate");
    return {};
  }
private slots:
  void branchContextActionsAndDeleteKeyUseSelectedBranch() {
    Fixture fixture;
    fixture.repo->appConfig().setValue("autofetch.enable", false);
    MainWindow window(fixture.repo); window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    Test::refresh(window.currentView(), false);
    ReferenceView *refs = nullptr;
    for (auto candidate : window.findChildren<ReferenceView *>())
      if (!candidate->isPopup() && candidate->isVisible()) { refs = candidate; break; }
    QVERIFY(refs);
    QVERIFY(RepoView::parentView(refs) == window.currentView());
    refs->expandAll();
    QTRY_VERIFY(find(refs->model(), "refs/heads/ahead").isValid());
    refs->scrollTo(find(refs->model(), "refs/heads/ahead")); refs->setFocus();
    QTest::mouseClick(refs->viewport(), Qt::LeftButton, Qt::NoModifier,
        refs->visualRect(find(refs->model(), "refs/heads/ahead")).center());
    QTRY_VERIFY(refs->currentReference().isLocalBranch());
    QTRY_COMPARE(refs->currentIndex().data(ReferenceView::QualifiedNameRole).toString(),
                 QString("refs/heads/ahead"));
    QCOMPARE(window.currentView()->reference().qualifiedName(), fixture.repo->head().qualifiedName());
    QTRY_VERIFY(refs->indexAt(refs->visualRect(find(refs->model(), "refs/heads/ahead")).center())
        .data(ReferenceView::QualifiedNameRole).toString() == "refs/heads/ahead");
    const auto index = find(refs->model(), "refs/heads/ahead");
    QStringList actions;
    QString shownMenu;
    QTimer inspectMenu;
    inspectMenu.setInterval(10);
    int attempts = 0;
    connect(&inspectMenu, &QTimer::timeout, refs, [&] {
      ++attempts;
      auto menu = refs->findChild<QMenu *>("BranchContextMenu");
      if (!menu || !menu->isVisible()) {
        if (attempts < 100) return;
        inspectMenu.stop();
        for (auto widget : QApplication::topLevelWidgets())
          if (auto open = qobject_cast<QMenu *>(widget); open && open->isVisible()) open->close();
        return;
      }
      inspectMenu.stop();
      shownMenu = menu->objectName();
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QDir().mkpath(shots);
        menu->grab().save(QDir(shots).filePath("branch-context-menu.png"));
      }
      for (auto action : menu->actions()) if (!action->objectName().isEmpty()) actions << action->objectName();
      for (auto action : menu->actions())
        if (action->objectName() == "branch.copy") { action->trigger(); break; }
      menu->close();
    });
    inspectMenu.start();
    const auto point = refs->visualRect(index).center();
    QContextMenuEvent context(QContextMenuEvent::Mouse, point, refs->viewport()->mapToGlobal(point));
    QApplication::sendEvent(refs->viewport(), &context);
    inspectMenu.stop();
    QCOMPARE(shownMenu, QString("BranchContextMenu"));
    const QStringList expected{"branch.checkout", "branch.merge", "branch.rebase", "branch.fastForward",
        "branch.push", "branch.pushTo", "branch.log", "branch.reset", "branch.resetAdvanced",
        "branch.rename", "branch.delete", "branch.setTracked", "branch.stopTracking", "branch.copy"};
    for (const auto &name : expected)
      QVERIFY2(actions.contains(name), qPrintable(name + "; actual: " + actions.join(", ")));
    QCOMPARE(QApplication::clipboard()->text(), QString("ahead"));
    window.activateWindow();
    refs->scrollTo(find(refs->model(), "refs/heads/ahead"));
    QTest::mouseClick(refs->viewport(), Qt::LeftButton, Qt::NoModifier,
        refs->visualRect(find(refs->model(), "refs/heads/ahead")).center());
    refs->setFocus(Qt::OtherFocusReason);
    QTRY_COMPARE(refs->currentIndex().data(ReferenceView::QualifiedNameRole).toString(),
                 QString("refs/heads/ahead"));
    QVERIFY(refs->currentReference().isLocalBranch());
    QVERIFY(!refs->currentReference().isHead());
    QCOMPARE(window.currentView()->reference().qualifiedName(), fixture.repo->head().qualifiedName());
    QTest::keyClick(refs, Qt::Key_Delete);
    QTRY_VERIFY(window.findChild<DeleteBranchDialog *>());
    auto deletion = window.findChild<DeleteBranchDialog *>();
    QVERIFY(deletion->text().contains("ahead"));
    deletion->reject();
    QVERIFY(fixture.repo->lookupRef("refs/heads/ahead").isValid());
  }
  void deletionRemovesOnlyReviewedLinkedWorktreeAndBranch() {
    Fixture fixture; QTemporaryDir temporary;
    const auto path = QDir(temporary.path()).filePath("linked worktree");
    git(fixture.root, {"worktree", "add", path, "missing"});
    const auto reviewed = git::BranchDeletion::inspect(fixture.root, "refs/heads/missing");
    QVERIFY2(reviewed.error.isEmpty(), qPrintable(reviewed.error));
    QCOMPARE(reviewed.worktrees, QStringList{path}); QVERIFY(!reviewed.dirty);
    QVERIFY(!git::BranchDeletion::remove(fixture.root, reviewed).error.isEmpty());
    QVERIFY(QFileInfo::exists(path));
    const auto result = git::BranchDeletion::remove(fixture.root, reviewed, true);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error)); QVERIFY(result.changed);
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!fixture.repo->lookupRef("refs/heads/missing").isValid());
    QVERIFY(fixture.repo->gitConfig().value<QString>("branch.missing.remote").isEmpty());
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void deletionRequiresSeparateDirtyConfirmationAndRejectsChangedBytes() {
    Fixture fixture; QTemporaryDir temporary;
    const auto path = QDir(temporary.path()).filePath("linked");
    git(fixture.root, {"worktree", "add", path, "missing"});
    QFile file(QDir(path).filePath("untracked.txt")); QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("first bytes"); file.close();
    const auto reviewed = git::BranchDeletion::inspect(fixture.root, "refs/heads/missing");
    QVERIFY2(reviewed.error.isEmpty(), qPrintable(reviewed.error)); QVERIFY(reviewed.dirty);
    QVERIFY(!git::BranchDeletion::remove(fixture.root, reviewed, true, false).error.isEmpty());
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("other bytes"); file.close();
    QVERIFY(!git::BranchDeletion::remove(fixture.root, reviewed, true, true).error.isEmpty());
    QCOMPARE(read(file.fileName()), QByteArray("other bytes"));
    const auto fresh = git::BranchDeletion::inspect(fixture.root, "refs/heads/missing");
    const auto result = git::BranchDeletion::remove(fixture.root, fresh, true, true);
    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(!QFileInfo::exists(path));
  }
  void deletionProtectsMainCurrentLockedAndPendingWorktrees() {
    Fixture fixture; QTemporaryDir temporary;
    const auto mainRef = QString::fromUtf8(git(fixture.root, {"symbolic-ref", "HEAD"}));
    QVERIFY(!git::BranchDeletion::inspect(fixture.root, mainRef).error.isEmpty());
    const auto path = QDir(temporary.path()).filePath("linked");
    git(fixture.root, {"worktree", "add", path, "missing"});
    QVERIFY(!git::BranchDeletion::inspect(path, "refs/heads/missing").error.isEmpty());
    git(fixture.root, {"worktree", "lock", path});
    QVERIFY(!git::BranchDeletion::inspect(fixture.root, "refs/heads/missing").error.isEmpty());
    git(fixture.root, {"worktree", "unlock", path});
    const auto gitdir = QString::fromUtf8(git(path, {"rev-parse", "--absolute-git-dir"}));
    QFile pending(QDir(gitdir).filePath("MERGE_HEAD")); QVERIFY(pending.open(QIODevice::WriteOnly));
    pending.write(fixture.base + '\n'); pending.close();
    QVERIFY(!git::BranchDeletion::inspect(fixture.root, "refs/heads/missing").error.isEmpty());
    QVERIFY(pending.remove());
    git(path, {"switch", "--detach"});
    QVERIFY(QDir().mkpath(QDir(gitdir).filePath("rebase-merge")));
    QFile owner(QDir(gitdir).filePath("rebase-merge/head-name"));
    QVERIFY(owner.open(QIODevice::WriteOnly)); owner.write("refs/heads/missing\n"); owner.close();
    QVERIFY(!git::BranchDeletion::inspect(fixture.root, "refs/heads/missing").error.isEmpty());
    QVERIFY(owner.remove()); QVERIFY(QDir(gitdir).rmdir("rebase-merge"));
    git(fixture.root, {"worktree", "remove", path});
  }
  void deletionRejectsMovedOrLockedBranchBeforeRemovingDirectory() {
    Fixture fixture; QTemporaryDir temporary;
    const auto path = QDir(temporary.path()).filePath("linked");
    git(fixture.root, {"worktree", "add", path, "missing"});
    const auto reviewed = git::BranchDeletion::inspect(fixture.root, "refs/heads/missing");
    const auto lockPath = fixture.repo->dir().filePath("refs/heads/missing.lock");
    QFile lock(lockPath); QVERIFY(lock.open(QIODevice::WriteOnly));
    QVERIFY(!git::BranchDeletion::remove(fixture.root, reviewed, true).error.isEmpty());
    QVERIFY(QFileInfo::exists(path)); lock.close(); QVERIFY(lock.remove());
    git(fixture.root, {"update-ref", "refs/heads/missing", QString::fromLatin1(fixture.ahead)});
    QVERIFY(!git::BranchDeletion::remove(fixture.root, reviewed, true).error.isEmpty());
    QVERIFY(QFileInfo::exists(path));
    git(fixture.root, {"worktree", "remove", path});
  }
  void deletionErrorSurvivesNotifierGitCalls() {
    Fixture fixture;
    QFile lock(fixture.repo->dir().filePath("refs/heads/missing.lock"));
    QVERIFY(lock.open(QIODevice::WriteOnly));
    auto branch = git::Branch(fixture.repo->lookupRef("refs/heads/missing"));
    const auto connection = connect(fixture.repo->notifier(), &git::RepositoryNotifier::referenceRemoved,
        this, [&fixture] { fixture.repo->lookupRef("refs/heads/nonexistent-after-notify"); });
    const auto error = branch.remove();
    disconnect(connection);
    QVERIFY2(!error.isEmpty(), "The operation error must be captured before notifier callbacks run");
    QVERIFY(error.contains("lock", Qt::CaseInsensitive));
    QVERIFY(fixture.repo->lookupRef("refs/heads/missing").isValid());
  }
  void trackExistingCachedBranchChangesOnlyTrackingConfig() {
    Fixture f;
    git(f.root, {"update-ref", "refs/remotes/origin/untracked", QString::fromLatin1(f.base)});
    const auto refs = git(f.root, {"show-ref"});
    const auto head = read(f.repo->dir().filePath("HEAD"));
    auto candidate = git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin");
    QVERIFY(candidate.isValid());
    QCOMPARE(candidate.localOid.toLatin1(), f.base);
    QCOMPARE(candidate.remoteRef, QString("refs/remotes/origin/untracked"));
    // No contact with the deliberately nonexistent remote is needed.
    const auto error = git::Branch::trackExisting(f.repo, candidate);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(git(f.root, {"config", "branch.untracked.remote"}), QByteArray("origin"));
    QCOMPARE(git(f.root, {"config", "branch.untracked.merge"}), QByteArray("refs/heads/untracked"));
    QCOMPARE(git(f.root, {"rev-parse", "--symbolic-full-name", "untracked@{upstream}"}), QByteArray("refs/remotes/origin/untracked"));
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("HEAD")), head);
    QCOMPARE(read(f.repo->dir().filePath("index")), f.index);
    QCOMPARE(read(QDir(f.root).filePath("sample.txt")), f.working);
    QVERIFY(!git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin").isValid());
  }
  void trackExistingRejectsStaleSnapshotsAndLocks_data() {
    QTest::addColumn<QString>("change");
    for (const auto name : {"local", "remote", "url", "mapping", "tracking", "empty tracking", "config lock", "ref lock"})
      QTest::newRow(name) << QString::fromLatin1(name);
  }
  void trackExistingRejectsStaleSnapshotsAndLocks() {
    QFETCH(QString, change);
    Fixture f;
    git(f.root, {"update-ref", "refs/remotes/origin/untracked", QString::fromLatin1(f.base)});
    const auto candidate = git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin");
    QVERIFY(candidate.isValid());
    if (change == "local") git(f.root, {"update-ref", candidate.localRef, QString::fromLatin1(f.ahead)});
    if (change == "remote") git(f.root, {"update-ref", candidate.remoteRef, QString::fromLatin1(f.ahead)});
    if (change == "url") git(f.root, {"remote", "set-url", "origin", "changed.git"});
    if (change == "mapping") git(f.root, {"config", "--add", "remote.origin.fetch", "+refs/heads/*:refs/heads/*"});
    if (change == "tracking") git(f.root, {"config", "branch.untracked.remote", "backup"});
    if (change == "empty tracking") git(f.root, {"config", "branch.untracked.merge", ""});
    if (change.endsWith(" lock")) {
      QFile lock(f.repo->dir().filePath(change == "config lock" ? "config.lock" : "refs/heads/untracked.lock"));
      QVERIFY(lock.open(QIODevice::WriteOnly)); lock.write("other operation\n");
    }
    const auto config = read(f.repo->dir().filePath("config"));
    const auto refs = git(f.root, {"show-ref"});
    QVERIFY(!git::Branch::trackExisting(f.repo, candidate).isEmpty());
    QCOMPARE(read(f.repo->dir().filePath("config")), config);
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("index")), f.index);
    QCOMPARE(read(QDir(f.root).filePath("sample.txt")), f.working);
  }
  void trackingCandidateRequiresCanonicalSameNameMapping() {
    Fixture f;
    QVERIFY(!git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin").isValid());
    git(f.root, {"update-ref", "refs/remotes/origin/untracked", QString::fromLatin1(f.base)});
    git(f.root, {"config", "remote.origin.fetch", "+refs/heads/untracked:refs/remotes/origin/untracked"});
    QVERIFY(git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin").isValid());
    git(f.root, {"config", "remote.origin.fetch", "+refs/heads/other:refs/remotes/origin/untracked"});
    QVERIFY(!git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin").isValid());
    git(f.root, {"config", "remote.origin.fetch", "+refs/heads/*:refs/heads/*"});
    QVERIFY(!git::Branch::trackingCandidate(f.repo, "refs/heads/untracked", "origin").isValid());
  }
  void cleanupAfterOrdinaryFetchDoesNotRequirePrune() {
    Fixture fixture;
    QTemporaryDir remote;
    git(fixture.root, {"init", "--bare", remote.path()});
    git(fixture.root, {"remote", "set-url", "origin", remote.path()});
    git(fixture.root, {"branch", "merged", QString::fromLatin1(fixture.base)});
    git(fixture.root, {"branch", "unsafe", QString::fromLatin1(fixture.ahead)});
    git(fixture.root, {"push", "-u", "origin", "merged", "unsafe"});
    git(remote.path(), {"update-ref", "-d", "refs/heads/merged"});
    git(remote.path(), {"update-ref", "-d", "refs/heads/unsafe"});
    git(fixture.root, {"fetch", "origin"});
    const auto cached = git::BranchCleanup::inspect(fixture.root, "origin", {}, true);
    QVERIFY2(cached.error.isEmpty(), qPrintable(cached.error));
    const auto safe = candidate(cached, "merged"), unsafe = candidate(cached, "unsafe");
    QVERIFY(!safe.pruned && safe.advertisedMissing && safe.warning.isEmpty());
    QVERIFY(unsafe.warning.isEmpty());
    QVERIFY(unsafe.unmerged);
    QVERIFY(!git::BranchCleanup::remove(fixture.root, unsafe).removed);
    git(fixture.root, {"config", "branch.unrelated.description", "newer unrelated settings"});
    const auto allConfig = git(fixture.root, {"config", "--get-regexp", "^(fetch\\.|remote\\.origin\\.)"});
    const auto removed = git::BranchCleanup::remove(fixture.root, safe);
    QVERIFY2(removed.removed, qPrintable(removed.error));
    QVERIFY2(removed.error.isEmpty(), qPrintable(removed.error));
    QCOMPARE(git(fixture.root, {"config", "branch.unrelated.description"}), QByteArray("newer unrelated settings"));
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/heads/unsafe"}), fixture.ahead);
    QVERIFY(!fixture.repo->lookupRef("refs/heads/merged").isValid());
    QVERIFY(!fixture.repo->lookupRef("refs/remotes/origin/merged").isValid());
    QVERIFY(fixture.repo->lookupRef("refs/remotes/origin/unsafe").isValid());
    QCOMPARE(git(fixture.root, {"config", "--get-regexp", "^(fetch\\.|remote\\.origin\\.)"}), allConfig);
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void explicitUnmergedCleanupPreservesUnrelatedGitState() {
    Fixture fixture;
    const auto reviewed = git::BranchCleanup::inspect(fixture.root, "origin", {}, true);
    QVERIFY2(reviewed.error.isEmpty(), qPrintable(reviewed.error));
    const auto branch = candidate(reviewed, "ahead");
    QVERIFY(branch.unmerged);
    QVERIFY(branch.warning.isEmpty());
    const auto before = git(fixture.root, {"show-ref"});
    const auto other = git(fixture.root, {"rev-parse", "refs/heads/diverged"});
    QVERIFY(!git::BranchCleanup::remove(fixture.root, branch).removed);
    QCOMPARE(git(fixture.root, {"show-ref"}), before);
    const auto removed = git::BranchCleanup::remove(fixture.root, branch, true);
    QVERIFY2(removed.removed, qPrintable(removed.error));
    QVERIFY2(removed.error.isEmpty(), qPrintable(removed.error));
    QVERIFY(!fixture.repo->lookupRef(branch.name).isValid());
    QVERIFY(!fixture.repo->lookupRef(branch.upstream).isValid());
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/heads/diverged"}), other);
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void cleanupRejectsBranchThatBecameUnmergedAfterReview() {
    Fixture fixture;
    const auto reviewed = git::BranchCleanup::inspect(fixture.root, "origin", {}, true);
    const auto branch = candidate(reviewed, "equal");
    QVERIFY(!branch.unmerged);
    git(fixture.root, {"update-ref", branch.name, QString::fromLatin1(fixture.ahead)});
    const auto refs = git(fixture.root, {"show-ref"});
    QVERIFY(!git::BranchCleanup::remove(fixture.root, branch).removed);
    QCOMPARE(git(fixture.root, {"show-ref"}), refs);
  }
  void ordinaryFetchReviewKeepSuppressesRepeatedPrompt() {
    Fixture f;
    ReferenceView view(f.repo); view.setHierarchical(true); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    // All refs remain cached; a successful Fetch confirmed only these absent.
    QStringList advertised{"refs/heads/equal", "refs/heads/ahead", "refs/heads/behind", "refs/heads/diverged", "refs/heads/feature/topic"};
    git(f.root, {"update-ref", "refs/remotes/origin/missing", QString::fromLatin1(f.base)});
    const auto refs = git(f.root, {"show-ref"});
    view.offerMissingUpstreamCleanup("origin", advertised, true);
    QTRY_VERIFY(view.findChild<QDialog *>("MissingUpstreamCleanup"));
    QVERIFY(!view.findChild<QDialog *>("PruneMissingUpstreams"));
    auto dialog = view.findChild<QDialog *>("MissingUpstreamCleanup");
    auto list = dialog->findChild<QTreeWidget *>("MissingUpstreamBranches"); QVERIFY(list);
    QCOMPARE(list->topLevelItemCount(), 1);
    QCOMPARE(list->topLevelItem(0)->text(0), QString("missing"));
    QCOMPARE(list->topLevelItem(0)->text(1), QString("Remote branch deleted"));
    dialog->reject(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(find(view.model(), "refs/heads/missing").data().toString().contains("deleted on remote"));
    view.offerMissingUpstreamCleanup("origin", advertised, true);
    QTRY_VERIFY(!view.property("cleanupReading").toBool());
    QVERIFY(!view.findChild<QDialog *>("MissingUpstreamCleanup"));
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("config")), f.config);
    QCOMPARE(read(f.repo->dir().filePath("index")), f.index);
    advertised.removeAll("refs/heads/equal");
    view.offerMissingUpstreamCleanup("origin", advertised, true);
    QTRY_VERIFY(view.findChild<QDialog *>("MissingUpstreamCleanup"));
  }
  void ordinaryFetchPrunesDeletedOriginRefBeforeKeep() {
    Fixture fixture;
    QTemporaryDir remote;
    git(fixture.root, {"init", "--bare", remote.path()});
    git(fixture.root, {"remote", "set-url", "origin", remote.path()});
    git(fixture.root, {"push", "origin", "refs/heads/ahead:refs/heads/ahead"});
    git(fixture.root, {"fetch", "origin"});
    QVERIFY(fixture.repo->lookupRef("refs/remotes/origin/ahead").isValid());
    git(remote.path(), {"update-ref", "-d", "refs/heads/ahead"});
    const auto index = read(fixture.repo->dir().filePath("index"));
    const auto working = read(QDir(fixture.root).filePath("sample.txt"));
    MainWindow window(fixture.repo); window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto view = window.currentView();
    QSignalSpy finished(view, &RepoView::remoteOperationFinished);
    view->fetch(fixture.repo->lookupRemote("origin"), false, true);
    QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
    QCOMPARE(finished.last()[0].toString(), QString("fetch"));
    QVERIFY(finished.last()[1].toBool());
    QTRY_VERIFY(!fixture.repo->lookupRef("refs/remotes/origin/ahead").isValid());
    auto refs = window.findChild<ReferenceView *>();
    QVERIFY(refs);
    QTRY_VERIFY(!find(refs->model(), "refs/remotes/origin/ahead").isValid());
    QTRY_VERIFY(refs->findChild<QDialog *>("MissingUpstreamCleanup"));
    refs->findChild<QDialog *>("MissingUpstreamCleanup")->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_COMPARE(find(refs->model(), "refs/heads/ahead").data(ReferenceView::AlertTrackingRole).toStringList(),
                 (QStringList{"ahead", " ? origin"}));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(refs->isVisible());
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(refs->grab().save(QDir(shots).filePath("branch-tracking-fetch-keep.png")));
    }
    QVERIFY(fixture.repo->lookupRef("refs/heads/ahead").isValid());
    QVERIFY(!fixture.repo->lookupRef("refs/remotes/origin/ahead").isValid());
    QCOMPARE(read(fixture.repo->dir().filePath("index")), index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), working);
  }
  void confirmedMissingBadgeRejectsChangedRemoteSnapshot() {
    Fixture f;
    ReferenceView view(f.repo); view.setHierarchical(true); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto model = source(view);
    auto reviewed = git::BranchCleanup::inspect(f.root, "origin", {}, true);
    QVERIFY(reviewed.error.isEmpty());
    model->setConfirmedMissingUpstreams(reviewed.branches);
    QTRY_VERIFY(find(view.model(), "refs/heads/equal").data().toString().contains("deleted on remote"));
    git(f.root, {"update-ref", "refs/remotes/origin/equal", QString::fromLatin1(f.ahead)});
    model->update();
    QTRY_VERIFY(!find(view.model(), "refs/heads/equal").data().toString().contains("deleted on remote"));
    git(f.root, {"update-ref", "refs/remotes/origin/equal", QString::fromLatin1(f.base)});
    git(f.root, {"remote", "set-url", "origin", "new-remote.git"});
    model->update();
    QTRY_VERIFY(!find(view.model(), "refs/heads/equal").data().toString().contains("deleted on remote"));
    // A new successful advertisement supersedes the previous confirmation.
    model->setConfirmedMissingUpstreams({});
    model->update();
    QTRY_VERIFY(!find(view.model(), "refs/heads/missing").data().toString().contains("deleted on remote"));
    QCOMPARE(read(f.repo->dir().filePath("index")), f.index);
    QCOMPARE(read(QDir(f.root).filePath("sample.txt")), f.working);
  }
  void advertisedMissingCleanupRejectsRecreatedCachedRef() {
    Fixture f;
    const auto reviewed = git::BranchCleanup::inspect(f.root, "origin", {}, true);
    const auto expected = candidate(reviewed, "equal");
    git(f.root, {"update-ref", expected.upstream, QString::fromLatin1(f.ahead)});
    const auto config = read(f.repo->dir().filePath("config"));
    const auto refs = git(f.root, {"show-ref"});
    QVERIFY(!git::BranchCleanup::remove(f.root, expected).removed);
    QCOMPARE(git(f.root, {"show-ref"}), refs);
    QCOMPARE(read(f.repo->dir().filePath("config")), config);
  }
  void cleanupRejectsChangedRefRestoredUpstreamAndWorktree() {
    Fixture fixture;
    auto reviewed = git::BranchCleanup::inspect(fixture.root, "origin");
    QVERIFY2(reviewed.error.isEmpty(), qPrintable(reviewed.error));
    const auto expected = candidate(reviewed, "missing");
    // Keep both targets merged into the current checkout to exercise the OID
    // guard independently of the unmerged-work guard.
    git(fixture.root, {"update-ref", "HEAD", QString::fromLatin1(fixture.ahead)});
    git(fixture.root, {"update-ref", expected.name, QString::fromLatin1(fixture.ahead)});
    QVERIFY(!git::BranchCleanup::remove(fixture.root, expected).removed);
    git(fixture.root, {"update-ref", expected.name, QString::fromLatin1(fixture.base)});
    git(fixture.root, {"update-ref", "refs/remotes/origin/missing", QString::fromLatin1(fixture.base)});
    QVERIFY(!git::BranchCleanup::remove(fixture.root, expected).removed);
    git(fixture.root, {"update-ref", "-d", "refs/remotes/origin/missing"});
    QTemporaryDir worktree;
    const auto path = QDir(worktree.path()).filePath("linked");
    git(fixture.root, {"worktree", "add", path, "missing"});
    reviewed = git::BranchCleanup::inspect(fixture.root, "origin");
    QVERIFY(!candidate(reviewed, "missing").warning.isEmpty());
    QVERIFY(!git::BranchCleanup::remove(fixture.root, expected).removed);
    QVERIFY(!git::BranchCleanup::remove(fixture.root, expected, true).removed);
    git(fixture.root, {"worktree", "remove", path});
    QFile lock(fixture.repo->dir().filePath("config.lock")); QVERIFY(lock.open(QIODevice::WriteOnly)); lock.close();
    QVERIFY(!git::BranchCleanup::remove(fixture.root, expected).removed);
    QVERIFY(lock.remove());
    QCOMPARE(git(fixture.root, {"rev-parse", expected.name}), fixture.base);
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void missingUpstreamCleanupIsAnExplicitDialogAction() {
    Fixture fixture;
    ReferenceView view(fixture.repo); view.setHierarchical(true); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.offerMissingUpstreamCleanup("origin");
    QTRY_VERIFY(view.findChild<QDialog *>("MissingUpstreamCleanup"));
    auto dialog = view.findChild<QDialog *>("MissingUpstreamCleanup");
    auto list = dialog->findChild<QTreeWidget *>("MissingUpstreamBranches"); QVERIFY(list);
    auto remove = dialog->findChild<QPushButton *>("DeleteMissingUpstreamBranches"); QVERIFY(remove);
    QVERIFY(!remove->isEnabled());
    QVERIFY(fixture.repo->lookupRef("refs/heads/missing").isValid());
    QTreeWidgetItem *item = nullptr;
    for (int row = 0; row < list->topLevelItemCount(); ++row)
      if (list->topLevelItem(row)->data(0, Qt::UserRole).toString() == "refs/heads/missing") item = list->topLevelItem(row);
    QVERIFY(item); item->setCheckState(0, Qt::Checked);
    QVERIFY(remove->isEnabled()); remove->click();
    QTRY_VERIFY(!fixture.repo->lookupRef("refs/heads/missing").isValid());
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void reviewRequiresConfirmationForUnmergedBranch() {
    Fixture fixture;
    ReferenceView view(fixture.repo); view.setHierarchical(true); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.offerMissingUpstreamCleanup("origin", {}, true);
    QTRY_VERIFY(view.findChild<QDialog *>("MissingUpstreamCleanup"));
    auto dialog = view.findChild<QDialog *>("MissingUpstreamCleanup");
    auto list = dialog->findChild<QTreeWidget *>("MissingUpstreamBranches");
    auto remove = dialog->findChild<QPushButton *>("DeleteMissingUpstreamBranches");
    QVERIFY(list && remove);
    QTreeWidgetItem *item = nullptr;
    for (int row = 0; row < list->topLevelItemCount(); ++row)
      if (list->topLevelItem(row)->data(0, Qt::UserRole).toString() == "refs/heads/ahead") item = list->topLevelItem(row);
    QVERIFY(item);
    QVERIFY(item->flags() & Qt::ItemIsUserCheckable);
    QVERIFY(item->text(2).contains("Unmerged"));
    item->setCheckState(0, Qt::Checked);
    QTimer::singleShot(0, [&] {
      auto confirm = dialog->findChild<QMessageBox *>();
      QVERIFY(confirm);
      confirm->button(QMessageBox::Cancel)->click();
    });
    remove->click();
    QVERIFY(fixture.repo->lookupRef("refs/heads/ahead").isValid());
    QTimer::singleShot(0, [&] {
      auto confirm = dialog->findChild<QMessageBox *>();
      QVERIFY(confirm);
      confirm->button(QMessageBox::Yes)->click();
    });
    remove->click();
    QTRY_VERIFY(!fixture.repo->lookupRef("refs/heads/ahead").isValid());
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void unrelatedPrunableWorktreeDoesNotBlockMergedCleanup() {
    Fixture fixture;
    fixture.tracked("safe", fixture.base, {});
    QTemporaryDir directory;
    const auto unrelated = QDir(directory.path()).filePath("unrelated");
    const auto owner = QDir(directory.path()).filePath("owner");
    git(fixture.root, {"worktree", "add", "-b", "stale/other", unrelated});
    git(fixture.root, {"worktree", "add", owner, "missing"});
    QVERIFY(QDir(unrelated).removeRecursively());
    QVERIFY(QDir(owner).removeRecursively());
    const auto review = git::BranchCleanup::inspect(fixture.root, "origin");
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto safe = candidate(review, "safe"), owned = candidate(review, "missing");
    QVERIFY(safe.warning.isEmpty());
    QVERIFY(!owned.warning.isEmpty());
    QVERIFY(!git::BranchCleanup::remove(fixture.root, owned).removed);
    const auto removed = git::BranchCleanup::remove(fixture.root, safe);
    QVERIFY2(removed.removed, qPrintable(removed.error));
    QVERIFY2(removed.error.isEmpty(), qPrintable(removed.error));
    QVERIFY(!fixture.repo->lookupRef("refs/heads/safe").isValid());
    QCOMPARE(git(fixture.root, {"rev-parse", "refs/heads/missing"}), fixture.base);
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void cleanupMustLockUpstreamAbsence() {
    Fixture fixture;
    const auto review = git::BranchCleanup::inspect(fixture.root, "origin");
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto expected = candidate(review, "missing");
    const auto path = fixture.repo->dir().filePath("refs/remotes/origin/missing.lock");
    QFile fetchLock(path); QVERIFY(fetchLock.open(QIODevice::WriteOnly));
    fetchLock.write("concurrent Fetch owns this lock\n"); fetchLock.close();
    const auto refused = git::BranchCleanup::remove(fixture.root, expected);
    QVERIFY(!refused.removed);
    QVERIFY(!refused.error.isEmpty());
    QCOMPARE(git(fixture.root, {"rev-parse", expected.name}), fixture.base);
    QCOMPARE(read(path), QByteArray("concurrent Fetch owns this lock\n"));
    QVERIFY(fetchLock.remove());
    const auto removed = git::BranchCleanup::remove(fixture.root, expected);
    QVERIFY2(removed.removed, qPrintable(removed.error));
    QVERIFY2(removed.error.isEmpty(), qPrintable(removed.error));
  }
  void cleanupRejectsChangedFetchUrl_data() {
    QTest::addColumn<bool>("rewrite");
    QTest::newRow("first-of-multiple-urls") << false;
    QTest::newRow("insteadOf-effective-url") << true;
  }
  void cleanupRejectsChangedFetchUrl() {
    QFETCH(bool, rewrite);
    Fixture fixture;
    const auto first = fixture.root + "/first.git", second = fixture.root + "/second.git";
    if (rewrite) {
      git(fixture.root, {"config", "--replace-all", "remote.origin.url", "cleanup:repo.git"});
      git(fixture.root, {"config", "url." + first + "/.insteadOf", "cleanup:"});
    } else {
      git(fixture.root, {"config", "--replace-all", "remote.origin.url", first});
      git(fixture.root, {"config", "--add", "remote.origin.url", second});
    }
    const auto review = git::BranchCleanup::inspect(fixture.root, "origin");
    QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
    const auto expected = candidate(review, "missing");
    if (rewrite) {
      git(fixture.root, {"config", "--unset-all", "url." + first + "/.insteadOf"});
      git(fixture.root, {"config", "url." + second + "/.insteadOf", "cleanup:"});
    } else {
      git(fixture.root, {"config", "--unset-all", "remote.origin.url"});
      git(fixture.root, {"config", "--add", "remote.origin.url", fixture.root + "/changed-first.git"});
      git(fixture.root, {"config", "--add", "remote.origin.url", second});
    }
    const auto refused = git::BranchCleanup::remove(fixture.root, expected);
    QVERIFY(!refused.removed);
    QVERIFY(!refused.error.isEmpty());
    QCOMPARE(git(fixture.root, {"rev-parse", expected.name}), fixture.base);
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void cachedStatesPreserveHierarchySelectionFilterAndGitBytes() {
    Fixture fixture;
    ReferenceView view(fixture.repo);
    view.setHierarchical(true);
    view.setMaximumHeight(900);
    view.resize(460, 640);
    const auto equal = find(view.model(), "refs/heads/equal");
    QVERIFY(equal.isValid());
    view.setCurrentIndex(equal);
    QSignalSpy resets(source(view), &QAbstractItemModel::modelReset);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    const QMap<QString, QString> expected{{"equal", "equal = origin"}, {"ahead", "ahead >2 origin"},
        {"behind", "behind <2 origin"}, {"diverged", "diverged >1 <1 origin"},
        {"different", "different = backup/other"}, {"missing", "missing ? origin (missing)"},
        {"feature/topic", "topic = origin"}, {"untracked", "untracked"}};
    for (auto it = expected.begin(); it != expected.end(); ++it) {
      QTRY_COMPARE(find(view.model(), "refs/heads/" + it.key()).data().toString(), it.value());
      const auto index = find(view.model(), "refs/heads/" + it.key());
      QCOMPARE(index.data(Qt::EditRole).toString(), it.key());
      QVERIFY(!index.data(Qt::DecorationRole).value<QIcon>().isNull());
      if (it.key() != "untracked") QVERIFY(index.data(Qt::ToolTipRole).toString().contains("Based on local refs"));
    }
    QCOMPARE(view.currentIndex(), equal);
    QCOMPARE(resets.count(), 0);
    auto field = view.findChild<QLineEdit *>();
    QVERIFY(field);
    field->setText("feature/topic");
    QTRY_VERIFY(find(view.model(), "refs/heads/feature/topic").isValid());
    QVERIFY(!find(view.model(), "refs/heads/equal").isValid());
    QCOMPARE(find(view.model(), "refs/heads/feature/topic").data().toString(), QString("topic = origin"));
    field->setText("releases/v1");
    QTRY_VERIFY(find(view.model(), "refs/tags/releases/v1").isValid());
    field->clear();
    QTRY_VERIFY(find(view.model(), "refs/heads/equal").isValid());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(view.grab().save(QDir(shots).filePath("branch-tracking.png")));
    }
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(fixture.repo->dir().filePath("config")), fixture.config);
    QCOMPARE(git(fixture.root, {"show-ref"}), fixture.refs);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
  }
  void refreshRejectsOldResultsAndKeepsMissingDistinctFromNoUpstream() {
    Fixture fixture;
    ReferenceView view(fixture.repo);
    view.setHierarchical(true);
    auto model = source(view);
    view.setCurrentIndex(find(view.model(), "refs/heads/ahead"));
    // Queue several different upstream generations before GUI completion.
    git(fixture.root, {"config", "branch.ahead.merge", "refs/heads/missing"});
    model->update();
    QTRY_COMPARE(view.currentIndex().data(ReferenceView::QualifiedNameRole).toString(), QString("refs/heads/ahead"));
    git(fixture.root, {"config", "branch.ahead.merge", "refs/heads/ahead"});
    git(fixture.root, {"update-ref", "refs/remotes/origin/ahead", QString::fromLatin1(fixture.ahead)});
    model->update();
    QTRY_COMPARE(find(view.model(), "refs/heads/ahead").data().toString(), QString("ahead = origin"));
    git(fixture.root, {"update-ref", "-d", "refs/remotes/origin/ahead"});
    model->update();
    QTRY_COMPARE(find(view.model(), "refs/heads/ahead").data().toString(), QString("ahead ? origin (missing)"));
    git(fixture.root, {"config", "--remove-section", "branch.ahead"});
    model->update();
    QTRY_VERIFY(!find(view.model(), "refs/heads/ahead").data(Qt::ToolTipRole).toString().contains("Reading locally"));
    QCOMPARE(find(view.model(), "refs/heads/ahead").data().toString(), QString("ahead"));
    QCOMPARE(read(fixture.repo->dir().filePath("index")), fixture.index);
    QCOMPARE(read(QDir(fixture.root).filePath("sample.txt")), fixture.working);
    // Destruction cancels a value-only worker and never retains view pointers.
    model->update();
  }
};
TEST_MAIN(TestBranchTracking)
#include "BranchTracking.moc"
