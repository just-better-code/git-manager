// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/ConflictSolverState.h"
#include "ui/ConflictComparison.h"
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
#include <QTimer>
#include <QMessageBox>
#include <QComboBox>
#include <QCheckBox>
#include <QAbstractButton>
#include <QSignalSpy>
#include <QScopeGuard>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <sys/resource.h>
#endif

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
  static void answerNextQuestion(QMessageBox::StandardButton answer) {
    QTimer::singleShot(0, [answer] {
      auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      if (box && box->button(answer)) box->button(answer)->click();
    });
  }
  static void discard(ConflictSolverDialog &dialog) {
    answerNextQuestion(QMessageBox::Discard);
    dialog.reject();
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
  void comparisonAnchorsConflictsAndIndependentChanges_data() {
    QTest::addColumn<QByteArray>("eol");
    QTest::newRow("LF") << QByteArray("\n");
    QTest::newRow("CRLF") << QByteArray("\r\n");
  }
  void comparisonAnchorsConflictsAndIndependentChanges() {
    QFETCH(QByteArray, eol);
    QByteArray source = "header\nours\ncontext\nours\nlocal\nend";
    QByteArray result = "header\nours\ncontext\n<<<<<<< HEAD\nours\n=======\ntheirs\n>>>>>>> incoming\nmerged\nend";
    source.replace("\n", eol); result.replace("\n", eol);
    const auto markers = git::ConflictSolverState::conflictBlocks(result);
    QCOMPARE(markers.size(), 1);
    const auto comparison = conflict::compare(source, result, markers, 0);
    QCOMPARE(comparison.spans.size(), 2);
    QCOMPARE(comparison.blocks.size(), 1);
    const auto &conflictSpan = comparison.spans.first();
    QCOMPARE(conflictSpan.kind, DiffConnections::Conflict);
    QCOMPARE(conflictSpan.conflictIndex, 0);
    QCOMPARE(conflictSpan.sourceStart, 3); // second-identical source line
    QCOMPARE(conflictSpan.sourceCount, 1);
    QCOMPARE(conflictSpan.resultStart, 3);
    QCOMPARE(conflictSpan.resultCount, 5);
    const auto &ordinary = comparison.blocks.first();
    QCOMPARE(ordinary.indexStart, 4);
    QCOMPARE(ordinary.indexCount, 1);
    QCOMPARE(ordinary.sourceStart, 8);
    QCOMPARE(ordinary.sourceCount, 1);
    QCOMPARE(conflict::mapLine(comparison, false, 5), 9);
    QCOMPARE(conflict::mapLine(comparison, true, 9), 5);
  }
  void ordinaryChangeCanBeTakenAndUndoneWithoutConsumingConflict() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    QByteArray base = "header\n";
    for (int row = 0; row < 12; ++row) base += "context " + QByteArray::number(row) + '\n';
    base += "base block\nend\n";
    auto ours = base, theirs = base;
    ours.replace("base block", "left block");
    theirs.replace("base block", "right block");
    fixture(root, base, ours, theirs);
    const auto path = QDir(root).filePath("conflict.txt");
    auto working = read(path);
    working.replace("header", "manual header");
    write(path, working);
    const auto index = read(repo->dir().filePath("index"));
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show();
    auto result = dialog.findChild<TextEditor *>("ConflictResult");
    auto blocks = dialog.findChild<QComboBox *>("ConflictBlocks");
    auto previous = dialog.findChild<QPushButton *>("ConflictPreviousChange");
    auto take = dialog.findChild<QPushButton *>("ConflictTakeLeft");
    auto both = dialog.findChild<QPushButton *>("ConflictTakeBoth");
    QVERIFY(result && blocks && previous && take && both);
    QCOMPARE(blocks->count(), 1);
    previous->click();
    QTRY_COMPARE(blocks->currentIndex(), -1);
    QVERIFY(take->isEnabled() && !both->isEnabled());
    take->click();
    auto expected = working; expected.replace("manual header", "header");
    QCOMPARE(result->get_text_range(0, result->textLength()), expected);
    QCOMPARE(blocks->count(), 1);
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    result->undo();
    QCOMPARE(result->get_text_range(0, result->textLength()), working);
    QCOMPARE(read(path), working);
    QCOMPARE(read(repo->dir().filePath("index")), index);
    dialog.reject();
  }
  void partialWorkingSaveReopensWithoutResolving_data() {
    QTest::addColumn<bool>("crlf");
    QTest::newRow("LF") << false; QTest::newRow("CRLF") << true;
  }
  void partialWorkingSaveReopensWithoutResolving() {
    QFETCH(bool, crlf);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    write(QDir(root).filePath(".gitattributes"), "conflict.txt -text\n");
    const QByteArray eol = crlf ? "\r\n" : "\n";
    QByteArray base = QByteArray::fromHex("efbbbf") + "header" + eol + "first base" + eol;
    for (int i = 0; i < 14; ++i) base += "context " + QByteArray::number(i) + eol;
    base += "last base";
    auto ours = base, theirs = base;
    ours.replace("first base", "first left"); ours.replace("last base", "last left");
    theirs.replace("first base", "first right"); theirs.replace("last base", "last right");
    fixture(root, base, ours, theirs);
    git::ConflictSolverSnapshot original;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", original).isEmpty());
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show();
    QTRY_VERIFY(dialog.isVisible());
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 2);
    dialog.findChild<QPushButton *>("ConflictTakeLeft")->click();
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 1);
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    const auto partial = editor->get_text_range(0, editor->textLength());
    QVERIFY(partial.contains("first left")); QVERIFY(partial.contains("<<<<<<<"));
    write(QDir(root).filePath("other.txt"), "unrelated staged\n"); git(root, {"add", "other.txt"});
    write(QDir(root).filePath("other.txt"), "unrelated working\n");
    const auto indexBytes = read(original.indexPath), refs = git(root, {"show-ref"});
    const auto unmerged = git(root, {"ls-files", "--unmerged", "-z"});
    QSignalSpy saved(&dialog, &ConflictSolverDialog::workingSaved), resolved(&dialog, &ConflictSolverDialog::resolved);
    editor->QWidget::setFocus(Qt::OtherFocusReason); dialog.activateWindow();
    QTRY_VERIFY(editor->hasFocus());
    QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
    QTRY_COMPARE(saved.count(), 1);
    QCOMPARE(resolved.count(), 0); QVERIFY(dialog.isVisible());
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), partial);
    QCOMPARE(read(original.indexPath), indexBytes);
    QCOMPARE(git(root, {"ls-files", "--unmerged", "-z"}), unmerged);
    QCOMPARE(git(root, {"show-ref"}), refs);
    QProcess continuation; continuation.start("git", {"-C", root, "-c", "core.editor=true", "merge", "--continue"});
    QVERIFY(continuation.waitForFinished(30000)); QVERIFY(continuation.exitCode() != 0);
    QCOMPARE(git(root, {"show-ref"}), refs);
    dialog.reject(); QVERIFY(!dialog.isVisible());
    git::ConflictSolverSnapshot reopened;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", reopened).isEmpty());
    QCOMPARE(reopened.working.bytes, partial);
    QCOMPARE(reopened.base.bytes, original.base.bytes); QCOMPARE(reopened.ours.bytes, ours); QCOMPARE(reopened.theirs.bytes, theirs);
    ConflictSolverDialog fresh(repo, "conflict.txt"); fresh.show();
    QCOMPARE(fresh.findChild<QComboBox *>("ConflictBlocks")->count(), 1);
    fresh.findChild<QPushButton *>("ConflictTakeRight")->click();
    QVERIFY(fresh.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    fresh.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(fresh.result(), int(QDialog::Accepted));
    auto expected = ours; expected.replace("last left", "last right");
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), expected);
    QCOMPARE(git(root, {"show", ":conflict.txt"}), expected);
    QVERIFY(git(root, {"ls-files", "--unmerged"}).isEmpty());
    QCOMPARE(git(root, {"show", ":other.txt"}), QByteArray("unrelated staged\n"));
    QCOMPARE(read(QDir(root).filePath("other.txt")), QByteArray("unrelated working\n"));
    QVERIFY(QFileInfo::exists(QDir(root).filePath(".git/MERGE_HEAD")));
  }
  void closeOffersWorkingSaveDiscardAndCancel_data() {
    QTest::addColumn<int>("answer");
    QTest::newRow("save") << int(QMessageBox::Save);
    QTest::newRow("discard") << int(QMessageBox::Discard);
    QTest::newRow("cancel") << int(QMessageBox::Cancel);
  }
  void closeOffersWorkingSaveDiscardAndCancel() {
    QFETCH(int, answer);
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show();
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    const auto draft = QByteArray::fromHex("efbbbf") + "manual progress\r\n" + snapshot.working.bytes;
    editor->setTargetRange(0, editor->textLength()); editor->replaceTarget(draft.size(), draft.constData());
    const auto index = read(snapshot.indexPath);
    answerNextQuestion(static_cast<QMessageBox::StandardButton>(answer)); dialog.reject();
    QCOMPARE(dialog.isVisible(), answer == QMessageBox::Cancel);
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), answer == QMessageBox::Save ? draft : snapshot.working.bytes);
    QCOMPARE(read(snapshot.indexPath), index);
    QVERIFY(!git(root, {"ls-files", "--unmerged"}).isEmpty());
    if (answer == QMessageBox::Cancel) discard(dialog);
  }
  void workingSaveGuardsRetainDraftAndUnmergedIndex() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    auto result = snapshot.working; result.bytes = "manual prefix\r\n" + result.bytes;
    const auto index = read(snapshot.indexPath);
    write(snapshot.indexPath + ".lock", "foreign lock");
    QVERIFY(!git::ConflictSolverState::saveWorking(snapshot, result).isEmpty());
    QCOMPARE(read(snapshot.indexPath), index); QCOMPARE(read(QDir(root).filePath("conflict.txt")), snapshot.working.bytes);
    QVERIFY(QFile::remove(snapshot.indexPath + ".lock"));
    git(root, {"branch", "draft-other-head"}); git(root, {"symbolic-ref", "HEAD", "refs/heads/draft-other-head"});
    QVERIFY(!git::ConflictSolverState::saveWorking(snapshot, result).isEmpty());
    QCOMPARE(read(snapshot.indexPath), index); QCOMPARE(read(QDir(root).filePath("conflict.txt")), snapshot.working.bytes);
    git(root, {"symbolic-ref", "HEAD", QString::fromUtf8(snapshot.symbolicHead.trimmed())});
    write(QDir(root).filePath("conflict.txt"), "outside edit\n");
    QVERIFY(!git::ConflictSolverState::saveWorking(snapshot, result).isEmpty());
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("outside edit\n"));
    QCOMPARE(read(snapshot.indexPath), index);
    write(QDir(root).filePath("conflict.txt"), snapshot.working.bytes);
    git(root, {"add", "conflict.txt"}); const auto resolvedIndex = read(snapshot.indexPath);
    QVERIFY(!git::ConflictSolverState::saveWorking(snapshot, result).isEmpty());
    QCOMPARE(read(snapshot.indexPath), resolvedIndex); QCOMPARE(read(QDir(root).filePath("conflict.txt")), snapshot.working.bytes);
  }
#ifdef Q_OS_UNIX
  void workingSaveWriteFailureRetainsDraft() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    fixture(root, "base\n", "ours\n", "theirs\n", false, "protected/conflict.txt");
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "protected/conflict.txt", snapshot).isEmpty());
    auto result = snapshot.working; result.bytes = "retained partial draft\n" + result.bytes;
    const auto index = read(snapshot.indexPath);
    const auto working = read(QDir(root).filePath("protected/conflict.txt"));
    struct rlimit originalLimit;
    QVERIFY(getrlimit(RLIMIT_FSIZE, &originalLimit) == 0);
    struct sigaction originalSignal, ignoredSignal = {};
    ignoredSignal.sa_handler = SIG_IGN;
    sigemptyset(&ignoredSignal.sa_mask);
    QVERIFY(sigaction(SIGXFSZ, &ignoredSignal, &originalSignal) == 0);
    bool limited = false;
    int restoredLimit = -1, restoredSignal = -1;
    QString error;
    {
      const auto restore = qScopeGuard([&] {
        restoredLimit = setrlimit(RLIMIT_FSIZE, &originalLimit);
        restoredSignal = sigaction(SIGXFSZ, &originalSignal, nullptr);
      });
      auto limit = originalLimit;
      limit.rlim_cur = 0;
      limited = setrlimit(RLIMIT_FSIZE, &limit) == 0;
      // Unlike directory permissions, the file-size limit also constrains
      // privileged builders. Empty index.lock creation and Git reads succeed;
      // writing the nonempty Working draft to QSaveFile fails with EFBIG.
      if (limited) error = git::ConflictSolverState::saveWorking(snapshot, result);
    }
    QVERIFY(limited);
    QCOMPARE(restoredLimit, 0); QCOMPARE(restoredSignal, 0);
    QVERIFY2(!error.isEmpty(), "The Working draft must fail its actual filesystem write.");
    QCOMPARE(read(snapshot.indexPath), index);
    QCOMPARE(read(QDir(root).filePath("protected/conflict.txt")), working);
    QCOMPARE(snapshot.working.bytes, working);
    QVERIFY(!git(root, {"ls-files", "--unmerged"}).isEmpty());
  }
#endif
  void workingSaveUiFailureRetainsTextAndCanRetry() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show();
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    const auto draft = QByteArray::fromHex("efbbbf") + "partial user edit\r\n" + snapshot.working.bytes;
    editor->setTargetRange(0, editor->textLength()); editor->replaceTarget(draft.size(), draft.constData());
    QSignalSpy saved(&dialog, &ConflictSolverDialog::workingSaved), resolved(&dialog, &ConflictSolverDialog::resolved);
    const auto index = read(snapshot.indexPath);
    write(snapshot.indexPath + ".lock", "foreign lock");
    answerNextQuestion(QMessageBox::Save); dialog.reject();
    QTRY_VERIFY(dialog.findChild<QMessageBox *>("GitOperationErrorDialog"));
    QVERIFY(dialog.isVisible());
    QCOMPARE(saved.count(), 0); QCOMPARE(resolved.count(), 0);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), snapshot.working.bytes);
    QCOMPARE(read(snapshot.indexPath), index);
    dialog.findChild<QMessageBox *>("GitOperationErrorDialog")->accept();
    QVERIFY(QFile::remove(snapshot.indexPath + ".lock"));
    dialog.findChild<QPushButton *>("ConflictSaveWorking")->click();
    QCOMPARE(saved.count(), 1); QCOMPARE(resolved.count(), 0);
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), draft);
    QCOMPARE(read(snapshot.indexPath), index);
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveWorking")->isEnabled());
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    dialog.reject(); QVERIFY(!dialog.isVisible());
  }
  void perBlockChoicesPreserveCleanContextAndUndo_data() {
    QTest::addColumn<bool>("crlf");
    QTest::newRow("LF") << false;
    QTest::newRow("CRLF") << true;
  }
  void perBlockChoicesPreserveCleanContextAndUndo() {
    QFETCH(bool, crlf);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    write(QDir(root).filePath(".gitattributes"), "conflict.txt -text\n");
    QByteArray base = "header\nleft clean base\n";
    for (int n = 1; n <= 3; ++n) {
      base += "base " + QByteArray::number(n) + "\n";
      for (int context = 0; context < 12; ++context)
        base += "context " + QByteArray::number(n) + ":" + QByteArray::number(context) + "\n";
    }
    base += "right clean base\nlast without newline";
    auto ours = base, theirs = base;
    for (int n = 1; n <= 3; ++n) {
      ours.replace("base " + QByteArray::number(n) + "\n", "left " + QByteArray::number(n) + "\n");
      theirs.replace("base " + QByteArray::number(n) + "\n", "right " + QByteArray::number(n) + "\n");
    }
    ours.replace("left clean base", "left clean merged");
    theirs.replace("right clean base", "right clean merged");
    if (crlf) { base.replace("\n", "\r\n"); ours.replace("\n", "\r\n"); theirs.replace("\n", "\r\n"); }
    fixture(root, base, ours, theirs);
    const auto path = QDir(root).filePath("conflict.txt");
    auto working = read(path); working.replace("header", "manual existing draft"); write(path, working);
    const auto indexBefore = git(root, {"ls-files", "--stage", "-z"});
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show();
    QTRY_VERIFY(dialog.isVisible());
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    auto bytes = [&] { return editor->get_text_range(0, editor->textLength()); };
    QCOMPARE(bytes(), working);
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 3);
    QVERIFY(dialog.findChild<QLabel *>("ConflictRightLabel")->text().contains("conflict-other"));
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    auto click = [&](const char *name) { QTest::mouseClick(dialog.findChild<QPushButton *>(name), Qt::LeftButton); };
    click("ConflictNext");
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->currentIndex(), 1);
    QVERIFY(editor->selectionEnd() > editor->selectionStart());
    click("ConflictPrevious");
    click("ConflictTakeLeft");
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 2);
    click("ConflictUndo");
    QCOMPARE(bytes(), working);
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 3);
    click("ConflictRedo");
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 2);
    click("ConflictTakeRight");
    click("ConflictTakeBoth");
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 0);
    QVERIFY(dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    auto expected = base;
    expected.replace("header", "manual existing draft");
    expected.replace("left clean base", "left clean merged"); expected.replace("right clean base", "right clean merged");
    const QByteArray eol = crlf ? "\r\n" : "\n";
    expected.replace("base 1" + eol, "left 1" + eol);
    expected.replace("base 2" + eol, "right 2" + eol);
    expected.replace("base 3" + eol, "left 3" + eol + "right 3" + eol);
    QCOMPARE(bytes(), expected);
    // Native typing and Undo remain available after all block decisions.
    editor->setTargetRange(0, 0); editor->replaceTarget(7, "manual ");
    QCOMPARE(bytes(), QByteArray("manual ") + expected);
    editor->undo(); QCOMPARE(bytes(), expected);
    answerNextQuestion(QMessageBox::Cancel);
    dialog.findChild<QPushButton *>("ConflictUseOurs")->click();
    QCOMPARE(bytes(), expected);
    answerNextQuestion(QMessageBox::Yes);
    dialog.findChild<QPushButton *>("ConflictUseOurs")->click();
    QCOMPARE(bytes(), ours);
    click("ConflictUndo"); QCOMPARE(bytes(), expected);
    QCOMPARE(read(path), working); QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), indexBefore);
    answerNextQuestion(QMessageBox::Cancel); dialog.reject();
    QVERIFY(dialog.isVisible()); QCOMPARE(bytes(), expected);
    const auto screenshotDir = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshotDir.isEmpty() && !crlf) {
      QDir().mkpath(screenshotDir);
      QVERIFY(dialog.grab().save(QDir(screenshotDir).filePath("conflict-resolved-draft.png")));
    }
    click("ConflictSaveResolved"); QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QCOMPARE(read(path), expected); QCOMPARE(git(root, {"show", ":conflict.txt"}), expected);
    QVERIFY(git(root, {"ls-files", "--unmerged"}).isEmpty());
  }
  void fullContextLayoutAndReverseBothKeepDraft_data() {
    QTest::addColumn<bool>("crlf");
    QTest::newRow("LF") << false;
    QTest::newRow("CRLF") << true;
  }
  void fullContextLayoutAndReverseBothKeepDraft() {
    QFETCH(bool, crlf);
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    write(QDir(root).filePath(".gitattributes"), "conflict.txt -text\n");
    git(root, {"config", "merge.conflictStyle", "merge"});
    const QByteArray eol = crlf ? "\r\n" : "\n";
    QByteArray base = "header" + eol + eol + "first base" + eol;
    for (int row = 0; row < 120; ++row)
      base += "middle " + QByteArray::number(row) + eol;
    base += "second base" + eol;
    for (int row = 0; row < 120; ++row)
      base += "tail " + QByteArray::number(row) + eol;
    base += "clean base" + eol + eol + "last without newline";
    auto ours = base, theirs = base;
    ours.replace("first base" + eol, "first left" + eol + "extra left" + eol);
    theirs.replace("first base" + eol, "first right" + eol);
    ours.replace("second base", "second left");
    theirs.replace("second base", "second right");
    theirs.replace("clean base", "clean automatically merged");
    fixture(root, base, ours, theirs);
    const auto path = QDir(root).filePath("conflict.txt");
    git::ConflictSolverSnapshot snapshot;
    QVERIFY(git::ConflictSolverState::load(root, "conflict.txt", snapshot).isEmpty());
    const auto indexBefore = read(snapshot.indexPath);
    const auto unmergedBefore = git(root, {"ls-files", "--unmerged", "-z"});
    const auto refsBefore = git(root, {"show-ref"});
    const auto working = snapshot.working.bytes;
    const auto originalBlocks = git::ConflictSolverState::conflictBlocks(working, snapshot);
    QCOMPARE(originalBlocks.size(), 2);
    ConflictSolverDialog dialog(repo, "conflict.txt");
    dialog.resize(1200, 750);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    auto left = dialog.findChild<TextEditor *>("ConflictOurs");
    auto right = dialog.findChild<TextEditor *>("ConflictTheirs");
    auto common = dialog.findChild<TextEditor *>("ConflictBase");
    auto result = dialog.findChild<TextEditor *>("ConflictResult");
    auto mode = dialog.findChild<QComboBox *>("ConflictLayout");
    auto blocks = dialog.findChild<QComboBox *>("ConflictBlocks");
    auto showBase = dialog.findChild<QCheckBox *>("ConflictShowBase");
    auto leftGutter = dialog.findChild<QWidget *>("ConflictLeftConnections");
    auto rightGutter = dialog.findChild<QWidget *>("ConflictRightConnections");
    QVERIFY(left && right && common && result && mode && blocks && showBase && leftGutter && rightGutter);
    auto bytes = [](TextEditor *editor) { return editor->get_text_range(0, editor->textLength()); };
    auto top = [](TextEditor *editor) { return int(editor->docLineFromVisible(editor->firstVisibleLine())); };
    auto rowOf = [&](TextEditor *editor, const QByteArray &needle) {
      return int(editor->lineFromPosition(bytes(editor).indexOf(needle)));
    };
    QCOMPARE(mode->count(), 4);
    QCOMPARE(mode->currentIndex(), 0);
    QCOMPARE(blocks->count(), 2);
    QVERIFY(left->readOnly() && right->readOnly() && common->readOnly() && !result->readOnly());
    QTRY_VERIFY(left->isVisible() && result->isVisible() && right->isVisible());
    QTRY_VERIFY(leftGutter->isVisible() && rightGutter->isVisible());
    QVERIFY(!common->isVisible());
    // No synthetic blank lines or selected-block-only views are permissible.
    QCOMPARE(bytes(left), ours);
    QCOMPARE(bytes(right), theirs);
    QCOMPARE(bytes(common), base);
    QCOMPARE(bytes(result), working);
    for (auto editor : {left, right, result, common})
      QVERIFY(editor->marginWidthN(TextEditor::LineNumber) > 0);
    QTRY_VERIFY(left->mapTo(&dialog, QPoint()).x() < result->mapTo(&dialog, QPoint()).x());
    QTRY_VERIFY(result->mapTo(&dialog, QPoint()).x() < right->mapTo(&dialog, QPoint()).x());
    blocks->setCurrentIndex(1);
    QCOMPARE(blocks->currentIndex(), 1);
    QVERIFY(result->selectionEnd() > result->selectionStart());
    QCOMPARE(bytes(left), ours);
    QCOMPARE(bytes(right), theirs);
    QCOMPARE(bytes(result), working);
    // Beyond the first unequal-length conflict, matching context has
    // different source and result line numbers. Link by content, not offset.
    const auto leftRow = rowOf(left, "middle 45" + eol);
    const auto rightRow = rowOf(right, "middle 45" + eol);
    const auto resultRow = rowOf(result, "middle 45" + eol);
    QVERIFY(leftRow != rightRow && leftRow != resultRow && rightRow != resultRow);
    left->setFirstVisibleLine(left->visibleFromDocLine(leftRow));
    QTRY_COMPARE(top(left), leftRow);
    QTRY_COMPARE(top(result), resultRow);
    QTRY_COMPARE(top(right), rightRow);
    result->setFirstVisibleLine(result->visibleFromDocLine(rowOf(result, "middle 60" + eol)));
    QTRY_COMPARE(top(left), rowOf(left, "middle 60" + eol));
    QTRY_COMPARE(top(right), rowOf(right, "middle 60" + eol));
    // A manual draft plus a nonfirst block decision must survive layout changes.
    blocks->setCurrentIndex(1);
    const auto second = originalBlocks[1];
    auto reversed = working;
    reversed.replace(second.start, second.length, "second right" + eol + "second left" + eol);
    auto reverse = dialog.findChild<QPushButton *>("ConflictTakeBothReverse");
    QVERIFY(reverse && reverse->isEnabled());
    reverse->click();
    QTRY_COMPARE(bytes(result), reversed);
    QCOMPARE(blocks->count(), 1);
    const QByteArray manual = "manual unsaved" + eol;
    result->setTargetRange(0, 0);
    result->replaceTarget(manual.size(), manual.constData());
    QCOMPARE(bytes(result), manual + reversed);
    QCOMPARE(read(path), working);
    QCOMPARE(read(snapshot.indexPath), indexBefore);
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    for (int layout : {1, 2, 3, 0}) {
      mode->setCurrentIndex(layout);
      QTRY_VERIFY(result->isVisible());
      QTRY_COMPARE(left->isVisible(), layout != 2);
      QTRY_COMPARE(right->isVisible(), layout != 1);
      QCOMPARE(bytes(result), manual + reversed);
      QCOMPARE(bytes(left), ours);
      QCOMPARE(bytes(right), theirs);
      QCOMPARE(blocks->count(), 1);
      if (layout == 3) {
        QTRY_VERIFY(left->mapTo(&dialog, QPoint()).y() < result->mapTo(&dialog, QPoint()).y());
        QTRY_VERIFY(right->mapTo(&dialog, QPoint()).y() < result->mapTo(&dialog, QPoint()).y());
      }
      if (!shots.isEmpty() && !crlf) {
        // Capture the final comparison, not the intermediate debounced draft.
        QTRY_VERIFY(dialog.findChild<QLabel *>("ConflictChangePosition")->text().contains(" / "));
        if (layout == 0)
          QTRY_VERIFY(dialog.findChild<QAbstractButton *>("ConflictAcceptLeft_0") &&
              dialog.findChild<QAbstractButton *>("ConflictAcceptLeft_0")->isVisible());
        QVERIFY(QDir().mkpath(shots));
        QVERIFY(dialog.grab().save(QDir(shots).filePath(QString("conflict-layout-%1.png").arg(layout))));
      }
    }
    showBase->setChecked(true);
    QTRY_VERIFY(common->isVisible());
    QCOMPARE(bytes(common), base);
    QCOMPARE(bytes(result), manual + reversed);
    showBase->setChecked(false);
    QTRY_VERIFY(!common->isVisible());
    // Undo/Redo still hold both independent edits after the pane rebuilds.
    result->undo();
    QCOMPARE(bytes(result), reversed);
    result->undo();
    QCOMPARE(bytes(result), working);
    QCOMPARE(blocks->count(), 2);
    result->redo();
    QCOMPARE(bytes(result), reversed);
    result->redo();
    QCOMPARE(bytes(result), manual + reversed);
    QCOMPARE(blocks->count(), 1);
    QCOMPARE(read(path), working);
    QCOMPARE(read(snapshot.indexPath), indexBefore);
    QSignalSpy saved(&dialog, &ConflictSolverDialog::workingSaved), resolved(&dialog, &ConflictSolverDialog::resolved);
    dialog.findChild<QPushButton *>("ConflictSaveWorking")->click();
    QCOMPARE(saved.count(), 1);
    QCOMPARE(resolved.count(), 0);
    QCOMPARE(read(path), manual + reversed);
    QCOMPARE(read(snapshot.indexPath), indexBefore);
    QCOMPARE(git(root, {"ls-files", "--unmerged", "-z"}), unmergedBefore);
    QVERIFY(!dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    // Accept from the still-unresolved first block, independently of the
    // previous selection. The other decision and manual draft remain intact.
    blocks->setCurrentIndex(0);
    left->setFirstVisibleLine(0);
    right->setFirstVisibleLine(0);
    result->setFirstVisibleLine(0);
    QTRY_VERIFY(dialog.findChild<QAbstractButton *>("ConflictAcceptRight_0") &&
                dialog.findChild<QAbstractButton *>("ConflictAcceptRight_0")->isVisible());
    auto rightAccept = dialog.findChild<QAbstractButton *>("ConflictAcceptRight_0");
    QVERIFY(rightGutter->rect().contains(rightAccept->geometry()));
    rightAccept->click();
    const auto first = originalBlocks[0];
    auto rightExpected = manual + reversed;
    rightExpected.replace(manual.size() + first.start, first.length, "first right" + eol);
    QCOMPARE(bytes(result), rightExpected);
    QCOMPARE(blocks->count(), 0);
    result->undo();
    QCOMPARE(bytes(result), manual + reversed);
    QCOMPARE(blocks->count(), 1);
    blocks->setCurrentIndex(0);
    QTRY_VERIFY(dialog.findChild<QAbstractButton *>("ConflictAcceptLeft_0") &&
                dialog.findChild<QAbstractButton *>("ConflictAcceptLeft_0")->isVisible());
    dialog.findChild<QAbstractButton *>("ConflictAcceptLeft_0")->click();
    auto expected = manual + reversed;
    expected.replace(manual.size() + first.start, first.length, "first left" + eol + "extra left" + eol);
    QTRY_COMPARE(bytes(result), expected);
    QCOMPARE(blocks->count(), 0);
    QVERIFY(dialog.findChild<QPushButton *>("ConflictSaveResolved")->isEnabled());
    QCOMPARE(read(path), manual + reversed);
    QCOMPARE(read(snapshot.indexPath), indexBefore);
    dialog.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QCOMPARE(resolved.count(), 1);
    QCOMPARE(read(path), expected);
    QCOMPARE(git(root, {"show", ":conflict.txt"}), expected);
    QVERIFY(git(root, {"ls-files", "--unmerged"}).isEmpty());
    QCOMPARE(git(root, {"show-ref"}), refsBefore);
    QVERIFY(QFileInfo::exists(QDir(root).filePath(".git/MERGE_HEAD")));
  }
  void rebaseExplainsReversedSources() {
    Test::ScratchRepository repo; const auto root = repo->workdir().path(); fixture(root);
    git(root, {"merge", "--abort"});
    git(root, {"-c", "commit.gpgsign=false", "rebase", "conflict-other"}, true);
    QVERIFY(!git(root, {"ls-files", "--unmerged"}).isEmpty());
    ConflictSolverDialog dialog(repo, "conflict.txt");
    QVERIFY(dialog.findChild<QLabel *>("ConflictRebaseExplanation"));
    QVERIFY(dialog.findChild<QLabel *>("ConflictLeftLabel")->text().contains("conflict-other"));
    QCOMPARE(dialog.findChild<TextEditor *>("ConflictOurs")->get_text_range(0, dialog.findChild<TextEditor *>("ConflictOurs")->textLength()), QByteArray("theirs\n"));
    QTest::mouseClick(dialog.findChild<QPushButton *>("ConflictTakeRight"), Qt::LeftButton);
    dialog.findChild<QPushButton *>("ConflictSaveResolved")->click();
    QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("ours\n"));
    // Resolving one file never continues the owning operation implicitly.
    QVERIFY(QFileInfo::exists(QDir(root).filePath(".git/rebase-merge")));
  }
  void finalBlockRetainsSourceEof_data() {
    QTest::addColumn<bool>("crlf"); QTest::addColumn<int>("choice");
    for (bool crlf : {false, true})
      for (int choice = 0; choice < 4; ++choice)
        QTest::newRow(qPrintable(QString("%1-%2").arg(crlf ? "CRLF" : "LF").arg(choice))) << crlf << choice;
  }
  void finalBlockRetainsSourceEof() {
    QFETCH(bool, crlf); QFETCH(int, choice);
    Test::ScratchRepository repo; const auto root = repo->workdir().path();
    write(QDir(root).filePath(".gitattributes"), "conflict.txt -text\n");
    const QByteArray eol = crlf ? "\r\n" : "\n";
    QByteArray prefix = "header" + eol + "clean base" + eol;
    for (int row = 0; row < 14; ++row) prefix += "context " + QByteArray::number(row) + eol;
    const auto base = prefix + "base final";
    auto ours = prefix + "left final"; ours.replace("clean base", "clean automatically merged");
    const auto theirs = prefix + "right final";
    fixture(root, base, ours, theirs);
    const auto path = QDir(root).filePath("conflict.txt");
    auto working = read(path); working.replace("header", "manual existing header"); write(path, working);
    ConflictSolverDialog dialog(repo, "conflict.txt"); dialog.show(); QTRY_VERIFY(dialog.isVisible());
    auto editor = dialog.findChild<TextEditor *>("ConflictResult");
    auto bytes = [&] { return editor->get_text_range(0, editor->textLength()); };
    QCOMPARE(bytes(), working);
    QCOMPARE(dialog.findChild<QComboBox *>("ConflictBlocks")->count(), 1);
    const char *buttons[]{"ConflictTakeLeft", "ConflictTakeRight", "ConflictTakeBoth", "ConflictTakeBothReverse"};
    QTest::mouseClick(dialog.findChild<QPushButton *>(buttons[choice]), Qt::LeftButton);
    auto expected = prefix;
    expected.replace("header", "manual existing header"); expected.replace("clean base", "clean automatically merged");
    expected += choice == 0 ? QByteArray("left final") : choice == 1 ? QByteArray("right final")
        : choice == 2 ? QByteArray("left final") + eol + "right final" : QByteArray("right final") + eol + "left final";
    QCOMPARE(bytes(), expected); QVERIFY(!bytes().endsWith('\n'));
    QTest::mouseClick(dialog.findChild<QPushButton *>("ConflictUndo"), Qt::LeftButton); QCOMPARE(bytes(), working);
    QTest::mouseClick(dialog.findChild<QPushButton *>("ConflictRedo"), Qt::LeftButton); QCOMPARE(bytes(), expected);
    QTest::mouseClick(dialog.findChild<QPushButton *>("ConflictSaveResolved"), Qt::LeftButton);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
    QCOMPARE(read(path), expected); QCOMPARE(git(root, {"show", ":conflict.txt"}), expected);
  }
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
    // The operation error opens via a queued callback. Acknowledge it before
    // opening the discard confirmation, so it cannot steal that modal timer.
    QTRY_VERIFY(dialog.findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto operationError = dialog.findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(operationError->button(QMessageBox::Close));
    QTest::mouseClick(operationError->button(QMessageBox::Close), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    discard(dialog);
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
    const auto screenshotDir = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshotDir.isEmpty()) {
      QDir().mkpath(screenshotDir);
      QVERIFY(dialog->grab().save(QDir(screenshotDir).filePath(history ? "conflict-history.png" : "conflict-main.png")));
    }
    QTest::mouseClick(dialog->findChild<QPushButton *>("ConflictTakeRight"), Qt::LeftButton); discard(*dialog);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), indexBytes); QCOMPARE(read(QDir(root).filePath("conflict.txt")), workingBytes);
    window->activateWindow(); open(); QTRY_VERIFY(window->findChild<ConflictSolverDialog *>());
    dialog = window->findChild<ConflictSolverDialog *>();
    QTest::mouseClick(dialog->findChild<QPushButton *>("ConflictTakeRight"), Qt::LeftButton);
    QTest::mouseClick(dialog->findChild<QPushButton *>("ConflictSaveResolved"), Qt::LeftButton);
    QCOMPARE(git(root, {"show", ":conflict.txt"}), QByteArray("theirs\n"));
    QCOMPARE(read(QDir(root).filePath("conflict.txt")), QByteArray("theirs\n"));
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestConflictSolver)
#include "ConflictSolver.moc"
