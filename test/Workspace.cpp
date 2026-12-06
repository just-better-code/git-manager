// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/DoubleTreeWidget.h"
#include "ui/DetailView.h"
#include "ui/SideBySideDiff.h"
#include "ui/DiffEditor.h"
#include "ui/IndexEditorDialog.h"
#include "ui/DiffWindow.h"
#include "ui/DiffConnections.h"
#include "editor/TextEditor.h"
#include "ui/BlameEditor.h"
#include "ui/SearchField.h"
#include "ui/DiffView/FileWidget.h"
#include "ui/DiffView/Images.h"
#include "ui/GitFlowDialog.h"
#include "ui/FileContextMenu.h"
#include "ui/IgnoreDialog.h"
#include "ui/TabWidget.h"
#include "git/WorkingTreeFiles.h"
#include <QDialog>
#include <QTabBar>
#include "ui/TreeView.h"
#include "ui/TreeProxy.h"
#include "ui/DiffTreeModel.h"
#include "ui/ReferenceView.h"
#include "ui/ReferenceWidget.h"
#include "ui/ExpandButton.h"
#include <QAbstractItemModelTester>
#include "ui/ToolBar.h"
#include "ui/Icons.h"
#include "git/Commit.h"
#include <QFile>
#include <QProcess>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextEdit>
#include <QSplitter>
#include <QComboBox>
#include <QLineEdit>
#include <QPointer>
#include <QCheckBox>
#include <QImage>
#include <QPainter>
#include <QStackedWidget>
#include <QToolButton>
#include <QApplication>
#include <QAbstractItemView>
#include <QSignalSpy>
#include <QPushButton>
#include <QLabel>
#include <QScopeGuard>
#include <QListWidget>
#include <QMessageBox>
#include <QAbstractButton>
#include <QTimer>
#include <QMenu>
#include <QContextMenuEvent>
#include <QToolBar>
#include <QStandardItemModel>
#include "ui/MenuBar.h"
#include "ui/DiffView/DiffView.h"

class TestWorkspace : public QObject {
  Q_OBJECT
  static bool runFlow(git::GitFlow &flow, const QStringList &args) {
    QSignalSpy finished(&flow, &git::GitFlow::finished);
    return flow.run(args) && finished.wait(30000) && finished.first().first().toBool();
  }
  static void prepare(Test::ScratchRepository &repo) {
    QString path = repo->workdir().path();
    auto git = [&path](const QStringList &args) {
      QStringList command{"-C", path};
      command << args;
      if (QProcess::execute("git", command)) qFatal("Fixture git command failed");
    };
    auto write = [&path](const QByteArray &text) {
      QFile file(QDir(path).filePath("sample.cpp"));
      if (!file.open(QIODevice::WriteOnly)) qFatal("Fixture write failed");
      file.write(text);
    };
    git({"config", "commit.gpgsign", "false"});
    write("int main() {\n  return 0;\n}\n");
    git({"add", "."});
    git({"commit", "-m", "Initial workspace"});
    git({"branch", "-M", "main"});
    git({"checkout", "-b", "feature/workspace"});
    write("// Workspace\nint main() {\n  return 0;\n}\n");
    git({"add", "."});
    git({"commit", "-m", "Add workspace example"});
    git({"checkout", "main"});
    git({"merge", "--no-ff", "feature/workspace", "-m", "Merge workspace feature"});
    git({"branch", "develop"});
    write("// Workspace\nint main() {\n  return 1;\n}\n");
    git({"add", "sample.cpp"});
    write("// Workspace\nint main() {\n  return 2;\n}\n");
  }
private slots:
  void loadingSelectionKeepsOnlyLatestPaneCommitScope_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("Main") << false;
    QTest::newRow("History") << true;
  }
  void loadingSelectionKeepsOnlyLatestPaneCommitScope() {
    QFETCH(bool, history);
    const auto oldSingle = Settings::instance()->value(Setting::Id::ShowChangedFilesInSingleView);
    const auto oldList = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList);
    const auto restoreSettings = qScopeGuard([&] {
      Settings::instance()->setValue(Setting::Id::ShowChangedFilesInSingleView, oldSingle);
      Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, oldList);
    });
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesInSingleView, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    auto git = [&root](const QStringList &args) {
      QProcess process; process.start("git", QStringList{"-C", root} + args);
      if (!process.waitForFinished(10000) || process.exitCode()) qFatal("Selection fixture Git failed");
      return process.readAllStandardOutput();
    };
    auto write = [&root](const QString &path, const QByteArray &bytes) {
      QFile file(QDir(root).filePath(path));
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Selection fixture write failed");
    };
    auto read = [&root](const QString &path) {
      QFile file(QDir(root).filePath(path));
      if (!file.open(QIODevice::ReadOnly)) qFatal("Selection fixture read failed");
      return file.readAll();
    };
    write("A.txt", "A base\n"); write("B.txt", "B base\n");
    git({"add", "A.txt", "B.txt"}); git({"-c", "commit.gpgsign=false", "commit", "-m", "Scope baseline"});
    write("A.txt", "A staged\n"); git({"add", "A.txt"});
    write("B.txt", "B working\n");
    repo->appConfig().setValue("autofetch.enable", false);
    repo->appConfig().setValue("index.enable", false);
    QSettings().setValue("workspace/diffMode", 2);
    QPointer<MainWindow> window = new MainWindow(repo); window->resize(1500, 1000); window->show();
    const auto closeWindow = qScopeGuard([&] {
      if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    });
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    Test::refresh(view, true); QVERIFY(view->commits().isEmpty());
    auto files = view->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto staged = files->findChild<TreeView *>("Staged");
    auto unstaged = files->findChild<TreeView *>("Unstaged"); QVERIFY(staged && unstaged);
    auto index = [](TreeView *tree, const QString &path) {
      const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, path, 1,
          Qt::MatchFixedString | Qt::MatchRecursive);
      return found.isEmpty() ? QModelIndex() : found.first();
    };
    QTRY_VERIFY(index(staged, "A.txt").isValid() && index(unstaged, "B.txt").isValid());
    auto click = [&](TreeView *tree, const QString &path) {
      const auto row = index(tree, path); tree->scrollTo(row);
      const auto rect = tree->visualRect(row);
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
          QPoint(rect.left() + qMin(45, rect.width() - 3), rect.center().y()));
    };
    click(staged, "A.txt"); QTRY_COMPARE(files->selectedFiles(), QStringList{"A.txt"});
    auto paneSplitter = qobject_cast<QSplitter *>(staged->parentWidget()->parentWidget()); QVERIFY(paneSplitter);
    const auto geometry = paneSplitter->sizes();
    const auto indexBefore = git({"ls-files", "--stage", "-z"});
    const auto status = view->workingTreeDiff(); QVERIFY(status.isStatusDiff());
    files->setLoading(); QVERIFY(files->isLoadingDiff());
    click(unstaged, "B.txt");
    QCOMPARE(files->selectedFiles(), QStringList{"B.txt"});
    QVERIFY(staged->selectionModel()->selectedRows().isEmpty());
    QCOMPARE(paneSplitter->sizes(), geometry);
    // Retain the old inventory until a delayed status result is delivered.
    QTimer::singleShot(100, files, [files, status] { files->setDiff(status); });
    QTRY_VERIFY(!files->isLoadingDiff());
    QTRY_COMPARE(files->selectedFiles(), QStringList{"B.txt"});
    QVERIFY(staged->selectionModel()->selectedRows().isEmpty());
    QCOMPARE(paneSplitter->sizes(), geometry);
    QCOMPARE(git({"ls-files", "--stage", "-z"}), indexBefore);
    QCOMPARE(read("A.txt"), QByteArray("A staged\n")); QCOMPARE(read("B.txt"), QByteArray("B working\n"));
    view->commit();
    auto dialog = view->findChild<QDialog *>("WorkspaceCommitDialog"); QTRY_VERIFY(dialog && dialog->isVisible());
    auto message = dialog->findChild<QTextEdit *>("MessageEditor"); QVERIFY(message);
    message->setPlainText("Commit only latest loading selection");
    auto submit = dialog->findChild<QPushButton *>("SubmitCommit"); QVERIFY(submit);
    QTRY_VERIFY(submit->isEnabled()); QTest::mouseClick(submit, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isCommitJobRunning(), 15000);
    QTRY_VERIFY(!dialog->isVisible());
    QCOMPARE(git({"show", "HEAD:A.txt"}), QByteArray("A base\n"));
    QCOMPARE(git({"show", "HEAD:B.txt"}), QByteArray("B working\n"));
    QCOMPARE(git({"show", ":A.txt"}), QByteArray("A staged\n"));
    QCOMPARE(git({"show", ":B.txt"}), QByteArray("B working\n"));
    QCOMPARE(git({"diff", "--cached", "--name-only"}), QByteArray("A.txt\n"));
    QCOMPARE(read("A.txt"), QByteArray("A staged\n")); QCOMPARE(read("B.txt"), QByteArray("B working\n"));
  }

  void historicalImagesNeverLoadReintroducedWorkingBytes() {
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    auto git = [&root](const QStringList &args) {
      QProcess process; process.start("git", QStringList{"-C", root} + args);
      if (!process.waitForFinished(10000) || process.exitCode()) qFatal("Image fixture Git failed");
      return process.readAllStandardOutput();
    };
    auto writeImage = [&](int side, QColor color) {
      QImage image(side, side, QImage::Format_RGB32); image.fill(color);
      return image.save(QDir(root).filePath("history.png"));
    };
    QVERIFY(writeImage(16, Qt::red));
    git({"add", "history.png"}); git({"-c", "commit.gpgsign=false", "commit", "-m", "Image before deletion"});
    const auto added = repo->head().target();
    git({"rm", "history.png"}); git({"-c", "commit.gpgsign=false", "commit", "-m", "Delete historical image"});
    const auto removed = repo->head().target();
    QVERIFY(writeImage(32, Qt::blue));
    git({"add", "history.png"}); git({"-c", "commit.gpgsign=false", "commit", "-m", "Reintroduce image"});
    const auto reintroduced = repo->head().target();
    QVERIFY(writeImage(48, Qt::green));
    const auto indexBefore = git({"ls-files", "--stage", "-z"});
    auto check = [&](const git::Commit &commit, int expectedSize) {
      const auto diff = commit.diff();
      const int index = diff.indexOf("history.png");
      if (index < 0) return false;
      Images images(diff.patch(index));
      images.resize(450, 160); images.show(); QCoreApplication::processEvents();
      QList<QWidget *> rendered;
      for (auto widget : images.findChildren<QWidget *>())
        if (dynamic_cast<_Images::Image *>(widget)) rendered << widget;
      if (rendered.size() != 1 || rendered.first()->sizeHint() != QSize(expectedSize, expectedSize)) return false;
      const auto pixel = rendered.first()->grab().toImage().pixelColor(rendered.first()->rect().center());
      return pixel == (expectedSize == 16 ? QColor(Qt::red) : QColor(Qt::blue));
    };
    QVERIFY(check(added, 16));
    QVERIFY(check(removed, 16));
    QVERIFY(check(reintroduced, 32));
    // Even a status deletion must not rediscover a same-path file after its snapshot.
    QVERIFY(QFile::remove(QDir(root).filePath("history.png")));
    const auto deletedStatus = repo->status(repo->index());
    const auto deletedPatch = deletedStatus.patch(deletedStatus.indexOf("history.png"));
    QVERIFY(writeImage(48, Qt::green));
    Images statusImages(deletedPatch, false, nullptr, true);
    int renderedCount = 0;
    for (auto widget : statusImages.findChildren<QWidget *>())
      if (dynamic_cast<_Images::Image *>(widget)) ++renderedCount;
    QCOMPARE(renderedCount, 1);
    QCOMPARE(git({"ls-files", "--stage", "-z"}), indexBefore);
    QImage working(QDir(root).filePath("history.png"));
    QCOMPARE(working.size(), QSize(48, 48)); QCOMPARE(working.pixelColor(0, 0), QColor(Qt::green));
  }

  void unifiedSearchAndChangeNavigationUseVisibleEditors() {
    Test::ScratchRepository repo; prepare(repo);
    QByteArray before;
    for (int line = 0; line < 90; ++line) before += "unchanged line " + QByteArray::number(line) + '\n';
    QFile file(repo->workdir().filePath("navigation.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(before), before.size()); file.close();
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "navigation.txt"}), 0);
    // Native Unified shows HEAD to Working, so the baseline must be tracked in
    // HEAD. A merely staged new file is one addition hunk, regardless of gaps.
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "commit", "--only", "-m", "Navigation baseline", "--", "navigation.txt"}), 0);
    auto after = before;
    after.replace("unchanged line 8\n", "working needle first\n");
    after.replace("unchanged line 70\n", "working needle last\n");
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(after), after.size()); file.close();
    QSettings().setValue("workspace/diffMode", 1);
    QPointer<MainWindow> window = new MainWindow(repo); window->resize(1400, 950); window->show();
    const auto closeWindow = qScopeGuard([&] {
      if (window) { window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    });
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView(); Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    auto matches = [&] { return tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "navigation.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive); };
    QTRY_VERIFY(!matches().isEmpty()); tree->setCurrentIndex(matches().first());
    auto panel = view->findChild<DoubleTreeWidget *>();
    auto unified = view->findChild<DiffView *>(); auto blame = view->findChild<BlameEditor *>();
    QVERIFY(panel && unified && blame); QTRY_VERIFY(unified->isVisible());
    QTRY_VERIFY(unified->editors().size() >= 2);
    auto query = view->findChild<QLineEdit *>("DiffSearch"); QVERIFY(query);
    panel->find(); QTRY_VERIFY(query->isVisible());
    QVERIFY(query->isEnabled());
    query->window()->activateWindow();
    QTest::mouseClick(query, Qt::LeftButton);
    QTRY_COMPARE(QApplication::focusWidget(), query);
    query->setText("working needle"); QTest::keyClick(query, Qt::Key_Return);
    auto selection = [&] {
      for (auto editor : unified->editors())
        if (editor->selectionEnd() > editor->selectionStart())
          return qMakePair(editor, int(editor->selectionStart()));
      return qMakePair(static_cast<TextEditor *>(nullptr), -1);
    };
    QTRY_VERIFY(selection().first);
    const auto first = selection(); panel->findNext();
    QTRY_VERIFY(selection() != first);
    panel->findPrevious(); QTRY_COMPARE(selection(), first);
    panel->find(); QTRY_VERIFY(query->isVisible());
    query->window()->activateWindow(); QTest::mouseClick(query, Qt::LeftButton);
    QTRY_COMPARE(QApplication::focusWidget(), query);
    QTest::keyClick(query, Qt::Key_Escape); QTRY_VERIFY(!query->isVisible());
    // Xvfb has no window manager to reactivate the owner after a popup closes.
    QApplication::setActiveWindow(window);
    window->activateWindow();
    QTRY_VERIFY(window->isActiveWindow());
    panel->navigateChange();
    auto focusedChange = [&] {
      auto editor = qobject_cast<TextEditor *>(QApplication::focusWidget());
      return editor && unified->isAncestorOf(editor) ? editor : nullptr;
    };
    auto focusDiagnostics = [&] {
      auto active = QApplication::activeWindow(); auto focus = QApplication::focusWidget();
      return QString("active=%1/%2 focus=%3/%4 ownerActive=%5 unifiedVisible=%6")
          .arg(active ? active->metaObject()->className() : "null", active ? active->objectName() : QString(),
               focus ? focus->metaObject()->className() : "null", focus ? focus->objectName() : QString())
          .arg(window->isActiveWindow()).arg(unified->isVisible());
    };
    QTRY_VERIFY2(focusedChange(), qPrintable(focusDiagnostics()));
    auto firstChange = focusedChange();
    const auto firstPosition = firstChange->selectionStart();
    panel->navigateChange();
    QTRY_VERIFY2(focusedChange() && focusedChange() != firstChange, qPrintable(focusDiagnostics()));
    auto lastChange = focusedChange();
    QVERIFY(lastChange != firstChange);
    panel->navigateChange(true); QTRY_COMPARE(QApplication::focusWidget(), firstChange);
    QCOMPARE(firstChange->selectionStart(), firstPosition);
    QCOMPARE(blame->editor()->textLength(), 0);
    QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), after); file.close();
    QCOMPARE(repo->index().isStaged("navigation.txt"), git::Index::Unstaged);
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void backgroundRefreshRetainsDiffViewport_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("main") << false;
    QTest::newRow("history") << true;
  }
  void backgroundRefreshRetainsDiffViewport() {
    QFETCH(bool, history);
    Test::ScratchRepository repo;
    prepare(repo);
    QByteArray before;
    for (int line = 0; line < 240; ++line)
      before += "line " + QByteArray::number(line) + QByteArray(180, 'x') + '\n';
    QFile file(repo->workdir().filePath("viewport.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(before), before.size()); file.close();
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "viewport.txt"}), 0);
    auto after = before;
    after.replace("line 10x", "changed 10x");
    after.replace("line 220x", "changed 220x");
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(after), after.size()); file.close();
    QSettings().setValue("workspace/diffMode", 2);
    QSettings().setValue("workspace/diffContext", -1);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 1000); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto files = view->findChild<DoubleTreeWidget *>(); QVERIFY(files);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "viewport.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->selectionModel()->setCurrentIndex(matches.first(),
        QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    auto side = view->findChild<SideBySideDiff *>(); QVERIFY(side);
    auto editor = side->findChild<DiffEditor *>("DiffNew"); QVERIFY(editor);
    QTRY_VERIFY(editor->toPlainText().contains("changed 220"));
    QTextCursor cursor(editor->document()->findBlockByNumber(165));
    cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, 8);
    cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, 11);
    editor->setTextCursor(cursor);
    editor->verticalScrollBar()->setValue(150);
    QTRY_COMPARE(editor->firstVisibleRow(), 150);
    QVERIFY(editor->horizontalScrollBar()->maximum() > 50);
    editor->horizontalScrollBar()->setValue(50);
    const int position = cursor.position(), anchor = cursor.anchor();
    // A standalone comparison owns its draft and must not reload when its
    // repository's changed-file inventory is refreshed.
    tree->scrollTo(matches.first());
    const auto point = tree->visualRect(matches.first()).center();
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    QPointer<DiffWindow> standalone = view->findChild<DiffWindow *>();
    auto working = standalone->findChild<TextEditor *>("DiffWindowWorking"); QVERIFY(working);
    QTRY_VERIFY(!working->readOnly());
    working->setFirstVisibleLine(150);
    const int standaloneTop = working->firstVisibleLine();
    QFile unrelated(repo->workdir().filePath("000-unrelated.txt"));
    QVERIFY(unrelated.open(QIODevice::WriteOnly)); unrelated.write("new file\n"); unrelated.close();
    Test::refresh(view, true);
    QTRY_COMPARE(files->selectedFile(), QString("viewport.txt"));
    QTRY_COMPARE(editor->firstVisibleRow(), 150);
    QCOMPARE(editor->horizontalScrollBar()->value(), 50);
    QCOMPARE(editor->textCursor().position(), position);
    QCOMPARE(editor->textCursor().anchor(), anchor);
    QCOMPARE(working->firstVisibleLine(), standaloneTop);
    Test::refresh(view, true);
    QTRY_COMPARE(editor->firstVisibleRow(), 150);
    QCOMPARE(editor->textCursor().anchor(), anchor);
    standalone->close(); delete standalone.data();
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      QVERIFY(window->grab().save(QDir(screenshots).filePath(
          history ? "refresh-viewport-history.png" : "refresh-viewport-main.png")));
    }
    delete window.data();
  }

  void doubleClickDiffWindowConnectionsMatchMainDiff_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("main") << false;
    QTest::newRow("history") << true;
  }
  void doubleClickDiffWindowConnectionsMatchMainDiff() {
    QTest::failOnWarning("QWidget::mapTo(): parent must be in parent hierarchy");
    QFETCH(bool, history);
    Test::ScratchRepository repo;
    prepare(repo);
    QByteArray original;
    for (int line = 0; line < 150; ++line) {
      if (line) original += '\n';
      original += "line " + QByteArray::number(line);
    }
    auto changed = original;
    changed.replace("line 10\n", "changed\nextra A\nextra B\n");
    changed.replace("line 80\nline 81\n", "");
    changed += "\nextra tail";
    QFile file(repo->workdir().filePath("connections.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(original), original.size()); file.close();
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "connections.txt"}), 0);
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write(changed), changed.size()); file.close();
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 1000); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    QVERIFY(tree);
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "connections.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->scrollTo(matches.first());
    const auto point = tree->visualRect(matches.first()).center();
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    QPointer<DiffWindow> diff = view->findChild<DiffWindow *>();
    auto baseline = diff->findChild<TextEditor *>("DiffWindowBaseline");
    auto editor = diff->findChild<TextEditor *>("DiffWindowWorking");
    auto gutter = diff->findChild<QWidget *>("DiffWindowConnections");
    QVERIFY(baseline && editor && gutter);
    QTRY_VERIFY(editor->isVisible() && !editor->readOnly());
    QTRY_COMPARE(gutter->width(), 44);
    QCOMPARE(gutter->cursor().shape(), Qt::ArrowCursor);
    QTRY_VERIFY(qAbs(baseline->width() - editor->width()) <= 1);
    QCOMPARE(gutter->geometry().top(), editor->geometry().top());
    QCOMPARE(gutter->geometry().top(), baseline->geometry().top());
    QCOMPARE(gutter->geometry().left(), baseline->geometry().right() + 1);
    QCOMPARE(editor->geometry().left(), gutter->geometry().right() + 1);
    const auto widths = qMakePair(baseline->width(), editor->width());
    QTest::mousePress(gutter, Qt::LeftButton, Qt::NoModifier, gutter->rect().center());
    QTest::mouseMove(gutter, gutter->rect().center() + QPoint(100, 0));
    QTest::mouseRelease(gutter, Qt::LeftButton, Qt::NoModifier, gutter->rect().center() + QPoint(100, 0));
    QCOMPARE(qMakePair(baseline->width(), editor->width()), widths);
    // Compare the actual native gutter with the shared main-diff painter at
    // known source boundaries, including an EOF boundary after the last line.
    auto matchesPaint = [&] {
      const auto actual = gutter->grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
      QImage expected(actual.size(), actual.format());
      expected.setDevicePixelRatio(actual.devicePixelRatio());
      expected.fill(gutter->palette().color(QPalette::Window));
      QPainter painter(&expected); painter.setRenderHint(QPainter::Antialiasing);
      auto y = [gutter](TextEditor *source, int line) {
        const int last = int(source->lineCount()) - 1;
        qreal top = source->pointYFromPositionF(source->positionFromLine(qMin(line, last)));
        if (line > last) top += source->textHeightF(last) * source->wrapCount(last);
        return top + source->viewport()->mapToGlobal(QPoint()).y() - gutter->mapToGlobal(QPoint()).y();
      };
      auto span = [&](int oldLine, int oldCount, int newLine, int newCount, DiffConnections::Kind kind) {
        DiffConnections::paintSpan(painter, gutter->palette(), gutter->rect(),
            y(baseline, oldLine), y(baseline, oldLine + oldCount), y(editor, newLine), y(editor, newLine + newCount), kind);
      };
      span(10, 1, 10, 1, DiffConnections::Replacement);
      span(11, 0, 11, 2, DiffConnections::Addition);
      span(80, 2, 82, 0, DiffConnections::Deletion);
      span(149, 1, 149, 1, DiffConnections::Replacement);
      span(150, 0, 150, 1, DiffConnections::Addition);
      painter.end();
      return actual == expected;
    };
    baseline->setFirstVisibleLine(0);
    QTRY_COMPARE(baseline->firstVisibleLine(), 0);
    QTRY_COMPARE(editor->firstVisibleLine(), 0);
    QTRY_VERIFY(matchesPaint());
    baseline->setFirstVisibleLine(76);
    QTRY_COMPARE(baseline->docLineFromVisible(baseline->firstVisibleLine()), 76);
    QTRY_COMPARE(editor->docLineFromVisible(editor->firstVisibleLine()), 78);
    QTRY_VERIFY(matchesPaint());
    editor->setFirstVisibleLine(140);
    QTRY_VERIFY(qAbs(editor->docLineFromVisible(editor->firstVisibleLine()) -
                    baseline->docLineFromVisible(baseline->firstVisibleLine())) <= 1);
    QTRY_VERIFY(matchesPaint());
    QCOMPARE(editor->get_text_range(0, editor->textLength()), changed);
    diff->showNormal(); diff->resize(1101, 690);
    QTRY_VERIFY(qAbs(baseline->width() - editor->width()) <= 1);
    QTRY_VERIFY(qAbs(editor->docLineFromVisible(editor->firstVisibleLine()) -
                    baseline->docLineFromVisible(baseline->firstVisibleLine())) <= 1);
    QTRY_VERIFY(matchesPaint());
    editor->beginUndoAction();
    editor->setTargetRange(0, editor->textLength());
    editor->replaceTarget(original.size(), original.constData());
    editor->endUndoAction();
    QTRY_VERIFY(diff->findChild<QLabel *>("DiffWindowPosition")->text().endsWith("/ 0"));
    const auto blank = gutter->grab().toImage();
    QCOMPARE(blank.pixelColor(blank.width() / 2, blank.height() / 2), gutter->palette().color(QPalette::Window));
    editor->undo();
    QCOMPARE(editor->get_text_range(0, editor->textLength()), changed);
    QTRY_VERIFY(diff->findChild<QLabel *>("DiffWindowPosition")->text().endsWith("/ 3"));
    QString scrollState;
    auto knownCorrespondence = [&] {
      const int left = baseline->docLineFromVisible(baseline->firstVisibleLine());
      const int right = editor->docLineFromVisible(editor->firstVisibleLine());
      const int expected = left < 11 ? left : left < 80 ? left + 2 : left < 82 ? 82 : left;
      const bool atEnd = baseline->firstVisibleLine() + baseline->linesOnScreen() >= baseline->lineCount() - 1 ||
          editor->firstVisibleLine() + editor->linesOnScreen() >= editor->lineCount() - 1;
      scrollState = QString("Linked scroll after Undo: left=%1 right=%2 expected=%3 EOF=%4")
          .arg(left).arg(right).arg(expected).arg(atEnd);
      return qAbs(right - expected) <= (atEnd ? 1 : 0);
    };
    QTRY_VERIFY2(knownCorrespondence(), qPrintable(scrollState));
    baseline->setFirstVisibleLine(76);
    QTRY_COMPARE(editor->docLineFromVisible(editor->firstVisibleLine()), 78);
    QTRY_VERIFY(matchesPaint());
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      diff->showMaximized();
      QTRY_VERIFY(diff->isMaximized());
      QCoreApplication::processEvents();
      baseline->setFirstVisibleLine(0);
      QTRY_COMPARE(baseline->firstVisibleLine(), 0);
      QTRY_COMPARE(editor->firstVisibleLine(), 0);
      QTRY_VERIFY(qAbs(baseline->width() - editor->width()) <= 1);
      QTRY_VERIFY(matchesPaint());
      QVERIFY(diff->grab().save(QDir(screenshots).filePath(history ? "b096-diff-window-history.png" : "b096-diff-window-main.png")));
    }
    // Undo restored the original loaded Working bytes, so closing is clean.
    QVERIFY(!editor->modify());
    QVERIFY(diff->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void doubleClickDiffWindowEditsWorkingSafely_data() {
    QTest::addColumn<bool>("history");
    QTest::newRow("main") << false;
    QTest::newRow("history") << true;
  }
  void doubleClickDiffWindowEditsWorkingSafely() {
    QFETCH(bool, history);
    Test::ScratchRepository repo;
    prepare(repo);
    const auto root = repo->workdir().path();
    auto git = [&root](const QStringList &args) {
      QProcess process;
      process.start("git", QStringList{"-C", root} + args);
      if (!process.waitForFinished() || process.exitCode()) qFatal("Fixture Git failed");
      return process.readAllStandardOutput();
    };
    auto write = [&root](const QString &path, const QByteArray &bytes) {
      QFile file(QDir(root).filePath(path));
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
    };
    auto read = [&root](const QString &path) {
      QFile file(QDir(root).filePath(path));
      if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
      return file.readAll();
    };
    QByteArray original = QByteArray::fromHex("efbbbf");
    for (int i = 0; i < 40; ++i) original += "unchanged line " + QByteArray::number(i) + "\r\n";
    original += "index without final newline";
    write("old name.txt", original);
    git({"add", "old name.txt"}); git({"commit", "-m", "Add comparison fixture"});
    QVERIFY(QFile::rename(QDir(root).filePath("old name.txt"), QDir(root).filePath("new name.txt")));
    git({"add", "-A", "--", "old name.txt", "new name.txt"});
    const auto staged = git({"show", ":new name.txt"});
    const auto working = original + " working";
    write("new name.txt", working);
    QSettings().setValue("workspace/diffMode", 2);
    QSettings().setValue("workspace/ignoreWhitespace", false);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 1000); window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(history ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto doubleClick = [view](const QString &treeName, const QString &path) {
      auto tree = view->findChild<TreeView *>(treeName);
      if (!tree) return false;
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (matches.isEmpty()) return false;
      tree->scrollTo(matches.first());
      tree->selectionModel()->setCurrentIndex(matches.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(matches.first()).center());
      QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(matches.first()).center());
      return true;
    };
    auto answer = [](QMessageBox::StandardButton button, bool &clicked) {
      clicked = false;
      QTimer::singleShot(0, [button, &clicked] {
        auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (box && box->button(button)) { QTest::mouseClick(box->button(button), Qt::LeftButton); clicked = true; }
      });
    };
    QVERIFY(doubleClick("Unstaged", "new name.txt"));
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    QPointer<DiffWindow> diff = view->findChild<DiffWindow *>();
    QTRY_VERIFY(diff->isMaximized());
    auto editor = diff->findChild<TextEditor *>("DiffWindowWorking");
    auto baseline = diff->findChild<TextEditor *>("DiffWindowBaseline");
    auto save = diff->findChild<QPushButton *>("SaveDiffWindow");
    auto reload = diff->findChild<QPushButton *>("ReloadDiffWindow");
    auto comparison = diff->findChild<QComboBox *>("DiffWindowComparison");
    QTRY_VERIFY(editor->isVisible() && !editor->readOnly());
    QCOMPARE(comparison->currentIndex(), int(DiffWindow::IndexWorking));
    QCOMPARE(editor->get_text_range(0, editor->textLength()), working);
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    editor->appendText(6, " draft");
    const auto draft = working + " draft";
    QTRY_VERIFY(save->isEnabled());
    QTRY_VERIFY(diff->findChild<QLabel *>("DiffWindowPosition")->text().endsWith("/ 1"));
    QVERIFY(editor->markerGet(40) & (1 << 20));
    // Debounced diff rebuild must preserve the native Undo transaction.
    editor->undo();
    QCOMPARE(editor->get_text_range(0, editor->textLength()), working);
    editor->redo();
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    Test::refresh(view, true);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      QTest::qWait(150);
      QVERIFY(diff->grab().save(QDir(screenshots).filePath(history ? "diff-window-history.png" : "diff-window-main.png")));
    }
    bool clicked;
    answer(QMessageBox::Cancel, clicked); QVERIFY(!diff->close()); QVERIFY(clicked);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    answer(QMessageBox::Cancel, clicked); QVERIFY(!view->close()); QVERIFY(clicked);
    answer(QMessageBox::Cancel, clicked); QVERIFY(!window->close()); QVERIFY(clicked);
    answer(QMessageBox::Cancel, clicked); reload->click(); QVERIFY(clicked);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    write("new name.txt", "external writer\n");
    save->click(); QTRY_VERIFY(save->isEnabled());
    QCOMPARE(read("new name.txt"), QByteArray("external writer\n"));
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    QTRY_VERIFY(diff->findChild<QMessageBox *>("GitOperationErrorDialog"));
    for (auto message : diff->findChildren<QMessageBox *>()) message->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    answer(QMessageBox::Discard, clicked); reload->click(); QVERIFY(clicked);
    QTRY_COMPARE(editor->get_text_range(0, editor->textLength()), QByteArray("external writer\n"));
    editor->appendText(5, "saved");
    diff->activateWindow();
    QTRY_VERIFY(diff->isActiveWindow());
    editor->QWidget::setFocus();
    QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
    QTRY_VERIFY(!save->isEnabled() && !editor->modify() && !editor->readOnly());
    QCOMPARE(read("new name.txt"), QByteArray("external writer\nsaved"));
    QCOMPARE(git({"show", ":new name.txt"}), staged);
    QVERIFY(diff->close());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(diff.isNull());
    window->activateWindow(); Test::refresh(view, true);
    // The tiny replacement Working file no longer resembles the staged
    // rename. HEAD identity still comes from the actual staged comparison,
    // including when the window starts from the Working row.
    QVERIFY(doubleClick("Unstaged", "new name.txt"));
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    diff = view->findChild<DiffWindow *>();
    editor = diff->findChild<TextEditor *>("DiffWindowWorking");
    baseline = diff->findChild<TextEditor *>("DiffWindowBaseline");
    comparison = diff->findChild<QComboBox *>("DiffWindowComparison");
    QTRY_VERIFY(editor->isVisible() && !editor->readOnly());
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    comparison->setCurrentIndex(DiffWindow::HeadWorking);
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), QByteArray("external writer\nsaved"));
    comparison->setCurrentIndex(DiffWindow::HeadIndex);
    QVERIFY(editor->readOnly());
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), staged);
    QVERIFY(diff->close());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(diff.isNull());
    window->activateWindow();
    // Staged rows immediately expose HEAD → Working, with a read-only Index selector.
    QVERIFY(doubleClick("Staged", "new name.txt"));
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    diff = view->findChild<DiffWindow *>();
    editor = diff->findChild<TextEditor *>("DiffWindowWorking");
    baseline = diff->findChild<TextEditor *>("DiffWindowBaseline");
    comparison = diff->findChild<QComboBox *>("DiffWindowComparison");
    save = diff->findChild<QPushButton *>("SaveDiffWindow");
    QTRY_VERIFY(editor->isVisible() && !editor->readOnly());
    QCOMPARE(comparison->currentIndex(), int(DiffWindow::HeadWorking));
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    editor->appendText(7, " staged"); save->click();
    QTRY_VERIFY(!editor->modify() && !editor->readOnly());
    QCOMPARE(git({"show", ":new name.txt"}), staged);
    comparison->setCurrentIndex(DiffWindow::HeadIndex);
    QVERIFY(editor->readOnly());
    QCOMPARE(editor->get_text_range(0, editor->textLength()), staged);
    QCOMPARE(baseline->get_text_range(0, baseline->textLength()), original);
    comparison->setCurrentIndex(DiffWindow::IndexWorking);
    QVERIFY(!editor->readOnly());
    editor->appendText(7, " cancel");
    answer(QMessageBox::Discard, clicked); QVERIFY(diff->close()); QVERIFY(clicked);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(diff.isNull());
    QCOMPARE(read("new name.txt"), QByteArray("external writer\nsaved staged"));
    window->activateWindow();
    // Historical selection opens historical blobs, never today's Working bytes.
    const auto historicalCommit = repo->head().target();
    auto files = view->findChild<DoubleTreeWidget *>();
    QVERIFY(files);
    view->selectCommit(historicalCommit, "old name.txt");
    QTRY_VERIFY(view->commits().size() == 1 && view->commits().first() == historicalCommit);
    // The graph selection changes synchronously, but the file inventory is
    // intentionally retained until the asynchronous historical diff arrives.
    if (files->isLoadingDiff()) {
      auto tree = view->findChild<TreeView *>("Unstaged");
      const auto stale = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          "old name.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (!stale.isEmpty()) {
        // Deliver the signal directly without processing the queued diff result.
        emit tree->doubleClicked(stale.first());
        QVERIFY(!view->findChild<DiffWindow *>());
      }
    }
    QTRY_VERIFY(!files->isLoadingDiff() && !files->isWorkingTreeComparison());
    QTRY_VERIFY(doubleClick("Unstaged", "old name.txt"));
    QTRY_VERIFY(view->findChild<DiffWindow *>());
    diff = view->findChild<DiffWindow *>();
    QTRY_VERIFY(diff->isMaximized());
    QVERIFY(!diff->findChild<QPushButton *>("SaveDiffWindow")->isVisible());
    auto historical = diff->findChild<SideBySideDiff *>();
    QVERIFY(historical->isVisible());
    QVERIFY(historical->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("index without final newline"));
    QVERIFY(!historical->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("external writer"));
    QVERIFY(diff->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window->close(); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void largeComparisonPreservesRendererAndCancelsStaleResults() {
    Test::ScratchRepository repo;
    prepare(repo);
    QByteArray contents;
    for (int i = 0; i < 6000; ++i)
      contents += "large marker " + QByteArray::number(i) + QByteArray(180, 'x') + '\n';
    QFile file(repo->workdir().filePath("large.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(contents), contents.size());
    file.close();
    QSettings().setValue("workspace/diffMode", 2);
    QSettings().setValue("workspace/ignoreWhitespace", false);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto select = [tree](const QString &path) {
      const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      QVERIFY(!matches.isEmpty());
      tree->selectionModel()->setCurrentIndex(matches.first(),
          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    };
    auto side = view->findChild<SideBySideDiff *>();
    auto force = view->findChild<QAction *>("ForceCompare");
    auto limited = view->findChild<QPlainTextEdit *>("LimitedUnifiedComparison");
    QVERIFY(side && force && limited);
    select("large.txt");
    QTRY_VERIFY(force->isVisible());
    QVERIFY(side->isVisible());
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("1 MiB"));
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("Index vs. Working Tree"));
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QDir().mkpath(screenshots);
      QVERIFY(window->grab().save(QDir(screenshots).filePath("large-comparison-main.png")));
    }
    QCOMPARE(QSettings().value("workspace/diffMode").toInt(), 2);
    force->trigger();
    // Select a different file before the queued worker can deliver a result.
    select("sample.cpp");
    QTRY_VERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("return 2"));
    QTest::qWait(100);
    QVERIFY(!side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("large marker"));
    select("large.txt");
    force->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!force->isVisible(), 15000);
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("large marker 5999"));
    QVERIFY(!side->findChild<QToolButton *>("StageDiffBlock") ||
            !side->findChild<QToolButton *>("StageDiffBlock")->isVisible());
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    select("large.txt");
    view->findChild<QAction *>("diff.mode.1")->trigger();
    QTRY_VERIFY(force->isVisible());
    QVERIFY(limited->isVisible());
    QVERIFY(limited->toPlainText().contains("1 MiB"));
    force->trigger();
    // The same action is an explicit cancellation while the worker is active.
    force->trigger();
    QVERIFY(force->isVisible());
    QVERIFY(limited->toPlainText().contains("1 MiB"));
    force->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!force->isVisible(), 15000);
    QVERIFY(limited->toPlainText().contains("+large marker 5999"));
    auto panel = view->findChild<DoubleTreeWidget *>(); QVERIFY(panel);
    auto query = view->findChild<QLineEdit *>("DiffSearch"); QVERIFY(query);
    panel->find(); QTRY_VERIFY(query->isVisible());
    QVERIFY(query->isEnabled());
    query->window()->activateWindow();
    QTest::mouseClick(query, Qt::LeftButton);
    QTRY_COMPARE(QApplication::focusWidget(), query);
    query->setText("large marker"); QTest::keyClick(query, Qt::Key_Return);
    QTRY_COMPARE(limited->textCursor().selectedText(), QString("large marker"));
    const int firstHit = limited->textCursor().selectionStart();
    panel->findNext(); QVERIFY(limited->textCursor().selectionStart() > firstHit);
    panel->findPrevious(); QCOMPARE(limited->textCursor().selectionStart(), firstHit);
    panel->navigateChange();
    QCOMPARE(limited->textCursor().selectedText(), QString::fromUtf8("+" + contents.left(contents.indexOf('\n'))));
    const int changePosition = limited->textCursor().selectionStart();
    panel->navigateChange(); QCOMPARE(limited->textCursor().selectionStart(), changePosition);
    panel->navigateChange(true); QCOMPARE(limited->textCursor().selectionStart(), changePosition);
    QVERIFY(limited->isVisible());
    QCOMPARE(view->findChild<BlameEditor *>()->editor()->textLength(), 0);
    if (!screenshots.isEmpty())
      QVERIFY(window->grab().save(QDir(screenshots).filePath("large-comparison-history.png")));
    QCOMPARE(QSettings().value("workspace/diffMode").toInt(), 1);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), contents);
    file.close();
    QCOMPARE(repo->index().isStaged("large.txt"), git::Index::Unstaged);
    // Full-context Force Compare can have one @@ hunk but several real change
    // runs. A modest tracked fixture exceeds the line limit without huge bytes.
    QByteArray baseline, changed;
    for (int line = 0; line < 11020; ++line) {
      const auto original = "baseline " + QByteArray::number(line);
      baseline += original + '\n';
      changed += ((line < 5001 || (line >= 6000 && line < 11001))
          ? "changed " + QByteArray::number(line) : original) + '\n';
    }
    QFile runs(repo->workdir().filePath("runs.txt"));
    QVERIFY(runs.open(QIODevice::WriteOnly)); QCOMPARE(runs.write(baseline), baseline.size()); runs.close();
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "runs.txt"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "commit", "--only", "-m", "Run navigation baseline", "--", "runs.txt"}), 0);
    QVERIFY(runs.open(QIODevice::WriteOnly)); QCOMPARE(runs.write(changed), changed.size()); runs.close();
    QVERIFY(repo->index().reload());
    Test::refresh(view, true); select("runs.txt");
    QTRY_VERIFY(force->isVisible()); QVERIFY(limited->isVisible());
    QFile indexFile(repo->dir().filePath("index")); QVERIFY(indexFile.open(QIODevice::ReadOnly));
    const auto indexBytes = indexFile.readAll(); indexFile.close();
    force->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!force->isVisible(), 15000);
    QCOMPARE(limited->toPlainText().count("\n@@"), 1);
    auto cursor = limited->textCursor(); cursor.movePosition(QTextCursor::Start); limited->setTextCursor(cursor);
    panel->navigateChange();
    QCOMPARE(limited->textCursor().selectedText(), QString("-baseline 0"));
    const int firstRun = limited->textCursor().selectionStart();
    panel->navigateChange();
    QCOMPARE(limited->textCursor().selectedText(), QString("-baseline 6000"));
    const int secondRun = limited->textCursor().selectionStart(); QVERIFY(secondRun > firstRun);
    panel->navigateChange(); QCOMPARE(limited->textCursor().selectionStart(), firstRun);
    panel->navigateChange(true); QCOMPARE(limited->textCursor().selectionStart(), secondRun);
    panel->navigateChange(true); QCOMPARE(limited->textCursor().selectionStart(), firstRun);
    QCOMPARE(view->findChild<BlameEditor *>()->editor()->textLength(), 0);
    QVERIFY(runs.open(QIODevice::ReadOnly)); QCOMPARE(runs.readAll(), changed); runs.close();
    QCOMPARE(repo->index().isStaged("runs.txt"), git::Index::Unstaged);
    QVERIFY(indexFile.open(QIODevice::ReadOnly)); QCOMPARE(indexFile.readAll(), indexBytes); indexFile.close();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void forcedTrackedComparisonKeepsIndexAndWorkingSides() {
    Test::ScratchRepository repo;
    prepare(repo);
    QByteArray staged;
    for (int i = 0; i < 10100; ++i) staged += "index line " + QByteArray::number(i) + '\n';
    QFile file(repo->workdir().filePath("tracked.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(staged), staged.size());
    file.close();
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "tracked.txt"}), 0);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("working bytes are different\n"), qint64(28));
    file.close();
    QSettings().setValue("workspace/diffMode", 2);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1500, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Staged");
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "tracked.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    view->findChild<QAction *>("comparison.2")->trigger();
    auto force = view->findChild<QAction *>("ForceCompare");
    auto side = view->findChild<SideBySideDiff *>();
    QTRY_VERIFY(force->isVisible());
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("HEAD vs. Index"));
    force->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!force->isVisible(), 15000);
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("index line 10099"));
    QVERIFY(!side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("working bytes"));
    view->findChild<QAction *>("comparison.1")->trigger();
    QTRY_VERIFY(force->isVisible());
    force->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!force->isVisible(), 15000);
    QVERIFY(side->findChild<QPlainTextEdit *>("DiffOld")->toPlainText().contains("index line 10099"));
    QCOMPARE(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().trimmed(),
             QString("working bytes are different"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }

  void staleBlockTransferReportsFailureAndKeepsContent() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    view->findChild<QAction *>("comparison.1")->trigger();
    auto side = view->findChild<SideBySideDiff *>();
    QTRY_VERIFY_WITH_TIMEOUT(side->findChild<QToolButton *>("StageDiffBlock") &&
        side->findChild<QToolButton *>("StageDiffBlock")->isEnabled(), 10000);
    const auto content = side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText();
    QFile file(repo->workdir().filePath("sample.cpp"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray external("external working draft\n");
    QCOMPARE(file.write(external), external.size());
    file.close();
    QTest::mouseClick(side->findChild<QToolButton *>("StageDiffBlock"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(view->findChild<QMessageBox *>("BlockTransferFailure"), 10000);
    auto failure = view->findChild<QMessageBox *>("BlockTransferFailure");
    QVERIFY(!failure->text().isEmpty());
    QCOMPARE(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText(), content);
    QProcess show;
    show.start("git", {"-C", repo->workdir().path(), "show", ":sample.cpp"});
    QVERIFY(show.waitForFinished());
    QCOMPARE(show.exitCode(), 0);
    QCOMPARE(show.readAllStandardOutput(), QByteArray("// Workspace\nint main() {\n  return 1;\n}\n"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), external);
    failure->reject();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void partialBlockControlsPreserveOtherChanges_data() {
    QTest::addColumn<bool>("unstage");
    QTest::addColumn<bool>("missingNewline");
    QTest::newRow("stage") << false << false;
    QTest::newRow("unstage") << true << false;
    QTest::newRow("stage EOF") << false << true;
    QTest::newRow("unstage EOF") << true << true;
  }
  void partialBlockControlsPreserveOtherChanges() {
    QFETCH(bool, unstage);
    QFETCH(bool, missingNewline);
    Test::ScratchRepository repo;
    const auto path = repo->workdir().path();
    auto write = [&repo](const QString &name, const QByteArray &bytes) {
      QFile file(repo->workdir().filePath(name));
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
    };
    auto indexed = [&path](const QString &name) {
      QProcess git;
      git.start("git", {"-C", path, "show", ":" + name});
      if (!git.waitForFinished() || git.exitCode()) qFatal("Fixture index read failed");
      return git.readAllStandardOutput();
    };
    const QByteArray base = "first old\nkeep1\nkeep2\nkeep3\nlast old" +
                            QByteArray(missingNewline ? "" : "\n");
    const QByteArray changed("first new\nkeep1\nkeep2\nkeep3\nlast new\n");
    write("block.txt", base);
    write("other.txt", "other original\n");
    repo->index().setStaged({"block.txt", "other.txt"}, true);
    QVERIFY(repo->commit("Block controls fixture"));
    write("other.txt", "other staged\n");
    repo->index().setStaged({"other.txt"}, true);
    write("block.txt", changed);
    if (unstage) {
      repo->index().setStaged({"block.txt"}, true);
      write("block.txt", "independent working draft\n");
    }
    QFile working(repo->workdir().filePath("block.txt"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    const auto workingBytes = working.readAll();
    working.close();
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    const auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "block.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    view->findChild<QAction *>(unstage ? "comparison.2" : "comparison.1")->trigger();
    auto side = view->findChild<SideBySideDiff *>();
    const QString control = unstage ? "UnstageDiffBlock" : "StageDiffBlock";
    auto target = [side, control]() -> QToolButton * {
      for (auto button : side->findChildren<QToolButton *>(control))
        if (button->isVisible() && button->isEnabled() && button->property("changeBlock").toInt() == 1)
          return button;
      return nullptr;
    };
    QTRY_VERIFY_WITH_TIMEOUT(target(), 10000);
    QCOMPARE(side->changeCount(), 2);
    QTest::mouseClick(target(), Qt::LeftButton);
    QByteArray expected;
    if (unstage) {
      expected = changed;
      expected.replace("last new\n", missingNewline ? "last old" : "last old\n");
    } else {
      expected = base;
      expected.replace(missingNewline ? "last old" : "last old\n", "last new\n");
    }
    QTRY_COMPARE_WITH_TIMEOUT(indexed("block.txt"), expected, 10000);
    QCOMPARE(indexed("other.txt"), QByteArray("other staged\n"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), workingBytes);
    working.close();
    Test::refresh(view, true);
    const auto current = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "block.txt", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!current.isEmpty());
    tree->setCurrentIndex(current.first());
    view->findChild<QAction *>(unstage ? "comparison.2" : "comparison.1")->trigger();
    auto ignore = view->findChild<QAction *>("IgnoreWhitespace");
    ignore->setChecked(true);
    QTRY_VERIFY(side->findChild<QToolButton *>(control));
    QVERIFY(!side->findChild<QToolButton *>(control)->isEnabled());
    QVERIFY(side->findChild<QToolButton *>(control)->toolTip().contains("Ignore WS"));
    ignore->setChecked(false);
    view->findChild<QAction *>("comparison.3")->trigger();
    for (auto button : side->findChildren<QToolButton *>())
      if (button->objectName() == "StageDiffBlock" || button->objectName() == "UnstageDiffBlock")
        QVERIFY(!button->isVisible());
    view->findChild<QAction *>(unstage ? "comparison.2" : "comparison.1")->trigger();
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QTest::qWait(100);
    for (auto button : side->findChildren<QToolButton *>())
      if (button->objectName() == "StageDiffBlock" || button->objectName() == "UnstageDiffBlock")
        QVERIFY(!button->isVisible());
    const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
      QTRY_VERIFY_WITH_TIMEOUT(side->findChild<QToolButton *>(control) &&
          side->findChild<QToolButton *>(control)->isVisible() &&
          side->findChild<QToolButton *>(control)->isEnabled(), 10000);
      QVERIFY(window->grab().save(QDir(shots).filePath(unstage ? "unstage-block-workspace.png" : "stage-block-workspace.png")));
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void indexEditorSavesDraftsIndependentlyAndGuardsCancel() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    const auto match = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!match.isEmpty());
    tree->setCurrentIndex(match.first());
    window->menuBar()->findChild<QAction *>("command.indexEditor")->trigger();
    QPointer<IndexEditorDialog> dialog = view->findChild<IndexEditorDialog *>();
    QVERIFY(dialog);
    auto status = dialog->findChild<QLabel *>("IndexEditorStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Ready."), 10000);
    auto head = dialog->findChild<TextEditor *>("IndexEditorHead");
    auto index = dialog->findChild<TextEditor *>("IndexEditorIndex");
    auto working = dialog->findChild<TextEditor *>("IndexEditorWorking");
    QVERIFY(head->readOnly());
    QVERIFY(!index->readOnly());
    auto text = [](TextEditor *editor) { return editor->get_text_range(0, editor->textLength()); };
    QVERIFY(text(head).contains("return 0"));
    QVERIFY(text(index).contains("return 1"));
    QVERIFY(text(working).contains("return 2"));
    const QByteArray workingDraft("// Workspace\nint main() {\n  return 3;\n}\n");
    working->setTargetRange(0, working->textLength());
    working->replaceTarget(workingDraft.size(), workingDraft.constData());
    working->setSel(working->positionFromLine(2), working->positionFromLine(3));
    QTest::mouseClick(dialog->findChild<QPushButton *>("TakeWorkingLines"), Qt::LeftButton);
    QVERIFY(text(index).contains("return 3"));
    auto saveIndex = dialog->findChild<QPushButton *>("SaveIndexDraft");
    auto saveWorking = dialog->findChild<QPushButton *>("SaveWorkingDraft");
    QVERIFY(saveIndex->isEnabled());
    QVERIFY(saveWorking->isEnabled());
    QTest::mouseClick(saveIndex, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Index saved."), 10000);
    QVERIFY(!index->modify());
    QVERIFY(working->modify());
    auto file = repo->workdir().filePath("sample.cpp");
    QFile disk(file);
    QVERIFY(disk.open(QIODevice::ReadOnly));
    QVERIFY(disk.readAll().contains("return 2"));
    disk.close();
    QProcess show;
    show.start("git", {"-C", repo->workdir().path(), "show", ":sample.cpp"});
    QVERIFY(show.waitForFinished());
    QCOMPARE(show.readAllStandardOutput(), workingDraft);
    QTest::mouseClick(saveWorking, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Working Tree saved."), 10000);
    QVERIFY(disk.open(QIODevice::ReadOnly));
    QCOMPARE(disk.readAll(), workingDraft);
    disk.close();
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QTest::qWait(50);
      QVERIFY(dialog->grab().save(QDir(shots).filePath("index-editor.png")));
    }
    index->appendText(6, "draft\n");
    QVERIFY(index->modify());
    dialog->reject();
    auto cancel = dialog->findChild<QMessageBox *>();
    QVERIFY(cancel);
    cancel->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(dialog->isVisible());
    QVERIFY(text(index).endsWith("draft\n"));
    dialog->reject();
    auto discard = dialog->findChild<QPushButton *>("DiscardIndexEditorDrafts");
    QVERIFY(discard);
    QTest::mouseClick(discard, Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(!dialog);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void indexEditorKeepsDraftOnExternalIndexChange() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    view->openIndexEditor("sample.cpp");
    QPointer<IndexEditorDialog> dialog = view->findChild<IndexEditorDialog *>();
    QVERIFY(dialog);
    auto status = dialog->findChild<QLabel *>("IndexEditorStatus");
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith("Ready."), 10000);
    auto editor = dialog->findChild<TextEditor *>("IndexEditorIndex");
    editor->appendText(6, "draft\n");
    const auto draft = editor->get_text_range(0, editor->textLength());
    QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "add", "sample.cpp"}), 0);
    QTest::mouseClick(dialog->findChild<QPushButton *>("SaveIndexDraft"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("index entry changed"), 10000);
    QCOMPARE(editor->get_text_range(0, editor->textLength()), draft);
    QVERIFY(editor->modify());
    QVERIFY(dialog->findChild<QPushButton *>("SaveIndexDraft")->isEnabled());
    dialog->reject();
    QTest::mouseClick(dialog->findChild<QPushButton *>("DiscardIndexEditorDrafts"), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void externalCommitRefreshesWorkingFileStatus_data() {
    QTest::addColumn<bool>("linked");
    QTest::newRow("ordinary worktree") << false;
    QTest::newRow("linked worktree") << true;
  }
  void externalCommitRefreshesWorkingFileStatus() {
    qRegisterMetaType<git::Reference>("Reference");
    QFETCH(bool, linked);
    Test::ScratchRepository repo;
    prepare(repo);
    QTemporaryDir other;
    git::Repository active = repo;
    if (linked) {
      const auto workdir = other.filePath("linked tree");
      QCOMPARE(QProcess::execute("git", {"-C", repo->workdir().path(), "worktree", "add", "-b", "linked", workdir}), 0);
      active = git::Repository::open(workdir);
      QVERIFY(active.isValid());
      QFile file(active.workdir().filePath("sample.cpp"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("// Workspace\nint main() {\n  return 2;\n}\n");
    }
    QPointer<MainWindow> window = new MainWindow(active);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    QCOMPARE(view->repo().workdir().canonicalPath(), active.workdir().canonicalPath());
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto changed = [tree] {
      const auto indexes = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
      return !indexes.isEmpty() && indexes.first().data(DiffTreeModel::CategoryRole).toInt() == DiffTreeModel::Changed;
    };
    QVERIFY(changed());
    QSignalSpy references(active.notifier(), &git::RepositoryNotifier::referenceUpdated);
    QTest::qWait(100);
    const auto path = active.workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "add", "sample.cpp"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", path, "commit", "-m", "External commit"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(references.size() > 0, 7000);
    // No worktree bytes changed. Git metadata alone must invalidate the list.
    QTRY_VERIFY_WITH_TIMEOUT(!changed(), 7000);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void externalTagsAndBranchesRefreshUnifiedNavigation() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->navigationWidget()->findChild<ReferenceView *>();
    auto present = [tree](const QString &ref) {
      return !tree->model()->match(tree->model()->index(0, 0), ReferenceView::QualifiedNameRole,
          ref, 1, Qt::MatchFixedString | Qt::MatchRecursive).isEmpty();
    };
    QVERIFY(!present("refs/tags/external/tag"));
    const auto path = repo->workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "tag", "external/tag"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", path, "branch", "external/branch"}), 0);
    QTRY_VERIFY_WITH_TIMEOUT(present("refs/tags/external/tag"), 7000);
    QVERIFY(present("refs/heads/external/branch"));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void blockRevertKeepsStagingAndAllowsCancel() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
        "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    auto comparison = view->findChild<SideBySideDiff *>();
    view->findChild<QAction *>("comparison.1")->trigger();
    QTRY_VERIFY(comparison->findChild<QToolButton *>("RevertDiffBlock"));
    QTRY_VERIFY(comparison->findChild<QToolButton *>("RevertDiffBlock")->isVisible());
    auto title = view->findChild<QLabel *>("DiffTitle");
    QVERIFY(qobject_cast<QToolBar *>(title->parentWidget()));
    QCOMPARE(title->text(), QString("sample.cpp"));
    const QString path = repo->workdir().filePath("sample.cpp");
    auto read = [](const QString &path) {
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed");
      return file.readAll();
    };
    const auto working = read(path);
    const auto indexPath = repo->dir().filePath("index");
    const auto indexBytes = read(indexPath);
    QTest::mouseClick(comparison->findChild<QToolButton *>("RevertDiffBlock"), Qt::LeftButton);
    auto cancel = view->findChild<QMessageBox *>();
    QVERIFY(cancel);
    cancel->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(read(path), working);
    QCOMPARE(read(indexPath), indexBytes);
    QTest::mouseClick(comparison->findChild<QToolButton *>("RevertDiffBlock"), Qt::LeftButton);
    auto confirm = view->findChild<QPushButton *>("ConfirmRevertDiffBlock");
    QVERIFY(confirm);
    QTest::mouseClick(confirm, Qt::LeftButton);
    QTRY_COMPARE(read(path), QByteArray("// Workspace\nint main() {\n  return 1;\n}\n"));
    QCOMPARE(read(indexPath), indexBytes);
    Test::refresh(view, true);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    view->selectCommit(repo->head().target().parents().last(), "sample.cpp");
    QTRY_VERIFY(!view->isLoading());
    for (auto button : comparison->findChildren<QToolButton *>("RevertDiffBlock"))
      QVERIFY(!button->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void toolbarToggleAndConfigurableSearchMigrateAndPersist() {
    const QStringList keys{"toolbar/commands", "toolbar/configVersion", "toolbar/textBelowIcons"};
    QVariantMap saved;
    for (const auto &key : keys) saved[key] = QSettings().value(key);
    const auto restore = qScopeGuard([saved] {
      for (auto it = saved.cbegin(); it != saved.cend(); ++it)
        if (it.value().isValid()) QSettings().setValue(it.key(), it.value());
        else QSettings().remove(it.key());
    });
    QSettings().remove("toolbar/configVersion");
    QSettings().setValue("toolbar/commands", QStringList{"pull", "history", "tree", "main", "gitFlow"});
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto toolbar = window->toolBar();
    QCOMPARE(toolbar->commandIds(), QStringList({"pull", "perspective", "gitFlow", "spacer", "search"}));
    QVERIFY(!QSettings().value("toolbar/commands").toStringList().contains("tree"));
    for (const auto &command : MenuBar::instance(window)->toolbarCommands())
      QVERIFY(command.first != "tree");
    for (auto action : window->menuBar()->findChildren<QAction *>())
      QVERIFY(action->text() != "Show Tree View" && action->text() != "Show Double Tree View");
    auto toggle = window->findChild<QAction *>("command.togglePerspective");
    QVERIFY(toggle && toggle->isEnabled());
    QVERIFY(window->findChild<QAction *>("command.main"));
    QVERIFY(window->findChild<QAction *>("command.history"));
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QCOMPARE(toggle->text(), QString("History Perspective"));
    auto button = qobject_cast<QToolButton *>(toolbar->widgetForAction(toggle));
    QVERIFY(button && button->isVisible());
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(view->workspaceLayout(), RepoView::HistoryLayout);
    QCOMPARE(toggle->text(), QString("Main Perspective"));
    QCOMPARE(button->text(), toggle->text());
    QTest::mouseClick(button, Qt::LeftButton);
    QCOMPARE(view->workspaceLayout(), RepoView::WorkingTreeLayout);
    QCOMPARE(button->text(), toggle->text());
    window->findChild<QAction *>("command.history")->trigger();
    QCOMPARE(toggle->text(), QString("Main Perspective"));
    Test::ScratchRepository second;
    auto other = window->addTab(second);
    other->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QCOMPARE(toggle->text(), QString("History Perspective"));
    window->addTab(repo);
    QCOMPARE(toggle->text(), QString("Main Perspective"));
    auto search = toolbar->searchField();
    search->setText("workspace");
    toolbar->applyCommands({"search", "spacer", "perspective", "gitFlow"}, true);
    QTRY_VERIFY(search->isVisible());
    QTRY_VERIFY(search->geometry().center().x() < toolbar->widgetForAction(toggle)->geometry().center().x());
    QCOMPARE(search->text(), QString("workspace"));
    toolbar->applyCommands({"perspective"}, true);
    QVERIFY(search->isHidden());
    QVERIFY(search->text().isEmpty());
    const QStringList chosen{"perspective", "search", "spacer", "gitFlow"};
    toolbar->applyCommands(chosen, true);
    QTRY_VERIFY(search->isVisible());
    QTRY_VERIFY(search->geometry().center().x() > toolbar->widgetForAction(toggle)->geometry().center().x());
    QStringList available;
    QTimer::singleShot(0, window, [&] {
      auto dialog = toolbar->findChild<QDialog *>("ConfigureToolbar");
      if (!dialog) return;
      if (auto list = dialog->findChild<QListWidget *>("AvailableCommands"))
        for (int i = 0; i < list->count(); ++i) available << list->item(i)->data(Qt::UserRole).toString();
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) dialog->grab().save(QDir(shots).filePath("toolbar-configuration.png"));
      dialog->reject();
    });
    toolbar->configureCommands();
    QVERIFY(available.contains("search") && available.contains("perspective"));
    QVERIFY(!available.contains("main") && !available.contains("history"));
    QVERIFY(!available.contains("tree"));
    for (const auto &id : {"sync", "applyStash", "popStash", "fetchMore"})
      QVERIFY(available.contains(id));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCOMPARE(window->toolBar()->commandIds(), chosen);
    QTRY_VERIFY(window->toolBar()->searchField()->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void fileNavigationAvoidsHiddenEditors() {
    const auto previousMode = QSettings().value("workspace/diffMode");
    const auto previousList = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList);
    const auto previousSingle = Settings::instance()->value(Setting::Id::ShowChangedFilesInSingleView);
    const auto restoreSettings = qScopeGuard([previousMode, previousList, previousSingle] {
      if (previousMode.isValid()) QSettings().setValue("workspace/diffMode", previousMode);
      else QSettings().remove("workspace/diffMode");
      Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previousList);
      Settings::instance()->setValue(Setting::Id::ShowChangedFilesInSingleView, previousSingle);
    });
    Test::ScratchRepository scratch;
    const auto profilePath = qEnvironmentVariable("GIT_MANAGER_PROFILE_REPOSITORY");
    git::Repository repo;
    if (profilePath.isEmpty()) {
      prepare(scratch);
      repo = scratch;
    } else {
      // Explicit opt-in read-only navigation profiling. This test never stages,
      // commits or checks out anything in the supplied repository.
      repo = git::Repository::open(profilePath);
      QVERIFY(repo.isValid());
    }
    QSettings().setValue("workspace/diffMode", 2);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesInSingleView, true);
    QPointer<MainWindow> window = new MainWindow(repo);
    const auto closeWindow = qScopeGuard([window] {
      if (window) window->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    });
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    QVERIFY(tree);
    QTRY_VERIFY(tree->model()->rowCount() > 0);
    auto blame = view->findChild<BlameEditor *>();
    auto unified = view->findChild<DiffView *>();
    QVERIFY(blame && unified);
    qint64 total = 0, maximum = 0;
    const int rows = qMin(40, tree->model()->rowCount());
    for (int pass = 0; pass < 2; ++pass) {
      for (int row = 0; row < rows; ++row) {
        QElapsedTimer timer;
        timer.start();
        tree->setCurrentIndex(tree->model()->index(row, 0));
        QCoreApplication::processEvents();
        const auto elapsed = timer.elapsed();
        total += elapsed;
        maximum = qMax(maximum, elapsed);
      }
    }
    qInfo() << "File navigation:" << rows * 2 << "selections, total" << total << "ms, maximum" << maximum << "ms";
    QVERIFY2(blame->path().isEmpty(), "Hidden Blame must not load or lex the selected file");
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(unified->findChildren<FileWidget *>().size(), 0);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void historyMetadataFitsNarrowPanel() {
    const auto previousLocale = QLocale();
    const auto restoreLocale = qScopeGuard([previousLocale] { QLocale::setDefault(previousLocale); });
    QLocale::setDefault(QLocale(QLocale::Ukrainian, QLocale::Ukraine));
    Test::ScratchRepository repo;
    prepare(repo);
    const QString path = repo->workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "-c", "user.name=Workspace Example Contributor",
        "-c", "user.email=contributor@example.test", "commit", "-m", "History panel wrapping"}), 0);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1440, 900);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    window->resetPerspective();
    view->selectCommit(repo->head().target(), "sample.cpp");
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto horizontal = view->findChild<QSplitter *>("WorkspaceDetailsSplitter");
    horizontal->setSizes({850, 420});
    auto metadata = view->findChild<QWidget *>("HistoricalCommitDetails");
    QVERIFY(metadata && metadata->isVisible());
    auto identitiesFit = [metadata] {
      for (auto label : metadata->findChildren<QLabel *>()) {
        if (!label->isVisible() || label->text().isEmpty()) continue;
        const auto bounds = QRect(label->mapTo(metadata, QPoint()), label->size());
        if (!metadata->rect().contains(bounds)) return false;
        if (!label->parentWidget()->rect().contains(label->geometry())) return false;
      }
      return true;
    };
    QTRY_VERIFY(identitiesFit());
    QTRY_VERIFY(metadata->width() < horizontal->width() * 0.43);
    for (const auto width : {360, 540, 420}) {
      horizontal->setSizes({850, width});
      QTRY_VERIFY(identitiesFit());
      view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
      QVERIFY(metadata->isHidden());
      view->setWorkspaceLayout(RepoView::HistoryLayout);
      QTRY_VERIFY(identitiesFit());
    }
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(window->grab().save(QDir(shots).filePath("history-narrow.png")));
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void panelsFocusAndMaximize_data() {
    QTest::addColumn<QString>("command");
    QTest::addColumn<int>("panel");
    QTest::addColumn<int>("perspective");
    const QStringList names{"Repositories", "Branches", "Files", "Changes", "Journal", "Commit", "Output"};
    for (int layout = 0; layout < 2; ++layout)
      for (int i = 0; i < names.size(); ++i)
        QTest::newRow(qPrintable(QString("%1-%2").arg(layout).arg(names[i]))) << names[i] << i - 1 << layout;
  }
  void panelsFocusAndMaximize() {
    QFETCH(QString, command);
    QFETCH(int, panel);
    QFETCH(int, perspective);
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    window->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    view->setWorkspaceLayout(static_cast<RepoView::WorkspaceLayout>(perspective));
    window->resetPerspective();
    auto action = window->findChild<QAction *>("command.focus" + command);
    QVERIFY(action && action->isEnabled());
    if (panel <= 0) {
      auto navigation = window->findChild<QSplitter *>("RepositoryNavigation");
      navigation->setSizes(panel < 0 ? QList<int>{0, 800} : QList<int>{800, 0});
      window->setSideBarVisible(false);
    }
    QTest::keySequence(window, action->shortcut());
    auto root = panel < 0 ? window->findChild<QWidget *>("RepositoriesPanel")
                         : view->panelWidget(static_cast<RepoView::WorkspacePanel>(panel));
    QVERIFY(root);
    auto focused = [root] {
      auto focus = QApplication::focusWidget();
      return focus && (focus == root || root->isAncestorOf(focus));
    };
    QTRY_VERIFY(focused());
    if (panel == RepoView::CommitPanel) {
      auto dialog = view->findChild<QDialog *>("WorkspaceCommitDialog");
      QVERIFY(dialog && dialog->isVisible());
      QVERIFY(root->window() == dialog);
      QVERIFY(!window->isPanelMaximized());
      dialog->reject();
      QVERIFY(!root->isVisible());
      window->close();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      return;
    }
    // Complete asynchronous selection changes before recording geometry.
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QCoreApplication::processEvents();
    auto normal = view->sizes();
    auto detail = view->findChild<QSplitter *>("WorkspaceDetailsSplitter")->sizes();
    auto outer = qobject_cast<QSplitter *>(window->centralWidget());
    auto outside = outer->sizes();
    auto maximize = window->findChild<QAction *>("command.maximizePanel");
    QVERIFY(maximize);
    QTest::keySequence(window, maximize->shortcut());
    QVERIFY(window->isPanelMaximized());
    QVERIFY(maximize->isChecked());
    QVERIFY(root->isVisible());
    QTRY_VERIFY(root->width() >= window->centralWidget()->width() * 0.9);
    QTRY_VERIFY(root->height() >= window->centralWidget()->height() * 0.9);
    for (auto other : {RepoView::BranchesPanel, RepoView::FilesPanel, RepoView::ChangesPanel,
                        RepoView::JournalPanel, RepoView::CommitPanel, RepoView::OutputPanel}) {
      auto widget = view->panelWidget(other);
      if (widget != root) QVERIFY2(!widget->isVisible(), qPrintable(command + " left another panel visible"));
    }
    QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty() && command == "Changes" && perspective == 0)
      QVERIFY(window->grab().save(QDir(shots).filePath("maximized-changes.png")));
    QTest::keySequence(window, maximize->shortcut());
    QVERIFY(!window->isPanelMaximized());
    QVERIFY(!maximize->isChecked());
    QTRY_COMPARE(view->sizes(), normal);
    QCOMPARE(view->findChild<QSplitter *>("WorkspaceDetailsSplitter")->sizes(), detail);
    QCOMPARE(outer->sizes(), outside);
    QTRY_VERIFY(focused());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void perspectiveGeometryAndReset() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    window->resetPerspective();
    auto defaults = view->sizes();
    auto outer = qobject_cast<QSplitter *>(window->centralWidget());
    auto navigation = window->findChild<QSplitter *>("RepositoryNavigation");
    view->setSizes({260, 410, 180, 0});
    outer->setSizes({310, 1200});
    navigation->setSizes({230, 600});
    const auto mainParts = view->sizes(), mainOuter = outer->sizes(), mainNav = navigation->sizes();
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    window->resetPerspective();
    view->setSizes({400, 420, 0});
    auto horizontal = view->findChild<QSplitter *>("WorkspaceDetailsSplitter");
    horizontal->setSizes({620, 380});
    const auto historyParts = view->sizes(), historyDetail = horizontal->sizes();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QCOMPARE(view->sizes(), mainParts);
    QCOMPARE(outer->sizes(), mainOuter);
    QCOMPARE(navigation->sizes(), mainNav);
    window->resetPerspective();
    QCOMPARE(view->sizes(), defaults);
    view->focusPanel(RepoView::ChangesPanel);
    window->setPanelMaximized(true);
    window->resetPerspective();
    QVERIFY(!window->isPanelMaximized());
    QCOMPARE(view->sizes(), defaults);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QCOMPARE(view->sizes(), historyParts);
    QCOMPARE(horizontal->sizes(), historyDetail);
    QVERIFY(window->findChild<QAction *>("command.history")->isChecked());
    QVERIFY(!window->findChild<QAction *>("command.main")->isChecked());

    view->focusPanel(RepoView::ChangesPanel);
    window->setPanelMaximized(true);
    QVERIFY(window->isPanelMaximized());
    Test::ScratchRepository second;
    auto newView = window->addTab(second);
    QVERIFY(!window->isPanelMaximized());
    QCOMPARE(window->currentView(), newView);
    QVERIFY(newView->navigationWidget()->isVisible());
    window->addTab(repo);
    // A second tab adds a tab bar and changes the available height. Preserve
    // the user's proportions rather than asserting identical pixel heights.
    auto sameProportions = [](const QList<int> &actual, const QList<int> &expected) {
      if (actual.size() != expected.size()) return false;
      int aTotal = 0, eTotal = 0;
      for (int value : actual) aTotal += value;
      for (int value : expected) eTotal += value;
      for (int i = 0; i < actual.size(); ++i)
        if (qAbs(actual[i] * eTotal - expected[i] * aTotal) > 2 * eTotal) return false;
      return true;
    };
    QTRY_VERIFY(sameProportions(view->sizes(), historyParts));
    auto fullscreen = window->findChild<QAction *>("command.fullScreen");
    fullscreen->trigger();
    QVERIFY(window->isFullScreen());
    fullscreen->trigger();
    QVERIFY(!window->isFullScreen());
    view->focusPanel(RepoView::ChangesPanel);
    window->setPanelMaximized(true);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QVERIFY(!window->isPanelMaximized());
    QCOMPARE(window->currentView()->workspaceLayout(), RepoView::HistoryLayout);
    QCOMPARE(window->currentView()->sizes(), historyParts);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void outputPreservesWorkspacePanels() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      window->resetPerspective();
      view->setLogVisible(true);
      QVERIFY(view->isLogVisible());
      QVERIFY(view->sizes().last() > 0);
      for (auto panel : {RepoView::FilesPanel, RepoView::ChangesPanel, RepoView::JournalPanel}) {
        QVERIFY(view->panelWidget(panel)->isVisible());
        QVERIFY(view->panelWidget(panel)->height() > 80);
      }
      view->setLogVisible(false);
      QCOMPARE(view->sizes().last(), 0);
      QVERIFY(!view->isLogVisible());
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void resizedWindowPreservesPanelProportions() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto proportional = [](const QList<int> &actual, const QList<int> &before) {
      if (actual.size() != before.size()) return false;
      int total = 0, oldTotal = 0;
      for (int size : actual) total += size;
      for (int size : before) oldTotal += size;
      for (int i = 0; i < actual.size(); ++i)
        if (qAbs(actual[i] * oldTotal - before[i] * total) > 3 * oldTotal) return false;
      return true;
    };
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      window->resize(1600, 1000);
      view->setWorkspaceLayout(layout);
      window->resetPerspective();
      QCoreApplication::processEvents();
      auto before = view->sizes();
      auto horizontal = view->findChild<QSplitter *>("WorkspaceDetailsSplitter");
      auto horizontalBefore = horizontal->sizes();
      window->resize(1800, 1200);
      QTRY_VERIFY(view->height() > 1000);
      QTRY_VERIFY(proportional(view->sizes(), before));
      QTRY_VERIFY(proportional(horizontal->sizes(), horizontalBefore));
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void perspectivesKeepFilesGraphAndChangesVisible() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    Test::refresh(view, true);
    auto files = view->findChild<QWidget *>("FilesAndCommitPanel");
    auto changes = view->findChild<QWidget *>("ChangesPanel");
    auto sideBySide = view->findChild<SideBySideDiff *>();
    QVERIFY(files);
    QVERIFY(changes);
    QVERIFY(sideBySide);
    auto metadata = view->findChild<QWidget *>("HistoricalCommitDetails");
    QVERIFY(metadata);
    auto tree = view->findChild<TreeView *>("Unstaged");
    QVERIFY(tree);
    auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
                                        "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    QTRY_VERIFY(sideBySide->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("return 2"));
    QVERIFY(sideBySide->findChild<QPlainTextEdit *>("DiffOld")->toPlainText().contains("return 1"));
    view->findChild<QAction *>("comparison.2")->trigger();
    QTRY_VERIFY(sideBySide->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("return 1"));
    QVERIFY(sideBySide->findChild<QPlainTextEdit *>("DiffOld")->toPlainText().contains("return 0"));
    view->findChild<QAction *>("comparison.1")->trigger();
    QVERIFY(view->navigationWidget()->isVisible());
    QCOMPARE(RepoView::parentView(view->navigationWidget()), view);
    QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QDir().mkpath(shots);
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      if (layout == RepoView::HistoryLayout) {
        view->selectCommit(repo->head().target().parents().last(), "sample.cpp");
        QTRY_VERIFY_WITH_TIMEOUT(sideBySide->findChild<QPlainTextEdit *>("DiffNew")
                                    ->toPlainText().contains("Workspace"), 15000);
      }
      QCoreApplication::processEvents();
      QVERIFY(files->isVisible());
      QVERIFY(changes->isVisible());
      QVERIFY(changes->height() > 100);
      QVERIFY(files->height() > 100);
      QCOMPARE(view->workspaceLayout(), layout);
      QCOMPARE(metadata->isVisible(), layout == RepoView::HistoryLayout);
      auto filter = view->findChild<QLineEdit *>("FileFilter");
      auto title = view->findChild<QLabel *>("FileListTitle");
      QVERIFY(filter && title);
      QCOMPARE(filter->parentWidget(), title->parentWidget());
      QVERIFY(filter->geometry().intersects(QRect(0, title->y(),
          filter->parentWidget()->width(), title->height())));
      if (!shots.isEmpty()) {
        QString name = layout == RepoView::WorkingTreeLayout ? "main.png" : "history.png";
        QVERIFY(window->grab().save(QDir(shots).filePath(name)));
      }
    }
    // A perspective change alone must hide/show the same historical details,
    // including the loading path, without requiring another commit selection.
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QVERIFY(metadata->isHidden());
    view->findChild<DetailView *>()->setLoading();
    QVERIFY(metadata->isHidden());
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QVERIFY(!metadata->isHidden());
    auto flow = new GitFlowDialog(view);
    auto preset = flow->findChild<QComboBox *>("FlowPreset");
    QCOMPARE(preset->count(), 2);
    preset->setCurrentIndex(1);
    QVERIFY(!flow->findChild<QLineEdit *>("FlowDevelopBranch")->isEnabled());
    QVERIFY(flow->findChild<QLineEdit *>("FlowFeaturePrefix")->isEnabled());
    flow->show();
    QCoreApplication::processEvents();
    if (!shots.isEmpty()) QVERIFY(flow->grab().save(QDir(shots).filePath("git-flow.png")));
    flow->close();
    // The offscreen platform leaves no active window after a modal dialog
    // closes. Restore the parent activation before invoking a user command.
    window->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(window));
    // The composer uses Index independently of the visible historical graph.
    const auto selectedBeforeCommit = view->commits();
    QVERIFY(!selectedBeforeCommit.isEmpty());
    window->findChild<QAction *>("command.focusCommit")->trigger();
    QCOMPARE(view->commits().size(), selectedBeforeCommit.size());
    for (int i = 0; i < selectedBeforeCommit.size(); ++i)
      QCOMPARE(view->commits()[i].id(), selectedBeforeCommit[i].id());
    auto composer = view->findChild<QTextEdit *>("MessageEditor");
    QTRY_VERIFY(composer->isVisible());
    QTRY_VERIFY2(composer->hasFocus(), qPrintable(QString("focus=%1/%2, active=%3")
        .arg(QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "none")
        .arg(QApplication::focusWidget() ? QApplication::focusWidget()->objectName() : "none")
        .arg(QApplication::activeWindow() ? QApplication::activeWindow()->metaObject()->className() : "none")));
    view->findChild<QDialog *>("WorkspaceCommitDialog")->reject();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void branchesFollowActiveRepository() {
    Test::ScratchRepository first;
    Test::ScratchRepository second;
    QPointer<MainWindow> window = new MainWindow(first);
    auto a = window->currentView();
    auto b = window->addTab(second);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCOMPARE(RepoView::parentView(a->navigationWidget()), a);
    QCOMPARE(RepoView::parentView(b->navigationWidget()), b);
    QVERIFY(b->navigationWidget()->isVisible());
    QVERIFY(!a->navigationWidget()->isVisible());
    window->addTab(first);
    QVERIFY(a->navigationWidget()->isVisible());
    QVERIFY(!b->navigationWidget()->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void branchFoldersFilterAndCheckoutRealReferences() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto path = repo->workdir().path();
    auto git = [&path](const QStringList &args) {
      if (QProcess::execute("git", QStringList{"-C", path} + args)) qFatal("Fixture Git failed");
    };
    git({"branch", "work/ui/sidebar"});
    git({"branch", "bugfix/parser"});
    git({"branch", "stash"});
    git({"tag", "main"});
    git({"config", "gitflow.branch.feature.prefix", "work/"});
    git({"stash", "push", "-u", "-m", "Navigation fixture"});
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    auto tree = view->navigationWidget()->findChild<ReferenceView *>();
    QVERIFY(tree);
    auto references = qobject_cast<ReferenceWidget *>(tree->parentWidget());
    QVERIFY(references);
    auto expander = references->findChild<ExpandButton *>();
    QVERIFY(expander && expander->isHidden() && !expander->isEnabled());
    auto label = references->findChild<QLabel *>();
    QVERIFY(label);
    QTest::mouseClick(label, Qt::LeftButton);
    QVERIFY(tree->isVisible());
    QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
    auto locate = [tree](const QString &name) {
      return tree->model()->match(tree->model()->index(0, 0), ReferenceView::QualifiedNameRole,
          name, 1, Qt::MatchFixedString | Qt::MatchRecursive).value(0);
    };
    auto leaf = locate("refs/heads/work/ui/sidebar");
    QVERIFY(leaf.isValid());
    QCOMPARE(leaf.data().toString(), QString("sidebar"));
    QCOMPARE(leaf.parent().data().toString(), QString("ui"));
    QCOMPARE(leaf.parent().parent().data().toString(), QString("work"));
    QVERIFY(!leaf.parent().data(Qt::UserRole).isValid());
    QVERIFY(!(leaf.parent().flags() & Qt::ItemIsSelectable));
    QVERIFY(!leaf.parent().parent().data(Qt::DecorationRole).value<QIcon>().isNull());
    QVERIFY(!leaf.data(Qt::DecorationRole).value<QIcon>().isNull());
    auto stash = locate("refs/stash");
    QVERIFY(stash.isValid());
    QVERIFY(stash.parent() != locate("refs/heads/stash").parent());
    QVERIFY(!stash.parent().data(Qt::UserRole).isValid());
    auto field = tree->findChild<QLineEdit *>();
    QVERIFY(field);
    field->setText("sidebar");
    leaf = locate("refs/heads/work/ui/sidebar");
    QVERIFY(leaf.isValid());
    QVERIFY(!locate("refs/heads/main").isValid());
    field->clear();
    leaf = locate("refs/heads/work/ui/sidebar");
    tree->scrollTo(leaf);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(leaf).center());
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(leaf).center());
    QTRY_COMPARE(repo->head().name(), QString("work/ui/sidebar"));
    QTRY_VERIFY(!view->isLoading());
    QVERIFY(tree->isVisible());
    QVERIFY(!tree->rootIndex().isValid());
    QVERIFY(repo->stashRef().isValid());
    ReferenceView popup(repo, ReferenceView::AllRefs, true);
    const auto flat = popup.model()->match(popup.model()->index(0, 0), Qt::DisplayRole,
        "work/ui/sidebar", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!flat.isEmpty());
    QVERIFY(!flat.first().parent().parent().isValid());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void localMenuStagesOnlySelectionAndReusesFileActions() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto path = repo->workdir().path();
    QFile neighbour(QDir(path).filePath("neighbour.txt"));
    QVERIFY(neighbour.open(QIODevice::WriteOnly));
    neighbour.write("Keep this independent staged content\n");
    neighbour.close();
    QCOMPARE(QProcess::execute("git", {"-C", path, "add", "neighbour.txt"}), 0);
    auto show = [&path](const QString &revision) {
      QProcess process;
      process.start("git", {"-C", path, "show", revision});
      if (!process.waitForFinished() || process.exitCode()) qFatal("Fixture Git show failed");
      return process.readAllStandardOutput();
    };
    const auto original = show("HEAD:sample.cpp");
    const auto separate = show(":neighbour.txt");
    QFile source(QDir(path).filePath("sample.cpp"));
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto working = source.readAll();
    source.close();
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    Test::refresh(view, true);
    auto local = window->menuBar()->findChild<QMenu *>("LocalMenu");
    QVERIFY(local);
    QMenu *edit = nullptr;
    for (auto action : window->menuBar()->actions()) {
      QVERIFY(action->text() != "Tools");
      if (action->text() == "Edit") edit = action->menu();
    }
    QVERIFY(edit);
    auto preferences = edit->findChild<QAction *>("command.preferences");
    QVERIFY(preferences);
    QCOMPARE(preferences->menuRole(), QAction::PreferencesRole);
    QStringList menuNames;
    for (auto action : window->menuBar()->actions()) menuNames << action->text();
    QVERIFY(menuNames.indexOf("Remote") < menuNames.indexOf("Local"));
    QVERIFY(menuNames.indexOf("Local") < menuNames.indexOf("Branch"));
    auto select = [view](const QString &treeName, const QString &file) {
      auto tree = view->findChild<TreeView *>(treeName);
      if (!tree) return false;
      auto indexes = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
          file, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (indexes.isEmpty()) return false;
      tree->selectionModel()->setCurrentIndex(indexes.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      return true;
    };
    auto open = [local, window] {
      local->popup(window->mapToGlobal(QPoint(200, 100)));
      QCoreApplication::processEvents();
    };
    QVERIFY(select("Unstaged", "sample.cpp"));
    open();
    auto stage = local->findChild<QAction *>("file.stage");
    QVERIFY(stage && stage->isEnabled());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(local->grab().save(QDir(shots).filePath("local-menu.png")));
    stage->trigger();
    local->hide();
    Test::refresh(view, true);
    QCOMPARE(show(":sample.cpp"), working);
    QCOMPARE(show(":neighbour.txt"), separate);
    QVERIFY(select("Staged", "sample.cpp") || select("Unstaged", "sample.cpp"));
    open();
    auto unstage = local->findChild<QAction *>("file.unstage");
    QVERIFY(unstage && unstage->isEnabled());
    unstage->trigger();
    local->hide();
    Test::refresh(view, true);
    QCOMPARE(show(":sample.cpp"), original);
    QCOMPARE(show(":neighbour.txt"), separate);
    QVERIFY(select("Unstaged", "sample.cpp"));
    open();
    auto flag = local->findChild<QAction *>("file.assumeUnchanged");
    QVERIFY(flag && flag->isEnabled());
    auto editor = local->findChild<QAction *>("file.indexEditor");
    QVERIFY(editor && editor->isEnabled());
    auto discard = local->findChild<QAction *>("file.discard");
    QVERIFY(discard && discard->isEnabled());
    discard->trigger();
    local->hide();
    auto confirmation = view->findChild<QMessageBox *>();
    QVERIFY(confirmation);
    QTest::mouseClick(confirmation->button(QMessageBox::Cancel), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(source.open(QIODevice::ReadOnly));
    QCOMPARE(source.readAll(), working);
    source.close();
    QFile untracked(QDir(path).filePath("untracked.txt"));
    QVERIFY(untracked.open(QIODevice::WriteOnly));
    untracked.write("Leave this file unchanged\n");
    untracked.close();
    Test::refresh(view, true);
    QVERIFY(select("Unstaged", "untracked.txt"));
    open();
    auto ignore = local->findChild<QAction *>("IgnoreAction");
    QVERIFY(ignore && ignore->isEnabled());
    ignore->trigger();
    local->hide();
    auto dialog = local->findChild<IgnoreDialog *>();
    QVERIFY(dialog);
    dialog->reject();
    QCOMPARE(show(":neighbour.txt"), separate);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void stashNavigationPreviewsAndAppliesOlderEntries() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto path = repo->workdir().path();
    auto git = [&path](const QStringList &args) {
      if (QProcess::execute("git", QStringList{"-C", path} + args)) qFatal("Fixture Git failed");
    };
    auto content = [](int value) { return QByteArray("// navigation variant ")
        + QByteArray::number(value) + "\nint main() { return 0; }\n"; };
    auto write = [&path](const QByteArray &bytes) {
      QFile file(QDir(path).filePath("sample.cpp"));
      if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
    };
    git({"reset", "--hard", "HEAD"});
    for (int i = 0; i < 12; ++i) {
      write(content(i));
      QVERIFY(repo->stash(QString("Navigation stash %1").arg(i)).isValid());
    }
    const auto head = repo->head().target().id();
    const auto original = repo->stashes();
    const auto older = original.last();
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    auto tree = view->navigationWidget()->findChild<ReferenceView *>();
    QVERIFY(tree);
    QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
    auto locate = [tree](const git::Commit &stash) {
      return tree->model()->match(tree->model()->index(0, 0), ReferenceView::StashIdRole,
          stash.id().toString(), 1, Qt::MatchFixedString | Qt::MatchRecursive).value(0);
    };
    auto oldest = locate(older);
    QVERIFY(oldest.isValid());
    const auto section = oldest.parent();
    QCOMPARE(tree->model()->rowCount(section), 12);
    for (int i = 0; i < original.size(); ++i) {
      const auto index = tree->model()->index(i, 0, section);
      QCOMPARE(index.data(ReferenceView::StashIdRole).toString(), original[i].id().toString());
      QVERIFY(index.data().toString().startsWith(QString("stash@{%1}: ").arg(i)));
    }
    tree->scrollTo(oldest);
    QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(oldest).center());
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(oldest).center());
    QTRY_COMPARE(view->commits().value(0).id(), older.id());
    QCOMPARE(repo->head().target().id(), head);
    QVERIFY(repo->head().isLocalBranch());
    QVERIFY(view->diff().print().contains("+// navigation variant 0"));
    auto filter = tree->findChild<QLineEdit *>();
    filter->setText("NAVIGATION STASH 0");
    QVERIFY(locate(older).isValid());
    QVERIFY(!locate(original.first()).isValid());
    filter->clear();
    tree->setCurrentIndex(locate(older));
    QTRY_COMPARE(view->commits().value(0).id(), older.id());
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      Test::refresh(view, false);
      QTRY_COMPARE(tree->currentIndex().data(ReferenceView::StashIdRole).toString(), older.id().toString());
      QTRY_COMPARE(view->commits().value(0).id(), older.id());
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QCoreApplication::processEvents();
        QVERIFY(window->grab().save(QDir(shots).filePath(layout == RepoView::WorkingTreeLayout
            ? "stash-main.png" : "stash-history.png")));
      }
    }
    // An external save changes every stash@{n}; the menu must retain the selected object.
    write(content(99));
    git({"stash", "push", "-m", "External newest stash"});
    oldest = locate(older);
    tree->scrollTo(oldest);
    const auto pos = tree->visualRect(oldest).center();
    bool applied = false;
    QTimer::singleShot(0, tree, [tree, &applied] {
      if (auto menu = tree->findChild<QMenu *>("StashContextMenu")) {
        for (auto action : menu->actions())
          if (action->text() == "Apply Stash") { action->trigger(); applied = true; break; }
        menu->close();
      }
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
    QApplication::sendEvent(tree->viewport(), &event);
    QVERIFY(applied);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isRepositoryOperationRunning(), 30000);
    QFile file(QDir(path).filePath("sample.cpp"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), content(0));
    QCOMPARE(repo->stashes().size(), 13);
    QCOMPARE(repo->head().target().id(), head);
    file.close();
    git({"reset", "--hard", "HEAD"});
    QVERIFY(view->runStashAction(older, RepoView::PopStash));
    QTRY_VERIFY_WITH_TIMEOUT(!view->isRepositoryOperationRunning(), 30000);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), content(0));
    QCOMPARE(repo->stashes().size(), 12);
    for (const auto &stash : repo->stashes()) QVERIFY(stash.id() != older.id());
    QVERIFY(!view->runStashAction(older, RepoView::PopStash));
    QCOMPARE(repo->stashes().size(), 12);
    QCOMPARE(repo->head().target().id(), head);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void stashDropConfirmationRetainsObjectAcrossIndexChanges() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto path = repo->workdir().path();
    auto git = [&path](const QStringList &args) {
      if (QProcess::execute("git", QStringList{"-C", path} + args)) qFatal("Fixture Git failed");
    };
    auto save = [&path, &repo](const QString &message) {
      QFile file(QDir(path).filePath("sample.cpp"));
      if (!file.open(QIODevice::WriteOnly)) qFatal("Fixture write failed");
      file.write(message.toUtf8() + "\n");
      file.close();
      return repo->stash(message);
    };
    git({"reset", "--hard", "HEAD"});
    const auto older = save("Older selected stash");
    const auto newer = save("Keep this newer stash");
    QVERIFY(older.isValid() && newer.isValid());
    const auto head = repo->head().target().id();
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    view->promptToDropStash(older);
    auto prompt = view->findChild<QMessageBox *>("DropStashConfirmation");
    QVERIFY(prompt);
    QTest::mouseClick(prompt->button(QMessageBox::Cancel), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(repo->stashes().size(), 2);
    view->promptToDropStash(older);
    prompt = view->findChild<QMessageBox *>("DropStashConfirmation");
    QVERIFY(prompt);
    const auto external = save("External pushed while confirmation is open");
    QVERIFY(external.isValid());
    QTest::mouseClick(prompt->button(QMessageBox::Discard), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(repo->stashes().size(), 2);
    QCOMPARE(repo->stashes()[0].id(), external.id());
    QCOMPARE(repo->stashes()[1].id(), newer.id());
    // A stale confirmation must report a missing target and leave its neighbours intact.
    view->promptToDropStash(newer);
    prompt = view->findChild<QMessageBox *>("DropStashConfirmation");
    QVERIFY(prompt);
    git({"stash", "drop", "stash@{1}"});
    QTest::mouseClick(prompt->button(QMessageBox::Discard), Qt::LeftButton);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(repo->stashes().size(), 1);
    QCOMPARE(repo->stashes().first().id(), external.id());
    QCOMPARE(repo->head().target().id(), head);
    view->promptToDropStash(external);
    prompt = view->findChild<QMessageBox *>("DropStashConfirmation");
    QVERIFY(prompt);
    QTest::mouseClick(prompt->button(QMessageBox::Discard), Qt::LeftButton);
    QTRY_VERIFY(repo->stashes().isEmpty());
    QTRY_VERIFY(!view->reference().isStash());
    QCOMPARE(repo->head().target().id(), head);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void unifiedReferencesFilterAcrossLocalRemoteAndTags() {
    Test::ScratchRepository repo;
    prepare(repo);
    const auto path = repo->workdir().path();
    auto git = [&path](const QStringList &args) {
      if (QProcess::execute("git", QStringList{"-C", path} + args)) qFatal("Fixture Git failed");
    };
    git({"branch", "feature/shared/local"});
    git({"branch", "feature/unrelated"});
    git({"remote", "add", "origin", "https://example.invalid/fixture.git"});
    git({"remote", "add", "empty", "https://example.invalid/empty.git"});
    git({"update-ref", "refs/remotes/origin/shared/remote", "HEAD"});
    git({"update-ref", "refs/remotes/origin/other", "HEAD"});
    git({"tag", "releases/shared/tag"});
    git({"tag", "other"});
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->navigationWidget()->findChild<ReferenceView *>();
    QVERIFY(tree);
    QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
    for (auto tabs : tree->findChildren<QTabBar *>()) QVERIFY(!tabs->isVisible());
    auto model = tree->model();
    auto locate = [model](const QString &name) {
      return model->match(model->index(0, 0), ReferenceView::QualifiedNameRole,
                         name, 1, Qt::MatchFixedString | Qt::MatchRecursive).value(0);
    };
    auto section = [model](const QString &id) {
      return model->match(model->index(0, 0), Qt::EditRole, id, 1,
                         Qt::MatchFixedString | Qt::MatchRecursive).value(0);
    };
    QCOMPARE(model->rowCount(), 4); // Local, empty remote, origin, tags.
    QVERIFY(!tree->rootIndex().isValid());
    QVERIFY(section(":local").data().toString().startsWith("Local Branches ("));
    QCOMPARE(section(":remote/origin").data().toString(), QString("origin (2)"));
    QCOMPARE(section(":remote/empty").data().toString(), QString("empty (0)"));
    QCOMPARE(section(":remote/origin").data(Qt::ToolTipRole).toString(),
             QString("https://example.invalid/fixture.git"));
    QCOMPARE(section(":tags").data().toString(), QString("Tags (2)"));
    for (const auto &id : {QString(":local"), QString(":remote/origin"), QString(":tags")}) {
      QVERIFY(tree->isExpanded(section(id)));
      QVERIFY(!section(id).data(Qt::DecorationRole).value<QIcon>().isNull());
      QVERIFY(!(section(id).flags() & Qt::ItemIsSelectable));
    }
    const auto localFolder = locate("refs/heads/feature/shared/local").parent().parent();
    tree->collapse(localFolder);
    const auto localFolderId = localFolder.data(Qt::EditRole).toString();
    auto field = tree->findChild<QLineEdit *>();
    QVERIFY(field);
    field->setText("SHARED");
    QVERIFY(locate("refs/heads/feature/shared/local").isValid());
    QVERIFY(locate("refs/remotes/origin/shared/remote").isValid());
    QVERIFY(locate("refs/tags/releases/shared/tag").isValid());
    QVERIFY(!locate("refs/heads/feature/unrelated").isValid());
    QVERIFY(!locate("refs/remotes/origin/other").isValid());
    QVERIFY(!locate("refs/tags/other").isValid());
    QVERIFY(!section(":remote/empty").isValid());
    QVERIFY(tree->isExpanded(section(localFolderId)));
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      QTRY_VERIFY(tree->isVisible());
      QVERIFY(!tree->rootIndex().isValid());
      QVERIFY(locate("refs/tags/releases/shared/tag").isValid());
      QTest::qWait(20);
      QVERIFY(tree->isExpanded(section(localFolderId)));
      QVERIFY(!tree->visualRect(locate("refs/heads/feature/shared/local")).isEmpty());
    }
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QTest::qWait(50);
      QVERIFY(view->navigationWidget()->grab().save(QDir(shots).filePath("unified-references-filter.png")));
    }
    field->clear();
    QVERIFY(!tree->isExpanded(section(localFolderId)));
    tree->expand(section(localFolderId));
    git({"tag", "new-tag"});
    emit repo->notifier()->referenceAdded(repo->lookupRef("refs/tags/new-tag"));
    QTRY_COMPARE(section(":tags").data().toString(), QString("Tags (3)"));
    QVERIFY(!tree->rootIndex().isValid());
    QVERIFY(locate("refs/heads/main").isValid());
    QVERIFY(locate("refs/remotes/origin/shared/remote").isValid());
    QVERIFY(locate("refs/tags/new-tag").isValid());
    if (!shots.isEmpty()) {
      QTest::qWait(50);
      QVERIFY(view->navigationWidget()->grab().save(QDir(shots).filePath("unified-references.png")));
    }
    ReferenceView popup(repo, ReferenceView::AllRefs, true);
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QVERIFY(popup.findChild<QTabBar *>()->isVisible());
    QVERIFY(popup.firstBranch().isValid());
    QVERIFY(popup.firstRemote().isValid());
    QVERIFY(popup.firstTag().isValid());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void openingRepositoryKeepsNavigationInBothPerspectives() {
    const auto previous = Settings::instance()->value(Setting::Id::AutoHideRepoSiderbar);
    struct Restore {
      QVariant value;
      ~Restore() { Settings::instance()->setValue(Setting::Id::AutoHideRepoSiderbar, value); }
    } restore{previous};
    // Older versions defaulted this option to true. It must no longer hide
    // the shared repository AND branch navigation when a repository opens.
    Settings::instance()->setValue(Setting::Id::AutoHideRepoSiderbar, true);
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto repositories = window->findChild<QTreeView *>("RepositoriesTree");
    auto outer = qobject_cast<QSplitter *>(window->centralWidget());
    for (auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      window->resetPerspective();
      const auto open = repositories->model()->index(0, 0);
      repositories->expand(open);
      const auto item = repositories->model()->index(0, 0, open);
      QVERIFY(item.isValid());
      repositories->scrollTo(item);
      QTest::mouseClick(repositories->viewport(), Qt::LeftButton, Qt::NoModifier,
                        repositories->visualRect(item).center());
      QTest::mouseDClick(repositories->viewport(), Qt::LeftButton, Qt::NoModifier,
                         repositories->visualRect(item).center());
      QCoreApplication::processEvents();
      QVERIFY2(window->isSideBarVisible() && outer->sizes().first() > 0,
               "Opening a repository hid both repository and branch navigation");
      QVERIFY(repositories->isVisible());
      QVERIFY(view->navigationWidget()->isVisible());
    }
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void navigationRecoversLegacyCollapseAndPersistsExplicitChoices() {
    struct Restore {
      QVariantMap values;
      ~Restore() {
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
          if (it.value().isValid()) QSettings().setValue(it.key(), it.value());
          else QSettings().remove(it.key());
        }
      }
    } restore;
    for (const auto &key : {"workspace/layout", "sidebar",
         "workspace/0/outerSplitter", "workspace/0/navigationVisible",
         "workspace/1/outerSplitter", "workspace/1/navigationVisible"})
      restore.values.insert(key, QSettings().value(key));
    Test::ScratchRepository repo;
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto outer = qobject_cast<QSplitter *>(window->centralWidget());
    outer->setSizes({0, 1600});
    const auto collapsed = outer->saveState();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for (int layout : {0, 1}) {
      auto key = QString("workspace/%1/").arg(layout);
      QSettings().setValue(key + "outerSplitter", collapsed);
      QSettings().remove(key + "navigationVisible");
    }
    QSettings().setValue("sidebar", false);
    window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    outer = qobject_cast<QSplitter *>(window->centralWidget());
    auto navigation = window->findChild<QSplitter *>("RepositoryNavigation");
    auto toggle = window->findChild<QAction *>("command.toggleNavigation");
    QVERIFY(toggle);
    for (const auto &command : {"command.history", "command.main"}) {
      window->findChild<QAction *>(command)->trigger();
      QTRY_VERIFY(outer->sizes().first() >= 190);
      QVERIFY(window->isSideBarVisible());
      QVERIFY(toggle->isChecked());
      QVERIFY(navigation->isVisible());
      QVERIFY(view->navigationWidget()->isVisible());
    }
    // Deliberate hiding remains available and belongs to its perspective.
    toggle->trigger();
    QVERIFY(!window->isSideBarVisible());
    QCOMPARE(outer->sizes().first(), 0);
    window->findChild<QAction *>("command.history")->trigger();
    QVERIFY(window->isSideBarVisible());
    QVERIFY(toggle->isChecked());
    window->findChild<QAction *>("command.main")->trigger();
    QVERIFY(!window->isSideBarVisible());
    QVERIFY(!toggle->isChecked());
    // The existing keyboard focus command is also a recovery route.
    window->findChild<QAction *>("command.focusRepositories")->trigger();
    QVERIFY(window->isSideBarVisible());
    QVERIFY(toggle->isChecked());
    view->focusPanel(RepoView::ChangesPanel);
    window->setPanelMaximized(true);
    QVERIFY(!navigation->isVisible());
    window->findChild<QAction *>("command.history")->trigger();
    QVERIFY(!window->isPanelMaximized());
    QVERIFY(navigation->isVisible());
    QVERIFY(window->isSideBarVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QVERIFY(window->isSideBarVisible());
    QVERIFY(window->currentView()->navigationWidget()->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void commitDialogUsesNativeStagedContentAndRetainsDraft() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    QPointer<QTextEdit> message = view->findChild<QTextEdit *>("MessageEditor");
    QVERIFY(message && !message->isVisible());
    const auto headBefore = repo->head().target().id();
    auto repositories = window->findChild<QTreeView *>("RepositoriesTree");
    QVERIFY(repositories && repositories->isVisible());
    QVERIFY(!window->findChild<TabWidget *>()->tabBar()->isVisible());
    for (auto tree : view->findChild<DoubleTreeWidget *>()->findChildren<TreeView *>()) tree->clearSelection();
    view->commit();
    QPointer<QDialog> dialog = view->findChild<QDialog *>("WorkspaceCommitDialog");
    QTRY_VERIFY(dialog && dialog->isVisible());
    QTRY_VERIFY(!view->isLoading());
    QCOMPARE(message->window(), dialog.data());
    auto files = dialog->findChild<TreeView *>("CommitFiles");
    QVERIFY(files && files->model()->rowCount() > 0);
    message->setPlainText("Commit staged content from dialog");
    auto cancel = dialog->findChild<QPushButton *>("CancelCommit");
    QVERIFY(cancel);
    cancel->click();
    QVERIFY(!dialog->isVisible());
    QCOMPARE(repo->head().target().id(), headBefore);
    QCOMPARE(repo->index().isStaged("sample.cpp"), git::Index::PartiallyStaged);
    for (auto tree : view->findChild<DoubleTreeWidget *>()->findChildren<TreeView *>()) tree->clearSelection();
    view->commit();
    QTRY_VERIFY(dialog && dialog->isVisible());
    QVERIFY(message);
    QCOMPARE(message->toPlainText(), QString("Commit staged content from dialog"));
    QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("commit-dialog.png")));
    auto submit = dialog->findChild<QPushButton *>("SubmitCommit");
    QVERIFY(submit && submit->isEnabled());
    submit->click();
    QTRY_VERIFY(!dialog->isVisible());
    QTRY_VERIFY(repo->head().target().id() != headBefore);
    QCOMPARE(repo->head().target().message().trimmed(), QString("Commit staged content from dialog"));
    QProcess process;
    process.start("git", {"-C", repo->workdir().path(), "show", "HEAD:sample.cpp"});
    QVERIFY(process.waitForFinished());
    const auto committed = process.readAllStandardOutput();
    QVERIFY(committed.contains("return 1"));
    QVERIFY(!committed.contains("return 2"));
    QFile working(repo->workdir().filePath("sample.cpp"));
    QVERIFY(working.open(QIODevice::ReadOnly));
    QVERIFY(working.readAll().contains("return 2"));
    QCoreApplication::processEvents();
    QVERIFY(!dialog->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void fileFiltersKeepPresentationSeparateFromStaging() {
    const QStringList keys{"recursive", "showUnchanged", "showUnversioned", "showIgnored", "showAssumed", "showSkipped"};
    struct Restore {
      QVariantMap values;
      ~Restore() {
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
          if (it.value().isValid()) QSettings().setValue(it.key(), it.value());
          else QSettings().remove(it.key());
        }
      }
    } restore;
    for (const auto &key : keys) {
      restore.values.insert("files/" + key, QSettings().value("files/" + key));
      QSettings().remove("files/" + key);
    }
    Test::ScratchRepository repo;
    prepare(repo);
    const auto dir = repo->workdir().path();
    auto git = [&dir](const QStringList &args) {
      QProcess process;
      process.start("git", QStringList{"-C", dir} + args);
      if (!process.waitForFinished(10000) || process.exitCode() != 0) qFatal("Fixture git command failed");
      return process.readAllStandardOutput();
    };
    auto write = [&dir](const QString &name, const QByteArray &data) {
      const auto path = QDir(dir).filePath(name);
      QDir().mkpath(QFileInfo(path).path());
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) qFatal("Fixture write failed");
    };
    write(".gitignore", "ignored/\n");
    for (const auto &name : {"clean.txt", "nested/clean.txt", "assumed.txt", "skipped.txt"}) write(name, "original\n");
    git({"add", ".gitignore", "clean.txt", "nested/clean.txt", "assumed.txt", "skipped.txt"});
    git({"commit", "-m", "Inventory files"});
    write("ignored/a.txt", "ignored contents\n");
    write("untracked.txt", "new file\n");
    using Files = git::WorkingTreeFiles;
    QVERIFY(Files::setFlag(dir, {"assumed.txt"}, Files::AssumeUnchanged, true).isEmpty());
    QVERIFY(Files::setFlag(dir, {"skipped.txt"}, Files::SkipWorktree, true).isEmpty());
    write("assumed.txt", "assumed edit\n");
    QVERIFY(QFile::remove(QDir(dir).filePath("skipped.txt")));
    const auto stagedBefore = git({"ls-files", "--stage", "-z"});
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto widget = view->findChild<DoubleTreeWidget *>();
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto filterTools = widget->findChild<QToolBar *>("FileFilterTools");
    QVERIFY(filterTools); QCOMPARE(filterTools->actions().size(), 6);
    for (auto action : filterTools->actions()) {
      QVERIFY(action->isCheckable()); QVERIFY(!action->icon().isNull());
      QVERIFY(!action->toolTip().isEmpty());
    }
    auto locate = [tree](const QString &name) {
      return tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, name,
                                  1, Qt::MatchFixedString | Qt::MatchRecursive).value(0);
    };
    auto trigger = [filterTools](const QString &key) {
      for (auto action : filterTools->actions()) {
        if (action->objectName() != "files." + key) continue;
        auto button = qobject_cast<QToolButton *>(filterTools->widgetForAction(action));
        if (!button || !button->isVisible()) qFatal("Missing visible file filter button");
        QTest::mouseClick(button, Qt::LeftButton);
        return;
      }
      qFatal("Missing file filter action");
    };
    QVERIFY(!locate("clean.txt").isValid());
    QVERIFY(locate("untracked.txt").isValid());
    trigger("showUnchanged");
    QTRY_VERIFY(locate("clean.txt").isValid());
    QVERIFY(!locate("clean.txt").data(Qt::CheckStateRole).isValid());
    QVERIFY(!locate("assumed.txt").isValid());
    QVERIFY(!locate("skipped.txt").isValid());
    trigger("showIgnored");
    QTRY_VERIFY(locate("ignored/a.txt").isValid());
    auto ignored = locate("ignored/a.txt");
    QVERIFY(!ignored.data(Qt::CheckStateRole).isValid());
    QVERIFY(!tree->model()->setData(ignored, Qt::Checked, Qt::CheckStateRole));
    tree->setCurrentIndex(ignored);
    widget->stageSelection(true);
    QCOMPARE(git({"ls-files", "--stage", "-z"}), stagedBefore);
    trigger("showAssumed");
    trigger("showSkipped");
    QTRY_VERIFY(locate("assumed.txt").isValid());
    QTRY_VERIFY(locate("skipped.txt").isValid());
    trigger("showUnversioned");
    QTRY_VERIFY(!locate("untracked.txt").isValid());
    QVERIFY(view->diff().indexOf("untracked.txt") >= 0);
    QCOMPARE(git({"ls-files", "--stage", "-z"}), stagedBefore);
    trigger("recursive");
    QTRY_VERIFY(!locate("nested/clean.txt").isValid());
    QVERIFY(locate("clean.txt").isValid());
    trigger("recursive");
    QTRY_VERIFY(locate("nested/clean.txt").isValid());
    QTRY_VERIFY(widget->findChild<QLabel *>("FileInventoryNotice")->isHidden());
    for (auto perspective : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(perspective);
      window->resetPerspective();
      QTest::qWait(50);
      QVERIFY(!view->findChild<QTextEdit *>("MessageEditor")->isVisible());
      QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) QVERIFY(window->grab().save(QDir(shots).filePath(perspective == RepoView::WorkingTreeLayout ?
                                                       "file-filters-main.png" : "file-filters-history.png")));
    }
    FileContextMenu menu(view, {"assumed.txt"});
    auto assumed = menu.findChild<QAction *>("file.assumeUnchanged");
    QVERIFY(assumed && assumed->isEnabled() && assumed->isChecked());
    assumed->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(view->diff().indexOf("assumed.txt") >= 0, 15000);
    QVERIFY(!repo->index().assumeUnchanged("assumed.txt"));
    QCOMPARE(git({"ls-files", "--stage", "-z"}), stagedBefore);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void iconsFollowPaletteAndScale() {
    const auto saved = QApplication::palette();
    struct RestorePalette {
      QPalette palette;
      ~RestorePalette() { QApplication::setPalette(palette); }
    } restore{saved};
    auto icon = Icons::get("git-branch");
    QVERIFY(!icon.isNull());
    for (const QColor foreground : {QColor(30, 30, 30), QColor(225, 225, 225)}) {
      auto palette = saved;
      palette.setColor(QPalette::Active, QPalette::WindowText, foreground);
      palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(110, 110, 110));
      palette.setColor(QPalette::Active, QPalette::HighlightedText, QColor(250, 250, 250));
      QApplication::setPalette(palette);
      const QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        const auto names = QDir(":/lucide").entryList({"*.svg"}, QDir::Files);
        QImage sheet(980, ((names.size() + 6) / 7) * 80, QImage::Format_ARGB32);
        sheet.fill(foreground.lightness() < 128 ? QColor(250, 250, 250) : QColor(30, 30, 30));
        QPainter painter(&sheet);
        painter.setPen(foreground);
        for (int i = 0; i < names.size(); ++i) {
          const QString name = names.at(i).chopped(4);
          const int x = (i % 7) * 140, y = (i / 7) * 80;
          auto sample = Icons::get(name);
          sample.paint(&painter, QRect(x + 10, y + 12, 24, 24));
          sample.paint(&painter, QRect(x + 44, y, 48, 48));
          sample.paint(&painter, QRect(x + 102, y + 12, 24, 24), Qt::AlignCenter, QIcon::Disabled);
          painter.drawText(QRect(x, y + 50, 140, 28), Qt::AlignCenter, name);
        }
        painter.end();
        QDir().mkpath(shots);
        QVERIFY(sheet.save(QDir(shots).filePath(foreground.lightness() < 128 ?
                                                "icons-light.png" : "icons-dark.png")));
      }
      for (auto mode : {QIcon::Normal, QIcon::Active, QIcon::Disabled, QIcon::Selected}) {
        QColor expected = mode == QIcon::Disabled ? QColor(110, 110, 110) :
                          mode == QIcon::Selected ? QColor(250, 250, 250) : foreground;
        for (qreal scale : {1.0, 1.5, 2.0}) {
          auto pixmap = icon.pixmap(QSize(24, 24), scale, mode);
          QCOMPARE(pixmap.size(), QSize(24 * scale, 24 * scale));
          QCOMPARE(pixmap.devicePixelRatio(), scale);
          auto image = pixmap.toImage().convertToFormat(QImage::Format_ARGB32);
          int visiblePixels = 0;
          for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
              auto pixel = image.pixelColor(x, y);
              if (pixel.alpha() < 240) continue;
              ++visiblePixels;
              QVERIFY(qAbs(pixel.red() - expected.red()) <= 1);
              QVERIFY(qAbs(pixel.green() - expected.green()) <= 1);
              QVERIFY(qAbs(pixel.blue() - expected.blue()) <= 1);
            }
          }
          QVERIFY(visiblePixels > 20);
        }
      }
    }
  }
  void toolbarPersistsAndStagesSelectedFile() {
    Test::ScratchRepository repo;
    prepare(repo);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
                                        "sample.cpp", 1, Qt::MatchFixedString | Qt::MatchRecursive);
    QVERIFY(!matches.isEmpty());
    tree->setCurrentIndex(matches.first());
    auto toolbar = window->toolBar();
    for (auto action : toolbar->actions()) {
      if (action->property("toolbarCommandId").isValid())
        QVERIFY2(!action->icon().isNull(), qPrintable(action->objectName()));
    }
    QStringList selected{"commit", "spacer", "stage", "separator", "gitFlow"};
    toolbar->applyCommands(selected, false);
    QCOMPARE(toolbar->commandIds(), selected);
    QCoreApplication::processEvents();
    auto space = toolbar->findChild<QWidget *>("ToolbarFlexibleSpacer");
    QVERIFY(space && space->isVisible());
    const int oldSpaceWidth = space->width();
    window->resize(window->width() + 200, window->height());
    QTRY_VERIFY(space->width() >= oldSpaceWidth + 180);
    QAction *stage = nullptr;
    for (auto action : toolbar->actions()) {
      if (action->property("toolbarCommandId").toString() == "stage") stage = action;
    }
    QVERIFY(stage && stage->isEnabled());
    stage->trigger();
    repo->index().read();
    QCOMPARE(repo->index().isStaged("sample.cpp"), git::Index::Staged);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repo);
    QCOMPARE(window->toolBar()->commandIds(), selected);
    QCOMPARE(window->toolBar()->toolButtonStyle(), Qt::ToolButtonIconOnly);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void untrackedAndBinarySelectionUseAppropriateView() {
    Test::ScratchRepository repo;
    prepare(repo);
    QFile newFile(repo->workdir().filePath("new.txt"));
    QVERIFY(newFile.open(QIODevice::WriteOnly));
    newFile.write("Untracked contents\n");
    newFile.close();
    QImage image(16, 16, QImage::Format_RGB32);
    image.fill(Qt::red);
    QVERIFY(image.save(repo->workdir().filePath("picture.png")));
    QSettings().setValue("workspace/diffMode", 2);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    auto side = view->findChild<SideBySideDiff *>();
    auto select = [tree](const QString &name) {
      auto matches = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole,
                                          name, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      QVERIFY(!matches.isEmpty());
      tree->setCurrentIndex(matches.first());
    };
    select("new.txt");
    QTRY_VERIFY(side->isVisible());
    QTRY_VERIFY(side->findChild<QPlainTextEdit *>("DiffNew")->toPlainText().contains("Untracked contents"));
    select("picture.png");
    auto unified = view->findChild<DiffView *>();
    QTRY_VERIFY(unified->isVisible());
    QVERIFY(!view->findChild<QAction *>("IgnoreWhitespace")->isEnabled());
    QCOMPARE(QSettings().value("workspace/diffMode").toInt(), 2);
    select("sample.cpp");
    QTRY_VERIFY(side->isVisible());
    QVERIFY(view->findChild<QAction *>("IgnoreWhitespace")->isEnabled());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void conflictResolutionIsAccessibleFromSideBySideDefault() {
    Test::ScratchRepository repo;
    prepare(repo);
    QString path = repo->workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "commit", "-am", "Ours"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", path, "checkout", "feature/workspace"}), 0);
    QFile file(repo->workdir().filePath("sample.cpp"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("// Workspace\nint main() {\n  return 3;\n}\n");
    file.close();
    QCOMPARE(QProcess::execute("git", {"-C", path, "commit", "-am", "Theirs"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", path, "merge", "main"}), 1);
    QSettings().setValue("workspace/diffMode", 2);
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    auto tree = view->findChild<TreeView *>("Unstaged");
    tree->setCurrentIndex(tree->model()->index(0, 0));
    auto unified = view->findChild<DiffView *>();
    QTRY_VERIFY(unified->isVisible());
    auto solverVisible = [unified] {
      auto button = unified->findChild<QToolButton *>("ConflictTheirs");
      return button && button->isVisible();
    };
    QTRY_VERIFY(solverVisible());
    QCOMPARE(QSettings().value("workspace/diffMode").toInt(), 2);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void flowRecoveryUsesJournalWhileDetached() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    Test::ScratchRepository repo;
    prepare(repo);
    QString path = repo->workdir().path();
    auto command = [&path](const QStringList &args) {
      QStringList all{"-C", path};
      all << args;
      return QProcess::execute("git", all);
    };
    QCOMPARE(command({"commit", "-am", "Clean fixture"}), 0);
    git::GitFlow flow(path);
    git::GitFlow::Configuration naming;
    naming.featurePrefix = "topics/";
    QVERIFY(runFlow(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    QVERIFY(runFlow(flow, git::GitFlow::operationArguments("feature", "start", "ui/recovery", {})));
    QFile file(repo->workdir().filePath("sample.cpp"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("topic\n"); file.close();
    QCOMPARE(command({"commit", "-am", "Topic"}), 0);
    QCOMPARE(command({"checkout", "develop"}), 0);
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("parent\n"); file.close();
    QCOMPARE(command({"commit", "-am", "Parent"}), 0);
    QCOMPARE(command({"checkout", "topics/ui/recovery"}), 0);
    git::GitFlow::Options options;
    options.rebase = true;
    QVERIFY(!runFlow(flow, git::GitFlow::operationArguments("feature", "update", "ui/recovery", options)));
    QVERIFY(flow.currentBranch().isEmpty());
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view);
    dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    QVERIFY(dialog->findChild<QWidget *>("FlowRecovery")->isVisible());
    auto recoveryBar = view->findChild<QWidget *>("WorkspaceRecovery");
    auto workspaceContinue = view->findChild<QPushButton *>("WorkspaceContinue");
    auto workspaceAbort = view->findChild<QPushButton *>("WorkspaceAbort");
    QVERIFY(recoveryBar && workspaceContinue && workspaceAbort);
    QVERIFY(recoveryBar->isVisible()); QVERIFY(!workspaceContinue->isEnabled()); QVERIFY(workspaceAbort->isEnabled());
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QVERIFY(recoveryBar->isVisible());
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QVERIFY(!dialog->findChild<QWidget *>("FlowControls")->isVisible());
    QVERIFY(dialog->findChild<QLabel *>("FlowRecoveryStatus")->text().contains("topics/ui/recovery"));
    QVERIFY(dialog->findChild<QLabel *>("FlowRecoveryStatus")->text().contains("develop → topics/ui/recovery"));
    QVERIFY(!view->repo().head().isLocalBranch());
    QVERIFY(dialog->findChild<QLabel *>("FlowRecoveryStatus")->text().contains("rebase"));
    dialog->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = new GitFlowDialog(view);
    dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto button = dialog->findChild<QPushButton *>("ContinueGitFlow");
    QVERIFY(!button->isEnabled());
    QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("git-flow-recovery.png")));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("resolved\n"); file.close();
    QCOMPARE(command({"add", "sample.cpp"}), 0);
    view->refresh();
    QTRY_VERIFY(button->isEnabled());
    QTRY_VERIFY(workspaceContinue->isEnabled());
    auto engine = dialog->findChild<git::GitFlow *>();
    QVERIFY(engine);
    QSignalSpy finished(engine, &git::GitFlow::finished);
    QTest::mouseClick(button, Qt::LeftButton);
    QVERIFY(finished.wait(30000));
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(flow.currentBranch(), "topics/ui/recovery");
    QVERIFY(!flow.recovery().active);
    QTRY_VERIFY(dialog.isNull());
    QTRY_VERIFY(!recoveryBar->isVisible());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void flowSupportStartsFromSelectedTag() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    Test::ScratchRepository repo;
    prepare(repo);
    QString path = repo->workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "commit", "-am", "Clean fixture"}), 0);
    QCOMPARE(QProcess::execute("git", {"-C", path, "tag", "old-release", "HEAD~2"}), 0);
    git::GitFlow flow(path);
    git::GitFlow::Configuration naming;
    naming.supportPrefix = "maintenance/";
    QVERIFY(runFlow(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view);
    dialog->selectOperation("support", "start");
    dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto operations = dialog->findChild<QComboBox *>("FlowOperation");
    auto model = qobject_cast<QStandardItemModel *>(operations->model());
    QVERIFY(model && !model->item(operations->findData("finish"))->isEnabled());
    dialog->findChild<QLineEdit *>("FlowStartName")->setText("1.x");
    auto start = dialog->findChild<QComboBox *>("FlowStartPoint");
    int tag = start->findData("refs/tags/old-release");
    QVERIFY(tag >= 0);
    start->setCurrentIndex(tag);
    auto engine = dialog->findChild<git::GitFlow *>();
    QSignalSpy finished(engine, &git::GitFlow::finished);
    QTest::mouseClick(dialog->findChild<QPushButton *>("RunGitFlow"), Qt::LeftButton);
    QVERIFY(finished.wait(30000));
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(flow.currentBranch(), "maintenance/1.x");
    auto expected = repo->lookupRef("refs/tags/old-release").target().id();
    QCOMPARE(repo->head().target().id(), expected);
    QTRY_VERIFY(dialog.isNull());
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void flowDialogSelectsCurrentTopicBranch() {
    if (git::GitFlow::version().isEmpty()) QSKIP("Run scripts/setup-git-flow.sh first");
    Test::ScratchRepository repo;
    prepare(repo);
    QString path = repo->workdir().path();
    QCOMPARE(QProcess::execute("git", {"-C", path, "commit", "-am", "Clean fixture"}), 0);
    git::GitFlow flow(path);
    git::GitFlow::Configuration naming;
    naming.featurePrefix = "personal_";
    QVERIFY(runFlow(flow, git::GitFlow::initializeArguments(false, "main", "develop", naming)));
    QCOMPARE(QProcess::execute("git", {"-C", path, "branch", "personal_aaa", "develop"}), 0);
    QVERIFY(runFlow(flow, git::GitFlow::operationArguments("feature", "start", "z-current", {})));
    QCOMPARE(flow.currentName("feature"), "z-current");
    QPointer<MainWindow> window = new MainWindow(repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, false);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view);
    dialog->selectOperation("feature", "finish");
    dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto name = dialog->findChild<QComboBox *>("FlowBranchName");
    QCOMPARE(name->currentText(), "z-current");
    QString shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("git-flow-operations.png")));
    name->setCurrentText("aaa");
    auto operations = dialog->findChild<QComboBox *>("FlowOperation");
    operations->setCurrentIndex(operations->findData("update"));
    QCOMPARE(name->currentText(), "aaa");
    dialog->close();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestWorkspace)
#include "Workspace.moc"
