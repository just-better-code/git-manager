// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/IndexEditorDialog.h"
#include "editor/TextEditor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>

class TestIndexEditorNavigation : public QObject {
  Q_OBJECT
  struct Content { QByteArray head, index, working, indexFile; };
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
    return file.readAll();
  }
  static Content prepare(Test::ScratchRepository &repo) {
    Content result;
    for (int i = 0; i < 220; ++i)
      result.head += "line " + QByteArray::number(i) + (i == 20 ? " " + QByteArray(400, 'x') : QByteArray()) + '\n';
    const auto path = repo->workdir().filePath("sample.txt");
    write(path, result.head);
    repo->index().setStaged({"sample.txt"}, true);
    if (!repo->commit("Index navigation fixture")) qFatal("Fixture commit failed");
    result.index = result.head;
    QByteArray inserted;
    for (int i = 0; i < 30; ++i) inserted += "staged " + QByteArray::number(i) + '\n';
    result.index.replace("line 39\n", "line 39\n" + inserted);
    write(path, result.index);
    repo->index().setStaged({"sample.txt"}, true);
    result.working = result.index;
    inserted.clear();
    for (int i = 0; i < 50; ++i) inserted += "local " + QByteArray::number(i) + '\n';
    result.working.replace("line 89\n", "line 89\n" + inserted);
    for (int i = 139; i < 147; ++i) result.working.replace("line " + QByteArray::number(i) + '\n', "");
    write(path, result.working);
    result.indexFile = read(repo->dir().filePath("index"));
    return result;
  }
  static TextEditor *pane(IndexEditorDialog &dialog, int side) {
    return dialog.findChild<TextEditor *>(QStringList{"IndexEditorHead", "IndexEditorIndex", "IndexEditorWorking"}[side]);
  }
  static QByteArray bytes(TextEditor *editor) { return editor->get_text_range(0, editor->textLength()); }
  static int top(TextEditor *editor) { return editor->docLineFromVisible(editor->firstVisibleLine()); }
private slots:
  void scrollsThroughSourceCorrespondenceAndCanBeUnlinked() {
    Test::ScratchRepository repo;
    const auto content = prepare(repo);
    IndexEditorDialog dialog(repo, "sample.txt");
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QLabel *>("IndexEditorStatus")->text().startsWith("Ready."), 10000);
    for (int side = 0; side < 3; ++side) pane(dialog, side)->setWrapMode(SC_WRAP_NONE);
    auto head = pane(dialog, 0), index = pane(dialog, 1), working = pane(dialog, 2);
    QCOMPARE(bytes(head), content.head);
    QCOMPARE(bytes(index), content.index);
    QCOMPARE(bytes(working), content.working);
    working->setFirstVisibleLine(150);
    QTRY_COMPARE(top(index), 120);
    QCOMPARE(top(head), 90);
    working->setFirstVisibleLine(190);
    QTRY_COMPARE(top(index), 140);
    QCOMPARE(top(head), 110);
    index->setFirstVisibleLine(190);
    QTRY_COMPARE(top(head), 160);
    QCOMPARE(top(working), 232);
    head->setFirstVisibleLine(150);
    QTRY_COMPARE(top(index), 180);
    QCOMPARE(top(working), 222);
    auto linked = dialog.findChild<QCheckBox *>("IndexEditorLinkScroll");
    linked->setChecked(false);
    working->setFirstVisibleLine(200);
    QCOMPARE(top(index), 180);
    QCOMPARE(top(head), 150);
    linked->setChecked(true);
    QTRY_COMPARE(top(index), 150);
    QCOMPARE(top(head), 120);
    QCOMPARE(read(repo->dir().filePath("index")), content.indexFile);
    QCOMPARE(read(repo->workdir().filePath("sample.txt")), content.working);
    dialog.reject();
  }
  void navigationOverviewAndUndoKeepIndependentDrafts() {
    Test::ScratchRepository repo;
    const auto content = prepare(repo);
    IndexEditorDialog dialog(repo, "sample.txt");
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QLabel *>("IndexEditorStatus")->text().startsWith("Ready."), 10000);
    auto pair = dialog.findChild<QComboBox *>("IndexEditorNavigationPair");
    auto next = dialog.findChild<QToolButton *>("IndexEditorNextChange");
    auto previous = dialog.findChild<QToolButton *>("IndexEditorPreviousChange");
    auto index = pane(dialog, 1), working = pane(dialog, 2);
    pair->setCurrentIndex(1);
    next->click();
    QCOMPARE(index->lineFromPosition(index->currentPos()), 120);
    QCOMPARE(working->lineFromPosition(working->currentPos()), 120);
    next->click();
    QCOMPARE(index->lineFromPosition(index->currentPos()), 169);
    QCOMPARE(working->lineFromPosition(working->currentPos()), 219);
    previous->click();
    QCOMPARE(index->lineFromPosition(index->currentPos()), 120);
    auto overview = dialog.findChild<QWidget *>("IndexEditorOverview");
    QVERIFY(overview && overview->isVisible());
    QTest::mouseClick(overview, Qt::LeftButton, Qt::NoModifier, QPoint(5, 10));
    QCOMPARE(pair->currentIndex(), 0);
    QCOMPARE(index->lineFromPosition(index->currentPos()), 40);
    QCOMPARE(pane(dialog, 0)->lineFromPosition(pane(dialog, 0)->currentPos()), 40);
    index->beginUndoAction();
    index->setTargetRange(0, 0);
    const QByteArray prefix("draft prefix\n");
    index->replaceTarget(prefix.size(), prefix.constData());
    index->endUndoAction();
    QTRY_COMPARE(dialog.findChild<QComboBox *>("HeadIndexBlocks")->count(), 2);
    QVERIFY(index->modify());
    pair->setCurrentIndex(1);
    next->click();
    QCOMPARE(bytes(index), prefix + content.index);
    QCOMPARE(bytes(working), content.working);
    QVERIFY(dialog.findChild<QPushButton *>("SaveIndexDraft")->isEnabled());
    QVERIFY(!dialog.findChild<QPushButton *>("SaveWorkingDraft")->isEnabled());
    index->undo();
    QTRY_COMPARE(dialog.findChild<QComboBox *>("HeadIndexBlocks")->count(), 1);
    QCOMPARE(bytes(index), content.index);
    QVERIFY(!index->modify());
    dialog.findChild<QComboBox *>("WorkingIndexBlocks")->setCurrentIndex(0);
    dialog.findChild<QPushButton *>("TakeWorkingBlock")->click();
    QVERIFY(bytes(index) != content.index);
    QCOMPARE(bytes(working), content.working);
    index->undo();
    QCOMPARE(bytes(index), content.index);
    QVERIFY(!index->modify());
    QTRY_COMPARE(dialog.findChild<QComboBox *>("WorkingIndexBlocks")->count(), 2);
    QTRY_VERIFY(next->isEnabled());
    pair->setCurrentIndex(0);
    next->click();
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(dialog.grab().save(QDir(shots).filePath("index-editor-navigation.png")));
    }
    QCOMPARE(read(repo->dir().filePath("index")), content.indexFile);
    QCOMPARE(read(repo->workdir().filePath("sample.txt")), content.working);
    dialog.reject();
  }
  void nativeWrapAndHiddenLinesUseDocumentCoordinates() {
    Test::ScratchRepository repo;
    const auto content = prepare(repo);
    IndexEditorDialog dialog(repo, "sample.txt");
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QLabel *>("IndexEditorStatus")->text().startsWith("Ready."), 10000);
    for (int side = 0; side < 3; ++side) pane(dialog, side)->setWrapMode(SC_WRAP_WORD);
    for (int side = 0; side < 3; ++side) QTRY_VERIFY(pane(dialog, side)->wrapCount(20) >= 3);
    auto source = pane(dialog, 2);
    source->setFirstVisibleLine(source->visibleFromDocLine(20) + 2);
    for (int side = 0; side < 3; ++side) {
      QTRY_COMPARE(top(pane(dialog, side)), 20);
      QCOMPARE(pane(dialog, side)->firstVisibleLine() - pane(dialog, side)->visibleFromDocLine(20), 2);
    }
    for (int side = 0; side < 3; ++side) pane(dialog, side)->setWrapMode(SC_WRAP_NONE);
    auto head = pane(dialog, 0), index = pane(dialog, 1);
    head->hideLines(25, 39);
    index->setFirstVisibleLine(index->visibleFromDocLine(70));
    QTRY_COMPARE(top(head), 40);
    QCOMPARE(top(source), 70);
    QCOMPARE(bytes(index), content.index);
    QCOMPARE(read(repo->dir().filePath("index")), content.indexFile);
    dialog.reject();
  }
};
TEST_MAIN(TestIndexEditorNavigation)
#include "IndexEditorNavigation.moc"
