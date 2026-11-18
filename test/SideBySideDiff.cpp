// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/SideBySideDiff.h"
#include "ui/Icons.h"
#include "ui/DiffEditor.h"
#include "git/IndexEditorState.h"
#include <QPlainTextEdit>
#include <QFile>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolButton>
#include <QSignalSpy>
#include <QSplitterHandle>
#include <QProcess>
#include "git/Commit.h"
#include "git/Reference.h"
#include "git/Tree.h"

class TestSideBySideDiff : public QObject {
  Q_OBJECT
private slots:
  void refreshRetainsSourceViewportAndCursor() {
    QByteArray before;
    for (int line = 0; line < 260; ++line)
      before += "line " + QByteArray::number(line) + QByteArray(180, 'x') + '\n';
    QByteArray after = before;
    after.replace("line 10x", "changed 10x");
    after.replace("line 220x", "changed 220x");
    auto patch = git::Patch::fromBuffers(before, after, "refresh.txt", "refresh.txt", -1);
    SideBySideDiff view;
    view.resize(1100, 420); view.setContextLines(-1);
    view.setPatch(patch, "index-working:refresh.txt"); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto oldEditor = view.findChild<DiffEditor *>("DiffOld");
    auto newEditor = view.findChild<DiffEditor *>("DiffNew");
    QVERIFY(oldEditor && newEditor);
    QTextCursor cursor(newEditor->document()->findBlockByNumber(165));
    cursor.setPosition(cursor.position() + 7);
    cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 12);
    newEditor->setTextCursor(cursor);
    newEditor->verticalScrollBar()->setValue(150);
    QTRY_COMPARE(newEditor->firstVisibleRow(), 150);
    QVERIFY(newEditor->horizontalScrollBar()->maximum() > 50);
    oldEditor->horizontalScrollBar()->setValue(35);
    newEditor->horizontalScrollBar()->setValue(50);
    const int oldTop = oldEditor->firstVisibleRow();
    const int oldHorizontal = oldEditor->horizontalScrollBar()->value();
    const int position = cursor.position(), anchor = cursor.anchor();
    view.setPatch(patch, "index-working:refresh.txt");
    QCoreApplication::processEvents();
    QCOMPARE(oldEditor->firstVisibleRow(), oldTop);
    QCOMPARE(newEditor->firstVisibleRow(), 150);
    QCOMPARE(newEditor->textCursor().position(), position);
    QCOMPARE(newEditor->textCursor().anchor(), anchor);
    QCOMPARE(oldEditor->horizontalScrollBar()->value(), oldHorizontal);
    QCOMPARE(newEditor->horizontalScrollBar()->value(), 50);
    // A queued update for the old comparison must not restore over navigation
    // to a different source pair with the same pathname.
    view.setPatch(patch, "head-index:refresh.txt");
    QCoreApplication::processEvents();
    QVERIFY(newEditor->firstVisibleRow() < 30);
    QVERIFY(!newEditor->textCursor().hasSelection());
  }

  void refreshRetainsExpandedContext() {
    QByteArray before;
    for (int line = 0; line < 180; ++line)
      before += "line " + QByteArray::number(line) + '\n';
    auto after = before;
    after.replace("line 10\n", "changed 10\n");
    after.replace("line 160\n", "changed 160\n");
    const auto patch = git::Patch::fromBuffers(before, after, "fold.txt", "fold.txt", -1);
    SideBySideDiff view;
    view.resize(1100, 420); view.setContextLines(2);
    view.setPatch(patch, "fold"); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto editor = view.findChild<DiffEditor *>("DiffNew"); QVERIFY(editor);
    // Search expands the actual hidden context without changing source text.
    view.find("line 90");
    QVERIFY(editor->toPlainText().contains("line 90"));
    const int top = editor->firstVisibleRow();
    const auto selected = editor->textCursor().selectedText();
    view.setPatch(patch, "fold");
    QCoreApplication::processEvents();
    QCOMPARE(editor->firstVisibleRow(), top);
    QCOMPARE(editor->textCursor().selectedText(), selected);
    QVERIFY(editor->toPlainText().contains("line 90"));
  }

  void actionCenteredInLongInsertion() {
    QByteArray added;
    for (int i = 0; i < 12; ++i) added += "added " + QByteArray::number(i) + '\n';
    SideBySideDiff view;
    view.resize(1100, 520); view.setContextLines(-1);
    view.setPatch(git::Patch::fromBuffers("head\ntail\n", "head\n" + added + "tail\n", "center.txt", "center.txt", -1));
    view.setRevertEnabled(true); view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto editor = view.findChild<DiffEditor *>("DiffNew"); QVERIFY(editor);
    QTRY_VERIFY(view.findChild<QToolButton *>("RevertDiffBlock"));
    auto button = view.findChild<QToolButton *>("RevertDiffBlock");
    QTRY_VERIFY(button->isVisible());
    const auto first = editor->cursorRect(QTextCursor(editor->document()->findBlockByNumber(1))).top() + editor->viewport()->y();
    const auto last = editor->cursorRect(QTextCursor(editor->document()->findBlockByNumber(13))).top() + editor->viewport()->y();
    QCOMPARE(button->y(), qRound((first + last - button->height()) / 2.));
    QVERIFY(button->y() > first + button->height());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) { QDir().mkpath(shots); QVERIFY(view.grab().save(QDir(shots).filePath("centered-diff-action.png"))); }
  }
  void overviewNavigatesIndependentSourceLinesWithFolds_data() {
    QTest::addColumn<bool>("removed");
    QTest::newRow("insertion") << false;
    QTest::newRow("deletion") << true;
  }
  void overviewNavigatesIndependentSourceLinesWithFolds() {
    QFETCH(bool, removed);
    QByteArray original, inserted;
    for (int line = 0; line < 240; ++line) original += "line " + QByteArray::number(line) + '\n';
    for (int line = 0; line < 80; ++line) inserted += "added " + QByteArray::number(line) + '\n';
    auto changed = original;
    changed.replace("line 39\n", "line 39\n" + inserted);
    changed.replace("line 199\n", "second changed\n");
    if (removed) qSwap(original, changed);
    const auto patch = git::Patch::fromBuffers(original, changed, "overview.txt", "overview.txt", -1);
    SideBySideDiff view;
    view.resize(1200, 440);
    view.setContextLines(3);
    view.setPatch(patch);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto before = view.findChild<DiffEditor *>("DiffOld");
    auto after = view.findChild<DiffEditor *>("DiffNew");
    auto compact = removed ? after : before;
    auto extended = removed ? before : after;
    auto oldMap = view.findChild<QWidget *>("DiffOverviewOld");
    auto newMap = view.findChild<QWidget *>("DiffOverviewNew");
    QVERIFY(oldMap && newMap && oldMap->isVisible() && newMap->isVisible());
    QCOMPARE(oldMap->width(), 6);
    QCOMPARE(newMap->width(), 6);
    QCOMPARE(oldMap->cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(oldMap->geometry().right() < before->geometry().left());
    QVERIFY(newMap->geometry().left() > after->geometry().right());
    QCOMPARE(view.changeCount(), 2);
    QVERIFY(compact->toPlainText().contains("lines hidden"));
    const auto compactText = compact->toPlainText(), extendedText = extended->toPlainText();
    auto clickAtSource = [](QWidget *map, DiffEditor *editor, int line, int total) {
      const int y = editor->viewport()->y() + qRound(line * (editor->viewport()->height() - 2.) / total) + 1;
      QTest::mouseClick(map, Qt::LeftButton, Qt::NoModifier, QPoint(map->width() / 2, y));
    };
    for (int side = 0; side < 2; ++side) {
      auto editor = side ? after : before;
      auto map = side ? newMap : oldMap;
      const bool longSide = editor == extended;
      clickAtSource(map, editor, 40, longSide ? 320 : 240);
      QCOMPARE(compact->textCursor().block().text(), QString("line 40"));
      QCOMPARE(extended->textCursor().block().text(), QString("added 0"));
      clickAtSource(map, editor, longSide ? 279 : 199, longSide ? 320 : 240);
      QCOMPARE(compact->textCursor().block().text(), QString("line 199"));
      QCOMPARE(extended->textCursor().block().text(), QString("second changed"));
      view.navigateChange(true);
      QCOMPARE(extended->textCursor().block().text(), QString("added 0"));
    }
    QCOMPARE(compact->toPlainText(), compactText);
    QCOMPARE(extended->toPlainText(), extendedText);
    // Expand a distant unchanged interval, then expose a known source line.
    // The overview must follow source 150, not its compressed scrollbar value.
    compact->setFocus();
    view.find("line 150");
    auto cursor = compact->textCursor();
    QCOMPARE(cursor.block().text(), QString("line 150"));
    compact->verticalScrollBar()->setValue(cursor.blockNumber());
    QTRY_COMPARE(compact->firstVisibleRow(), cursor.blockNumber());
    auto map = compact == before ? oldMap : newMap;
    const auto highlight = map->palette().color(QPalette::Highlight).rgb();
    auto outlineTop = [map, highlight] {
      const auto image = map->grab().toImage();
      for (int y = 0; y < image.height(); ++y)
        if (image.pixelColor(0, y).rgb() == highlight) return y;
      return -1;
    };
    const int expected = compact->viewport()->y() + int(150 * (compact->viewport()->height() - 2.) / 240);
    QTRY_VERIFY(qAbs(outlineTop() - expected) <= 1);
    auto center = view.findChild<QWidget *>("DiffConnections");
    QCOMPARE(center->cursor().shape(), Qt::ArrowCursor);
    QVERIFY(qAbs(before->width() - after->width()) <= 1);
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(view.grab().save(QDir(shots).filePath(removed ? "overview-deletion.png" : "overview-insertion.png")));
    }
    view.setContextLines(-1);
    view.setPatch(patch);
    QCOMPARE(before->toPlainText(), QString::fromUtf8(original.chopped(1)));
    QCOMPARE(after->toPlainText(), QString::fromUtf8(changed.chopped(1)));
    QCOMPARE(compact->blockCount(), 240);
    QCOMPARE(extended->blockCount(), 320);
  }
  void canonicalBlockActionsFollowSourceAndTarget_data() {
    QTest::addColumn<int>("mode");
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    QTest::addColumn<QString>("glyph");
    QTest::addColumn<int>("targetCount");
    const QByteArray oldPrefix("header\npivot\nsame0\nsame1\nsame2\nsame3\nsame4\nsame5\n");
    const QByteArray newPrefix("header\nextra0\nextra1\nextra2\npivot\nsame0\nsame1\nsame2\nsame3\nsame4\nsame5\n");
    for (int mode = 0; mode < 3; ++mode) {
      const auto label = QByteArray(mode == 0 ? "discard" : mode == 1 ? "stage" : "unstage");
      QTest::newRow((label + " insertion").constData()) << mode
          << oldPrefix + "last\n" << newPrefix + "added\nlast\n"
          << QString::fromUtf8(mode == 1 ? "←" : "×") << (mode == 1 ? 0 : 1);
      QTest::newRow((label + " deletion").constData()) << mode
          << oldPrefix + "removed\nlast\n" << newPrefix + "last\n"
          << QString::fromUtf8(mode == 1 ? "×" : "→") << (mode == 1 ? 1 : 0);
      QTest::newRow((label + " replacement").constData()) << mode
          << oldPrefix + "old\nlast\n" << newPrefix + "new\nlast\n"
          << QString::fromUtf8(mode == 1 ? "←" : "→") << 1;
    }
  }
  void canonicalBlockActionsFollowSourceAndTarget() {
    QFETCH(int, mode);
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, after);
    QFETCH(QString, glyph);
    QFETCH(int, targetCount);
    SideBySideDiff view;
    view.resize(1200, 500);
    view.setPatch(git::Patch::fromBuffers(before, after, "actions.txt", "actions.txt", -1));
    view.setRevertEnabled(mode == 0);
    view.setBlockTransfer(static_cast<SideBySideDiff::BlockTransfer>(mode));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QCOMPARE(view.changeCount(), 2);
    const QString name = mode == 0 ? "RevertDiffBlock" : mode == 1 ? "StageDiffBlock" : "UnstageDiffBlock";
    auto targetButton = [&view, name]() -> QToolButton * {
      for (auto button : view.findChildren<QToolButton *>(name))
        if (button->isVisible() && button->property("changeBlock").toInt() == 1) return button;
      return nullptr;
    };
    QTRY_VERIFY(targetButton());
    auto button = targetButton();
    if (glyph == QString::fromUtf8("×")) {
      QCOMPARE(button->text(), glyph);
      QVERIFY(button->icon().isNull());
    } else {
      QVERIFY(button->text().isEmpty());
      const auto expected = Icons::get(mode == 1 ? "chevron-left" : "chevron-right");
      QCOMPARE(button->icon().pixmap(QSize(16, 16)).toImage(), expected.pixmap(QSize(16, 16)).toImage());
    }
    const bool left = mode == 1;
    auto center = view.findChild<QWidget *>("DiffConnections");
    QCOMPARE(button->geometry().center().x() < center->width() / 2, left);
    auto editor = view.findChild<DiffEditor *>(left ? "DiffOld" : "DiffNew");
    const QTextCursor cursor(editor->document()->findBlockByNumber(left ? 8 : 11));
    const auto first = editor->cursorRect(cursor).top() + editor->viewport()->y();
    const QTextCursor end(editor->document()->findBlockByNumber((left ? 8 : 11) + targetCount));
    const auto last = editor->cursorRect(end).top() + editor->viewport()->y();
    QCOMPARE(button->y(), qMax(0, qRound((first + last - button->height()) / 2.)));
    QCOMPARE(button->cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(button->toolTip().contains(mode == 0 ? "Discard" : mode == 1 ? "Stage" : "Unstage"));
    QCOMPARE(button->accessibleName(), button->toolTip());
    QSignalSpy requested(&view, mode == 0 ? &SideBySideDiff::revertBlockRequested
                                         : &SideBySideDiff::transferBlockRequested);
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.first().first().toInt(), 1);
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QVERIFY(QDir().mkpath(shots));
      QVERIFY(view.grab().save(QDir(shots).filePath(QString("actions-%1.png").arg(QTest::currentDataTag()))));
    }
  }
  void centerCannotResizeAndSidesRemainEqual() {
    SideBySideDiff view;
    view.resize(1200, 500);
    view.setPatch(git::Patch::fromBuffers("old\n", "new\n", "equal.txt", "equal.txt", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto center = view.findChild<QWidget *>("DiffConnections");
    auto before = view.findChild<DiffEditor *>("DiffOld");
    auto after = view.findChild<DiffEditor *>("DiffNew");
    QVERIFY(!qobject_cast<QSplitterHandle *>(center));
    QCOMPARE(center->cursor().shape(), Qt::ArrowCursor);
    QVERIFY(qAbs(before->width() - after->width()) <= 1);
    const auto sizes = qMakePair(before->width(), after->width());
    QTest::mousePress(center, Qt::LeftButton, Qt::NoModifier, center->rect().center());
    QTest::mouseMove(center, center->rect().center() + QPoint(150, 0));
    QTest::mouseRelease(center, Qt::LeftButton, Qt::NoModifier, center->rect().center() + QPoint(150, 0));
    QCOMPARE(qMakePair(before->width(), after->width()), sizes);
    view.resize(1501, 620);
    QTRY_VERIFY(qAbs(before->width() - after->width()) <= 1);
    QVERIFY(before->width() > sizes.first);
    QCOMPARE(center->width(), 44);
  }
  void blockTransfersUseLogicalBlocksAndKeepDisabledReasons() {
    SideBySideDiff view;
    view.resize(1000, 400);
    view.setPatch(git::Patch::fromBuffers("old\ncontext\n", "new\nextra\ncontext\n",
                                         "transfer.txt", "transfer.txt", -1));
    view.setBlockTransfer(SideBySideDiff::StageToIndex);
    view.setRevertEnabled(true);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QCOMPARE(view.changeCount(), 1);
    auto button = view.findChild<QToolButton *>("StageDiffBlock");
    QVERIFY(button && button->isVisible() && button->isEnabled());
    QCOMPARE(button->property("changeBlock").toInt(), 0);
    QSignalSpy requested(&view, &SideBySideDiff::transferBlockRequested);
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.first().first().toInt(), 0);
    QVERIFY(view.findChild<QToolButton *>("RevertDiffBlock")->isVisible());
    view.setBlockTransfer(SideBySideDiff::UnstageFromIndex, false, "Turn off Ignore WS");
    QCOMPARE(button->objectName(), QString("UnstageDiffBlock"));
    QVERIFY(button->isVisible() && !button->isEnabled());
    QVERIFY(button->toolTip().contains("Ignore WS"));
    QVERIFY(button->accessibleName().contains("Unstage"));
    view.setBlockTransfer(SideBySideDiff::NoTransfer);
    QVERIFY(!button->isVisible());
  }
  void eofAnnotationsStayInOneLogicalBlock_data() {
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    QTest::newRow("old EOF missing") << QByteArray("old") << QByteArray("new\n");
    QTest::newRow("new EOF missing") << QByteArray("old\n") << QByteArray("new");
    QTest::newRow("both EOF missing") << QByteArray("old") << QByteArray("new");
    QTest::newRow("newline only") << QByteArray("old") << QByteArray("old\n");
  }
  void eofAnnotationsStayInOneLogicalBlock() {
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, after);
    SideBySideDiff view;
    view.setPatch(git::Patch::fromBuffers(before, after, "eof.txt", "eof.txt", -1));
    QCOMPARE(view.changeCount(), 1);
    QCOMPARE(git::IndexEditorState::blocks(before, after).size(), 1);
  }
  void offscreenReplacementDoesNotPaintPastItsNativeEnd_data() {
    QTest::addColumn<bool>("removed");
    QTest::newRow("insertion") << false;
    QTest::newRow("deletion") << true;
  }
  void offscreenReplacementDoesNotPaintPastItsNativeEnd() {
    QFETCH(bool, removed);
    QByteArray original;
    for (int i = 0; i < 180; ++i) original += "line " + QByteArray::number(i) + '\n';
    auto changed = original;
    QByteArray replacement("replacement marker\n");
    for (int i = 0; i < 160; ++i) replacement += "extra " + QByteArray::number(i) + '\n';
    changed.replace("line 30\n", replacement);
    changed.replace("line 120\n", "second replacement\n");
    if (removed) qSwap(original, changed);
    SideBySideDiff view;
    view.resize(1200, 400);
    view.setContextLines(3);
    view.setPatch(git::Patch::fromBuffers(original, changed, "large.txt", "large.txt", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto extended = view.findChild<DiffEditor *>(removed ? "DiffOld" : "DiffNew");
    const auto end = extended->document()->find("line 31");
    QVERIFY(!end.isNull());
    extended->verticalScrollBar()->setValue(end.blockNumber() - 3);
    QApplication::processEvents();
    const auto context = extended->document()->find("line 33");
    QVERIFY(!context.isNull());
    auto connections = view.findChild<QWidget *>("DiffConnections");
    const int y = qRound(extended->rowY(context.blockNumber()) + extended->viewport()->y()
                         + extended->rowHeight() / 2);
    QVERIFY(y >= 0 && y < connections->height());
    const auto image = connections->grab().toImage();
    const int x = removed ? 2 : connections->width() - 3;
    const qreal dpr = image.devicePixelRatio();
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath(
        removed ? "offscreen-end-deletion.png" : "offscreen-end-insertion.png")));
    QCOMPARE(image.pixelColor(qRound(x * dpr), qRound(y * dpr)),
             view.palette().color(QPalette::Window));
  }
  void unequalReplacementConnectionsKeepInsertionAndDeletionColors_data() {
    QTest::addColumn<bool>("removed");
    QTest::newRow("insertion") << false;
    QTest::newRow("deletion") << true;
  }
  void unequalReplacementConnectionsKeepInsertionAndDeletionColors() {
    QFETCH(bool, removed);
    QByteArray original;
    for (int i = 0; i < 100; ++i) original += "line " + QByteArray::number(i) + '\n';
    auto changed = original;
    QByteArray replacement("replacement marker\n");
    for (int i = 0; i < 24; ++i) replacement += "extra " + QByteArray::number(i) + '\n';
    changed.replace("line 30\n", replacement);
    changed.replace("line 80\n", "second replacement\n");
    if (removed) qSwap(original, changed);
    SideBySideDiff view;
    view.resize(1200, 400);
    view.setContextLines(3);
    view.setPatch(git::Patch::fromBuffers(original, changed, "unequal.txt", "unequal.txt", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto extended = view.findChild<DiffEditor *>(removed ? "DiffOld" : "DiffNew");
    auto cursor = extended->document()->find("extra 12");
    QVERIFY(!cursor.isNull());
    extended->setTextCursor(cursor);
    extended->centerCursor();
    QApplication::processEvents();
    const bool dark = view.palette().color(QPalette::Base).lightness() < 128;
    const QColor expected(removed ? (dark ? "#63343c" : "#ffebed")
                                 : (dark ? "#234d38" : "#eaffea"));
    bool sourceHasExpectedColor = false;
    for (const auto &selection : extended->extraSelections())
      if (selection.cursor.blockNumber() == cursor.blockNumber() &&
          selection.format.boolProperty(QTextFormat::FullWidthSelection))
        sourceHasExpectedColor = selection.format.background().color() == expected;
    QVERIFY(sourceHasExpectedColor);
    auto connections = view.findChild<QWidget *>("DiffConnections");
    const int y = qRound(extended->rowY(cursor.blockNumber()) + extended->viewport()->y()
                         + extended->rowHeight() / 2);
    QVERIFY(y >= 0 && y < connections->height());
    const auto image = connections->grab().toImage();
    const int x = removed ? 2 : connections->width() - 3;
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath(
        removed ? "unequal-replacement-deletion.png" : "unequal-replacement-insertion.png")));
    const qreal dpr = image.devicePixelRatio();
    QCOMPARE(image.pixelColor(qRound(x * dpr), qRound(y * dpr)), expected);
  }
  void revertOnlyOneBlock_data() {
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<QByteArray>("after");
    QTest::addColumn<QByteArray>("expected");
    QTest::newRow("replacement and insertion") << QByteArray("first\nold\nmiddle\nlast\n")
        << QByteArray("first\nnew\nmiddle\nlast\nextra\n")
        << QByteArray("first\nold\nmiddle\nlast\nextra\n");
    QTest::newRow("deletion") << QByteArray("first\nremoved\nmiddle\nlast\n")
        << QByteArray("first\nmiddle\nlast\nextra\n")
        << QByteArray("first\nremoved\nmiddle\nlast\nextra\n");
    QTest::newRow("insertion") << QByteArray("first\nmiddle\nlast\n")
        << QByteArray("first\nadded\nmiddle\nlast\nextra\n")
        << QByteArray("first\nmiddle\nlast\nextra\n");
    QTest::newRow("CRLF") << QByteArray("first\r\nold\r\nmiddle\r\nlast\r\n")
        << QByteArray("first\r\nnew\r\nmiddle\r\nlast\r\nextra\r\n")
        << QByteArray("first\r\nold\r\nmiddle\r\nlast\r\nextra\r\n");
    QTest::newRow("no final newline") << QByteArray("first\nold\nmiddle\nlast")
        << QByteArray("first\nnew\nmiddle\nlast\nextra")
        << QByteArray("first\nold\nmiddle\nlast\nextra");
    QTest::newRow("EOF newline only") << QByteArray("first\nlast\n")
        << QByteArray("first\nlast") << QByteArray("first\nlast\n");
  }
  void revertOnlyOneBlock() {
    QFETCH(QByteArray, before);
    QFETCH(QByteArray, after);
    QFETCH(QByteArray, expected);
    Test::ScratchRepository repo;
    const QString name = "literal[1].txt";
    const auto path = repo->workdir().filePath(name);
    auto write = [&path](const QByteArray &bytes) {
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(bytes), bytes.size());
    };
    write("head version\n");
    repo->index().setStaged({name}, true);
    QVERIFY(repo->commit("Initial file"));
    write(before);
    repo->index().setStaged({name}, true);
    QFile index(repo->dir().filePath("index"));
    QVERIFY(index.open(QIODevice::ReadOnly));
    const auto stagedBytes = index.readAll();
    index.close();
    write(after);
    auto diff = repo->diffIndexToWorkdir();
    auto patch = diff.patch(diff.indexOf(name)).forDisplay(-1, false);
    QString error;
    QVERIFY2(patch.revertWorkdirBlock(repo, after, 0, &error), qPrintable(error));
    QFile result(path);
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll(), expected);
    QVERIFY(index.open(QIODevice::ReadOnly));
    QCOMPARE(index.readAll(), stagedBytes);
  }
  void refusesStaleFileAndIndex() {
    Test::ScratchRepository repo;
    const QString name = "stale.txt";
    const auto path = repo->workdir().filePath(name);
    auto write = [&path](const QByteArray &bytes) {
      QFile file(path);
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(bytes), bytes.size());
    };
    write("before\n");
    repo->index().setStaged({name}, true);
    QVERIFY(repo->commit("Initial file"));
    write("after\n");
    auto diff = repo->diffIndexToWorkdir();
    auto patch = diff.patch(diff.indexOf(name)).forDisplay(-1, false);
    write("external edit\n");
    QString error;
    QVERIFY(!patch.revertWorkdirBlock(repo, "after\n", 0, &error));
    QVERIFY(error.contains("file changed"));
    repo->index().setStaged({name}, true);
    write("after\n");
    QVERIFY(!patch.revertWorkdirBlock(repo, "after\n", 0, &error));
    QVERIFY(error.contains("index or comparison changed"));
    QFile result(path);
    QVERIFY(result.open(QIODevice::ReadOnly));
    QCOMPARE(result.readAll(), QByteArray("after\n"));
  }
  void revertRespectsCrlfAttributes() {
    Test::ScratchRepository repo;
    auto write = [&repo](const QString &name, const QByteArray &bytes) {
      QFile file(repo->workdir().filePath(name));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(bytes), bytes.size());
    };
    write(".gitattributes", "*.txt text eol=crlf\n");
    write("sample.txt", "first\r\nold\r\nlast\r\n");
    repo->index().setStaged({".gitattributes", "sample.txt"}, true);
    QVERIFY(repo->commit("CRLF attributes"));
    const QByteArray after("first\r\nnew\r\nlast\r\nextra\r\n");
    write("sample.txt", after);
    auto diff = repo->diffIndexToWorkdir();
    const auto patch = diff.patch(diff.indexOf("sample.txt")).forDisplay(-1, false);
    QString error;
    QVERIFY2(patch.revertWorkdirBlock(repo, after, 0, &error), qPrintable(error));
    QFile file(repo->workdir().filePath("sample.txt"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("first\r\nold\r\nlast\r\nextra\r\n"));
  }
  void visibleBlockButtonsFollowScrollAndReadOnlyMode() {
    SideBySideDiff view;
    view.resize(1000, 400);
    view.setPatch(git::Patch::fromBuffers("a\nb\nc\n", "a\nnew\nc\n", "file.txt", "file.txt", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    view.setRevertEnabled(true);
    auto button = view.findChild<QToolButton *>("RevertDiffBlock");
    QVERIFY(button);
    QTRY_VERIFY(button->isVisible());
    QSignalSpy requested(&view, &SideBySideDiff::revertBlockRequested);
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(requested.size(), 1);
    QCOMPARE(requested.first().first().toInt(), 0);
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath("block-revert.png")));
    view.setRevertEnabled(false);
    QVERIFY(!button->isVisible());
    view.activateWindow();
    view.findChild<QPlainTextEdit *>("DiffNew")->setFocus();
  }
  void compactSidesKeepSourceAndScrollAnchors_data() {
    QTest::addColumn<bool>("removed");
    QTest::newRow("insertion") << false;
    QTest::newRow("deletion") << true;
  }
  void compactSidesKeepSourceAndScrollAnchors() {
    QFETCH(bool, removed);
    QByteArray original;
    for (int i = 0; i < 220; ++i)
      original += i == 10 ? QByteArray("\n") : "line " + QByteArray::number(i) + '\n';
    original.replace("line 3\n", "line 3 " + QByteArray(240, 'x') + '\n');
    QByteArray inserted;
    for (int i = 0; i < 80; ++i) inserted += "added " + QByteArray::number(i) + '\n';
    auto changed = original;
    changed.replace("line 49\n", "line 49\n" + inserted);
    if (removed) qSwap(original, changed);
    SideBySideDiff view;
    view.resize(1200, 500);
    view.setPatch(git::Patch::fromBuffers(original, changed, "compact.txt", "compact.txt", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    auto after = view.findChild<QPlainTextEdit *>("DiffNew");
    before->verticalScrollBar()->setValue(0);
    for (auto editor : {before, after}) {
      QTRY_VERIFY(editor->horizontalScrollBar()->maximum() > 80);
      QTextCursor cursor(editor->document()->findBlockByNumber(3));
      editor->horizontalScrollBar()->setValue(0);
      const int start = editor->cursorRect(cursor).left();
      editor->horizontalScrollBar()->setValue(40);
      QCOMPARE(editor->cursorRect(cursor).left(), start - 40);
      editor->horizontalScrollBar()->setValue(0);
    }
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath(removed ? "outer-scroll-deletion.png" : "outer-scroll-insertion.png")));
    QCOMPARE(before->toPlainText(), QString::fromUtf8(original.chopped(1)));
    QCOMPARE(after->toPlainText(), QString::fromUtf8(changed.chopped(1)));
    auto compact = removed ? after : before;
    auto extended = removed ? before : after;
    QCOMPARE(compact->blockCount(), 220);
    QCOMPARE(extended->blockCount(), 300);
    QVERIFY(compact->document()->findBlockByNumber(10).text().isEmpty());
    // Scrolling within the insertion anchors the old side at the insertion
    // boundary rather than allocating eighty empty placeholder lines.
    extended->findChild<QScrollBar *>("DiffOuterScroll")->setValue(70);
    QCOMPARE(compact->verticalScrollBar()->value(), 50);
    extended->findChild<QScrollBar *>("DiffOuterScroll")->setValue(155);
    QCOMPARE(compact->verticalScrollBar()->value(), 75);
    compact->findChild<QScrollBar *>("DiffOuterScroll")->setValue(100);
    QCOMPARE(extended->verticalScrollBar()->value(), 180);
    view.navigateChange(true);
    QCOMPARE(compact->textCursor().block().text(), QString("line 50"));
    QCOMPARE(extended->textCursor().block().text(), QString("added 0"));
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath(removed ? "compact-deletion.png" : "compact-insertion.png")));
  }
  void selectedPathDiffIsLiteralAndKeepsComparisonSides() {
    Test::ScratchRepository repo;
    auto write = [&repo](const QString &name, const QByteArray &bytes) {
      QFile file(repo->workdir().filePath(name));
      QVERIFY(file.open(QIODevice::WriteOnly));
      QCOMPARE(file.write(bytes), bytes.size());
    };
    const QString name = "literal[1].cpp";
    write(name, "head\n");
    write("literal1.cpp", "other head\n");
    repo->index().setStaged({name, "literal1.cpp"}, true);
    QVERIFY(repo->commit("Path filtering fixture"));
    write(name, "index\n");
    repo->index().setStaged({name}, true);
    write(name, "working\n");
    write("literal1.cpp", "other working\n");
    auto working = repo->diffIndexToWorkdir(git::Index(), nullptr, false, {name});
    QCOMPARE(working.count(), 1);
    QCOMPARE(working.name(0), name);
    auto staged = repo->diffTreeToIndex(repo->head().target().tree(), git::Index(), false, {name});
    QCOMPARE(staged.count(), 1);
    SideBySideDiff view;
    view.setPatch(working.patch(0).forDisplay(-1, false));
    QCOMPARE(view.findChild<QPlainTextEdit *>("DiffOld")->toPlainText(), QString("index"));
    QCOMPARE(view.findChild<QPlainTextEdit *>("DiffNew")->toPlainText(), QString("working"));
    view.setPatch(staged.patch(0).forDisplay(-1, false));
    QCOMPARE(view.findChild<QPlainTextEdit *>("DiffOld")->toPlainText(), QString("head"));
    QCOMPARE(view.findChild<QPlainTextEdit *>("DiffNew")->toPlainText(), QString("index"));
  }
  void foldsSearchesAndLexesSource() {
    QByteArray original = "#include <string>\nconst std::string title = \"Hello\";\n";
    for (int i = 0; i < 70; ++i) original += "int value_" + QByteArray::number(i) + " = " + QByteArray::number(i) + ";\n";
    QByteArray changed = original;
    changed.replace("int value_4 = 4;", "bool enabled = true;\nint value_4 = 4;");
    changed.replace("int value_20 = 20;", "int value_20 = 21;\n// More context\nint additional = 42;");
    changed.replace("int value_40 = 40;\n", "");
    SideBySideDiff view;
    view.resize(1400, 700);
    view.setContextLines(3);
    view.setPatch(git::Patch::fromBuffers(original, changed, "sample.cpp", "sample.cpp", -1));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    auto after = view.findChild<QPlainTextEdit *>("DiffNew");
    QVERIFY(before->findChild<QWidget *>("DiffLineNumbers"));
    QVERIFY(view.findChild<QWidget *>("DiffConnections"));
    QVERIFY(!before->toPlainText().contains("@@"));
    QVERIFY(before->toPlainText().contains("lines hidden"));
    QVERIFY(!before->toPlainText().contains("value_60"));
    QCOMPARE(after->blockCount() - before->blockCount(), 2);
    QCOMPARE(view.changeCount(), 3);
    // Search expands context on either side, including text absent from the
    // visible document, then selects actual source text.
    after->setFocus();
    after->moveCursor(QTextCursor::Start);
    view.find("value_");
    auto firstMatch = after->textCursor();
    firstMatch.select(QTextCursor::LineUnderCursor);
    QCOMPARE(firstMatch.selectedText(), QString("int value_0 = 0;"));
    // Repeated matches include hidden sections in file order.
    for (int i = 1; i < 20; ++i) {
      view.find("value_");
      auto match = after->textCursor();
      match.select(QTextCursor::LineUnderCursor);
      QCOMPARE(match.selectedText(), QString("int value_%1 = %1;").arg(i));
    }
    // Start fresh so the following assertions exercise a still-closed fold.
    view.setPatch(git::Patch::fromBuffers(original, changed, "sample.cpp", "sample.cpp", -1));
    after->setFocus();
    view.find("value_60");
    QVERIFY(after->toPlainText().contains("value_60"));
    QCOMPARE(after->textCursor().selectedText(), QString("value_60"));
    before->moveCursor(QTextCursor::Start);
    QVERIFY(before->find("Collapse"));
    before->setFocus();
    QTest::keyClick(before, Qt::Key_Return);
    QVERIFY(!before->toPlainText().contains("value_60"));
    QCOMPARE(after->blockCount() - before->blockCount(), 2);
    after->setFocus();
    view.find("value_10");
    QVERIFY(after->toPlainText().contains("value_10"));
    auto selection = after->textCursor();
    selection.select(QTextCursor::LineUnderCursor);
    QCOMPARE(selection.selectedText(), QString("int value_10 = 10;"));
    // The current native lexer/theme must produce actual text formats, rather
    // than coloring the entire line with a handwritten approximation.
    QSet<QRgb> colors;
    for (auto block = after->document()->begin(); block.isValid(); block = block.next())
      for (const auto &format : block.layout()->formats()) colors.insert(format.format.foreground().color().rgb());
    QVERIFY(colors.size() >= 3);
    for (int i = 0; i < 4; ++i) {
      view.navigateChange();
      QVERIFY(before->textCursor().block().isValid());
      QVERIFY(after->textCursor().block().isValid());
      if (i == 0 || i == 3) {
        QVERIFY(before->textCursor().block().text().contains("value_20"));
        QVERIFY(after->textCursor().block().text().contains("value_20"));
      }
    }
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(view.grab().save(QDir(shots).filePath("reference-diff.png")));
  }
  void sourceStylesKeepUnicodeAndMultilineState() {
    const QByteArray before = QString::fromUtf8("/* Початок 🐧\nкоментар триває\n*/\nauto text = \"Привіт 🐧\";\nreturn 1;\n").toUtf8();
    auto after = before;
    after.replace("return 1", "return 2");
    SideBySideDiff view;
    view.setPatch(git::Patch::fromBuffers(before, after, "unicode.cpp", "unicode.cpp", -1));
    auto editor = view.findChild<QPlainTextEdit *>("DiffNew");
    auto formatAt = [editor](int row, int column) {
      const auto block = editor->document()->findBlockByNumber(row);
      for (const auto &range : block.layout()->formats())
        if (column >= range.start && column < range.start + range.length) return range.format;
      return QTextCharFormat();
    };
    auto comment = formatAt(1, 2);
    auto keyword = formatAt(3, 1);
    auto string = formatAt(3, 17);
    QVERIFY(comment.foreground().style() != Qt::NoBrush);
    QVERIFY(keyword.foreground().color() != comment.foreground().color());
    QCOMPARE(string.foreground().color(), formatAt(3, 21).foreground().color());
    QVERIFY(editor->toPlainText().contains(QString::fromUtf8("Привіт 🐧")));
  }
  void omitsInsertionPadding() {
    SideBySideDiff view;
    view.setPatch(git::Patch::fromBuffers("first\nold\nlast\n", "first\nnew\nextra\nlast\n",
                                         "example.txt", "example.txt"));
    auto before = view.findChild<QPlainTextEdit *>("DiffOld");
    auto after = view.findChild<QPlainTextEdit *>("DiffNew");
    QCOMPARE(after->blockCount(), before->blockCount() + 1);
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
    view.setContextLines(3);
    view.setPatch(patch.forDisplay(-1, false));
    QVERIFY(!before->toPlainText().contains("line 0"));
    view.find("line 0");
    QVERIFY(before->toPlainText().contains("line 0"));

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
