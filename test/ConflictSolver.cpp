// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/ConflictSolverState.h"
#include "ui/ConflictSolverDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include "editor/TextEditor.h"
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QPointer>

class TestConflictSolver : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args, bool failure = false) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(30000) || (!failure && p.exitCode())) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile f(path); if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile f(path); if (!f.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return f.readAll();
  }
  static void fixture(const QString &root, const QByteArray &base = "base\n", const QByteArray &ours = "ours\n", const QByteArray &theirs = "theirs\n", bool deletion = false, const QString &name = "conflict.txt") {
    if (name.contains('/')) QDir(root).mkpath(QFileInfo(name).path());
    write(QDir(root).filePath(name), base);
    write(QDir(root).filePath("other.txt"), "other base\n");
    git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "base"});
    const auto branch = QString::fromUtf8(git(root, {"symbolic-ref", "--short", "HEAD"}).trimmed());
    git(root, {"checkout", "-b", "conflict-other"});
    write(QDir(root).filePath(name), theirs);
    git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "theirs"});
    git(root, {"checkout", branch});
    if (deletion) git(root, {"rm", name});
    else { write(QDir(root).filePath(name), ours); git(root, {"add", "."}); }
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "ours"});
    git(root, {"merge", "--no-edit", "conflict-other"}, true);
    if (git(root, {"ls-files", "--unmerged"}).isEmpty()) qFatal("Fixture failed to produce a conflict");
  }
private slots:
  void rejectsRepositoryAndGitMetadataPaths() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot s;
    for (const auto &path : {".", ".git", ".git/index", ".GIT/HEAD", "../outside", "./conflict.txt"})
      QVERIFY(!git::ConflictSolverState::load(root, path, s).isEmpty());
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", s).isEmpty());
    QCOMPARE(s.ours.bytes, QByteArray("ours\n"));
  }
  void savesResultPreservingOtherStaging() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot s;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", s).isEmpty());
    QCOMPARE(s.base.bytes, QByteArray("base\n")); QCOMPARE(s.ours.bytes, QByteArray("ours\n")); QCOMPARE(s.theirs.bytes, QByteArray("theirs\n"));
    write(QDir(root).filePath("other.txt"), "unrelated staged\n"); git(root, {"add", "other.txt"});
    git(root, {"update-index", "--assume-unchanged", "other.txt"});
    const auto other = git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"});
    write(QDir(root).filePath("other.txt"), "unrelated unstaged\n");
    git::ConflictVersion result{QByteArray::fromHex("efbbbf") + "resolved\r\nlast", "100644", true};
    QVERIFY(git::ConflictSolverState::resolve(s, result).isEmpty());
    QCOMPARE(git(root, {"show", ":conflict.txt"}), result.bytes);
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), result.bytes);
    QVERIFY(git(root, {"ls-files", "--unmerged", "--", "conflict.txt"}).isEmpty());
    QCOMPARE(git(root, {"ls-files", "--stage", "-v", "-z", "--", "other.txt"}), other);
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("unrelated unstaged\n"));
  }
  void staleAndLockedGuards() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot s; QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", s).isEmpty());
    const auto index = read(s.indexPath);
    write(s.indexPath + ".lock", "another git");
    QVERIFY(!git::ConflictSolverState::resolve(s, s.ours).isEmpty());
    QCOMPARE(read(s.indexPath), index); QVERIFY(QFile::remove(s.indexPath + ".lock"));
    write(QDir(root).filePath("conflict.txt"), "external draft\n");
    QVERIFY(!git::ConflictSolverState::resolve(s, s.theirs).isEmpty());
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("external draft\n")); QCOMPARE(read(s.indexPath), index);
    write(QDir(root).filePath("conflict.txt"), s.working.bytes);
    git(root, {"add", "conflict.txt"}); const auto newIndex = read(s.indexPath);
    QVERIFY(!git::ConflictSolverState::resolve(s, s.ours).isEmpty()); QCOMPARE(read(s.indexPath), newIndex);
  }
  void headChangeAndSplitIndex() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git(root, {"update-index", "--split-index"});
    git::ConflictSolverSnapshot s; QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", s).isEmpty());
    const auto oldHead = QString::fromUtf8(git(root, {"rev-parse", "HEAD"}).trimmed());
    const auto oldBranch = QString::fromUtf8(git(root, {"symbolic-ref", "HEAD"}).trimmed());
    git(root, {"branch", "same-target"}); git(root, {"symbolic-ref", "HEAD", "refs/heads/same-target"});
    const auto sameOidIndex = read(s.indexPath);
    QVERIFY(!git::ConflictSolverState::resolve(s, s.ours).isEmpty());
    QCOMPARE(read(s.indexPath), sameOidIndex); QCOMPARE(read(QDir(root).filePath("conflict.txt")), s.working.bytes);
    git(root, {"symbolic-ref", "HEAD", oldBranch});
    git(root, {"update-ref", "HEAD", "HEAD~1"});
    const auto before = read(s.indexPath);
    QVERIFY(!git::ConflictSolverState::resolve(s, s.theirs).isEmpty());
    QCOMPARE(read(s.indexPath), before); QCOMPARE(read(QDir(root).filePath("conflict.txt")), s.working.bytes);
    git(root, {"update-ref", "HEAD", oldHead});
    QVERIFY(git::ConflictSolverState::resolve(s, s.theirs).isEmpty());
    QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("theirs\n"));
  }
  void missingParentAndSymlinkGuard() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    const QString name("gone/nested/file.txt");
    fixture(root, "base\n", "", "theirs\n", true, name);
    QVERIFY(QFile::remove(QDir(root).filePath(name)));
    QVERIFY(QDir(root).rmdir("gone/nested")); QVERIFY(QDir(root).rmdir("gone"));
    git::ConflictSolverSnapshot s; QVERIFY(git::ConflictSolverState::load(root, name, s).isEmpty());
    QVERIFY(!s.working.exists); QVERIFY(!s.ours.exists);
    QTemporaryDir outside;
    QVERIFY(QFile::link(outside.path(), QDir(root).filePath("gone")));
    QVERIFY(!git::ConflictSolverState::resolve(s, s.theirs).isEmpty());
    QVERIFY(!QFile::exists(outside.filePath("nested/file.txt")));
    QVERIFY(QFile::remove(QDir(root).filePath("gone")));
    QVERIFY(git::ConflictSolverState::resolve(s, s.theirs).isEmpty());
    QCOMPARE(read(QDir(root).filePath(name)), QByteArray("theirs\n"));
    QCOMPARE(git(root, {"show", ":" + name}), QByteArray("theirs\n"));
  }
  void useOursPreservesBomCrLfAndExecutableMode() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    write(QDir(root).filePath(".gitattributes"), "conflict.txt -text\n");
    const auto ours = QByteArray::fromHex("efbbbf") + "ours\r\nlast";
    fixture(root, "base\r\nlast", ours, "theirs\r\nlast");
    git::ConflictSolverSnapshot s; QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", s).isEmpty());
    QCOMPARE(s.ours.bytes, ours);
    ConflictSolverDialog dialog(repo, "conflict.txt");
    dialog.findChild<QPushButton *>("ConflictUseOurs")->click();
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    QVERIFY(!editor->readOnly());
    QCOMPARE(editor->get_text_range(0, editor->textLength()), ours);
    dialog.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), ours);
    QCOMPARE(git(root, {"show", ":conflict.txt"}), ours);
    // Executable results retain read permissions and set matching execute bits.
    Test::ScratchRepository executable; const auto execRoot = executable->workdir().path(); fixture(execRoot);
    QVERIFY(git::ConflictSolverState::load(execRoot, "conflict.txt", s).isEmpty());
    auto result = s.ours; result.mode = "100755";
    QVERIFY(git::ConflictSolverState::resolve(s, result).isEmpty());
    QVERIFY(git(execRoot, {"ls-files", "--stage", "--", "conflict.txt"}).startsWith("100755 "));
    const auto permissions = QFileInfo(QDir(execRoot).filePath("conflict.txt")).permissions();
    QVERIFY(permissions & QFileDevice::ReadOwner); QVERIFY(permissions & QFileDevice::ExeOwner);
    if (permissions & QFileDevice::ReadGroup) QVERIFY(permissions & QFileDevice::ExeGroup);
    if (permissions & QFileDevice::ReadOther) QVERIFY(permissions & QFileDevice::ExeOther);
  }
  void editedDraftAndStaleErrorRetainDraft() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    ConflictSolverDialog dialog(repo, "conflict.txt");
    dialog.findChild<QPushButton *>("ConflictUseOurs")->click();
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    const QByteArray draft = QByteArray::fromHex("efbbbf") + "edited\r\nlast";
    editor->setTargetRange(0, editor->textLength()); editor->replaceTarget(draft.size(), draft.constData());
    write(QDir(root).filePath("conflict.txt"), "external draft\n");
    dialog.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    QVERIFY(!dialog.findChild<QLabel *>("ConflictStatus")->text().isEmpty());
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("external draft\n"));
    QVERIFY(!git(root, {"ls-files", "--unmerged"}).isEmpty());
    dialog.reject();
    ConflictSolverDialog fresh(repo, "conflict.txt");
    fresh.findChild<QPushButton *>("ConflictUseOurs")->click();
    editor = fresh.findChild<TextEditor *>("ConflictResult");
    editor->setTargetRange(0, editor->textLength()); editor->replaceTarget(draft.size(), draft.constData());
    fresh.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(fresh.result(), int(QDialog::Accepted));
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), draft);
    QCOMPARE(git(root, {"show", ":conflict.txt"}), draft);
  }
  void binaryAndDeletion_data() { QTest::addColumn<bool>("deletion"); QTest::newRow("binary") << false; QTest::newRow("delete-modify") << true; }
  void binaryAndDeletion() {
    QFETCH(bool, deletion);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    if (deletion) fixture(root, "base\n", "", "modified\n", true);
    else fixture(root, QByteArray("base\0", 5), QByteArray("ours\0raw", 8), QByteArray("theirs\0raw", 10));
    ConflictSolverDialog dialog(repo, "conflict.txt");
    dialog.findChild<QPushButton *>("ConflictUseOurs")->click();
    if (!deletion) QVERIFY(dialog.findChild<TextEditor *>("ConflictResult")->readOnly());
    dialog.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QVERIFY(git(root, {"ls-files", "--unmerged"}).isEmpty());
    if (deletion) { QVERIFY(!QFile::exists(QDir(root).filePath("conflict.txt"))); QVERIFY(git(root, {"ls-files", "--", "conflict.txt"}).isEmpty()); }
    else { QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("ours\0raw", 8)); QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("ours\0raw", 8)); }
  }
  void mouseDoubleClickCancelAndSave_data() {
    QTest::addColumn<bool>("history"); QTest::newRow("Main") << false; QTest::newRow("History") << true;
  }
  void mouseDoubleClickCancelAndSave() {
    QFETCH(bool, history);
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    QPointer<MainWindow> window = new MainWindow(repo); window->resize(1500, 1000); window->show();
    auto view = window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    window->resetPerspective(); Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    const auto indexBytes = git(root, {"ls-files", "--stage", "-z"});
    const auto workingBytes = read(QDir(root).filePath("conflict.txt"));
    auto open = [&] {
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, "conflict.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (matches.isEmpty()) return;
      tree->scrollTo(matches.first()); tree->setCurrentIndex(matches.first());
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(matches.first()).center());
      QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(matches.first()).center());
    };
    open(); QTRY_VERIFY(window->findChild<ConflictSolverDialog *>());
    auto dialog = window->findChild<ConflictSolverDialog *>();
    QTRY_VERIFY(dialog->isVisible());
    if (qEnvironmentVariableIsSet("GIT_MANAGER_CAPTURE_CONFLICT_SOLVER"))
      QVERIFY(dialog->grab().save(history ? "/tmp/git-manager-conflict-history.png" : "/tmp/git-manager-conflict-main.png"));
    dialog->findChild<QPushButton *>("ConflictUseTheirs")->click(); dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), indexBytes); QCOMPARE(read(QDir(root).filePath("conflict.txt")), workingBytes);
    window->activateWindow(); open(); QTRY_VERIFY(window->findChild<ConflictSolverDialog *>());
    dialog = window->findChild<ConflictSolverDialog *>();
    dialog->findChild<QPushButton *>("ConflictUseTheirs")->click();
    dialog->findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("theirs\n"));
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("theirs\n"));
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestConflictSolver)
#include "ConflictSolver.moc"
