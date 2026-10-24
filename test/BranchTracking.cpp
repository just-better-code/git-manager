// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/ReferenceModel.h"
#include "ui/ReferenceView.h"
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QSortFilterProxyModel>
#include <QSignalSpy>
#include <QMap>
#include <QIcon>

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
private slots:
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
    // Queue several different upstream generations before GUI completion.
    git(fixture.root, {"config", "branch.ahead.merge", "refs/heads/missing"});
    model->update();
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
