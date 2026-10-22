// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/SideBySideDiff.h"
#include <QPlainTextEdit>
#include <QFile>
#include "git/Commit.h"
#include "git/Reference.h"
#include "git/Tree.h"

class TestSideBySideDiff : public QObject {
  Q_OBJECT
private slots:
  void alignsInsertionsAndRemovals() {
    SideBySideDiff view;
    view.setPatch(git::Patch::fromBuffers("first\nold\nlast\n", "first\nnew\nextra\nlast\n",
                                         "example.txt", "example.txt"));
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    auto after = view.findChild<QPlainTextEdit *>("DiffNew");
    QCOMPARE(before->blockCount(), after->blockCount());
    QVERIFY(before->toPlainText().contains("old"));
    QVERIFY(!before->toPlainText().contains("extra"));
    QVERIFY(after->toPlainText().contains("extra"));
    QCOMPARE(view.changeCount(), 1);
    QVERIFY(!before->extraSelections().isEmpty());
    QVERIFY(!after->extraSelections().isEmpty());
  }
  void resetsSelectionOnNewFile() {
    SideBySideDiff view;
    view.setPatch(git::Patch::fromBuffers("a\n", "b\n"));
    QCOMPARE(view.changeCount(), 1);
    view.setPatch(git::Patch());
    QCOMPARE(view.changeCount(), 0);
    view.navigateChange();
    QVERIFY(view.findChild<QPlainTextEdit *>("DiffNew")->toPlainText().isEmpty());
    QVERIFY(view.findChild<QPlainTextEdit *>("DiffOld")->extraSelections().isEmpty());
  }
  void highlightsSeparateWordsAndSearchesRemovedText() {
    SideBySideDiff view;
    const auto patch = git::Patch::fromBuffers("auto value = left + common + right;\n",
                                               "auto value = first + common + last;\n");
    view.setPatch(patch);
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    auto after = view.findChild<QPlainTextEdit *>("DiffNew");
    QStringList removed, added;
    for (const auto &selection : before->extraSelections())
      if (selection.cursor.hasSelection()) removed << selection.cursor.selectedText();
    for (const auto &selection : after->extraSelections())
      if (selection.cursor.hasSelection()) added << selection.cursor.selectedText();
    QCOMPARE(removed, QStringList({"left", "right"}));
    QCOMPARE(added, QStringList({"first", "last"}));
    view.find("left");
    QCOMPARE(before->textCursor().selectedText(), QString("left"));
    view.setHighlightWords(false);
    view.setPatch(patch);
    QCOMPARE(before->extraSelections().size(), 1);
    QCOMPARE(after->extraSelections().size(), 1);
  }
  void displayOptionsPreserveGitContent() {
    Test::ScratchRepository repo;
    auto write = [&repo](const QByteArray &content) {
      QFile file(repo->workdir().filePath("example.txt"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(content), content.size());
    };
    QByteArray original;
    for (int i = 0; i < 30; ++i) original += "line " + QByteArray::number(i) + "\n";
    write(original);
    repo->index().setStaged({"example.txt"}, true);
    QVERIFY(repo->commit("Initial context"));
    QByteArray changed = original;
    changed.replace("line 15\n", "changed 15\n");
    write(changed);
    auto diff = repo->diffIndexToWorkdir();
    QVERIFY(diff.isValid());
    auto patch = diff.patch(diff.indexOf("example.txt"));
    QString error;
    SideBySideDiff view;
    view.setPatch(patch.forDisplay(0, false, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    QVERIFY(!before->toPlainText().contains("line 0"));
    view.setPatch(patch.forDisplay(10, false));
    QVERIFY(before->toPlainText().contains("line 5"));
    QVERIFY(!before->toPlainText().contains("line 0"));
    view.setPatch(patch.forDisplay(-1, false));
    QVERIFY(before->toPlainText().contains("line 0"));
    QVERIFY(before->toPlainText().contains("line 29"));

    QByteArray whitespace = original;
    whitespace.replace("line 15", "line   15  ");
    write(whitespace);
    diff = repo->diffIndexToWorkdir();
    patch = diff.patch(diff.indexOf("example.txt"));
    QCOMPARE(patch.forDisplay(3, true).count(), 0);
    QVERIFY(patch.forDisplay(3, false).count() > 0);
    // Neither display option writes the index or working tree.
    QCOMPARE(repo->index().isStaged("example.txt"), git::Index::Unstaged);
    QFile file(repo->workdir().filePath("example.txt"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), whitespace);
    repo->index().setStaged({"example.txt"}, true);
    auto staged = repo->diffTreeToIndex(repo->head().target().tree());
    QCOMPARE(staged.patch(staged.indexOf("example.txt")).apply(QBitArray(1, true)), whitespace);
  }
  void completeDisplayPreservesContent_data() {
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    QTest::newRow("prepend several lines") << QByteArray("last\n") << QByteArray("first\nsecond\nlast\n");
    QTest::newRow("insert after first") << QByteArray("first\nlast\n") << QByteArray("first\nsecond\nthird\nlast\n");
    QTest::newRow("remove all") << QByteArray("first\nlast\n") << QByteArray();
    QTest::newRow("no final newline") << QByteArray("first\nold") << QByteArray("first\nnew");
    QTest::newRow("CRLF") << QByteArray("first\r\nold\r\n") << QByteArray("first\r\nnew\r\n");
  }
  void completeDisplayPreservesContent() {
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, after);
    Test::ScratchRepository repo;
    QFile file(repo->workdir().filePath("example.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(before);
    file.close();
    repo->index().setStaged({"example.txt"}, true);
    QVERIFY(repo->commit("Initial file"));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(after);
    file.close();
    auto diff = repo->diffIndexToWorkdir();
    auto display = diff.patch(diff.indexOf("example.txt")).forDisplay(-1, false);
    QVERIFY(display.isValid());
    QByteArray renderedOld, renderedNew;
    for (int h = 0; h < display.count(); ++h)
      for (int l = 0; l < display.lineCount(h); ++l) {
        char kind = display.lineOrigin(h, l);
        if (kind == ' ' || kind == '-') renderedOld += display.lineContent(h, l);
        if (kind == ' ' || kind == '+') renderedNew += display.lineContent(h, l);
      }
    QCOMPARE(renderedOld, before);
    QCOMPARE(renderedNew, after);
  }
};
TEST_MAIN(TestSideBySideDiff)
#include "SideBySideDiff.moc"
