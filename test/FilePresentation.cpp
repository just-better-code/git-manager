// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "ui/DiffTreeModel.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/TreeView.h"
#include "ui/TreeProxy.h"
#include "ui/FileStatusIcon.h"
#include "ui/ViewDelegate.h"
#include "ui/TreeProxy.h"
#include <QLineEdit>
#include <QAction>
#include "ui/TreeModel.h"
#include <QFile>
#include <QDialog>
#include <QHeaderView>
#include <QProcess>
#include <QSettings>
#include <QScopeGuard>
#include <QStandardItemModel>

class TestFilePresentation : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess p; p.start("git", QStringList{"-C", root} + args);
    if (!p.waitForFinished(10000) || p.exitCode()) qFatal("Fixture Git failed: %s", p.readAllStandardError().constData());
    return p.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root = repo->workdir().path();
    QPointer<MainWindow> window;
    Fixture() {
      repo->appConfig().setValue("autofetch.enable", false);
      repo->appConfig().setValue("index.enable", false);
      for (const auto &path : {"modified.txt", "partial.txt", "staged.txt", "deleted.txt", "old-name.txt"}) write(QDir(root).filePath(path), "base\n");
      git(root, {"add", "."}); git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      write(QDir(root).filePath("staged.txt"), "staged\n");
      write(QDir(root).filePath("partial.txt"), "partial staged\n");
      git(root, {"add", "staged.txt", "partial.txt"});
      write(QDir(root).filePath("partial.txt"), "partial working\n");
      write(QDir(root).filePath("modified.txt"), "modified\n");
      git(root, {"mv", "old-name.txt", "renamed.txt"});
      if (!QFile::remove(QDir(root).filePath("deleted.txt"))) qFatal("Fixture deletion failed");
      write(QDir(root).filePath("added.txt"), "added\n");
      git(root, {"add", "added.txt"});
      write(QDir(root).filePath("untracked.txt"), "untracked\n");
    }
    RepoView *open() {
      window = new MainWindow(repo); window->resize(1500, 950); window->show();
      if (!QTest::qWaitForWindowExposed(window)) qFatal("Fixture window failed");
      auto view = window->currentView(); Test::refresh(view, true); return view;
    }
    void close() { if (window) delete window; }
    ~Fixture() { close(); }
  };
  static QModelIndex file(TreeView *tree, const QString &path) {
    const auto list = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
    return list.isEmpty() ? QModelIndex() : list.first();
  }
private slots:
  void nameFilterFindsHiddenStatesWithoutInventingStageablePatches() {
    const QStringList keys{"recursive", "showUnchanged", "showUnversioned", "showIgnored", "showAssumed", "showSkipped"};
    QVariantMap saved;
    for (const auto &key : keys) { saved[key] = QSettings().value("files/" + key); QSettings().setValue("files/" + key, key == "recursive"); }
    const auto oldList = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] {
      for (const auto &key : keys) {
        if (saved[key].isValid()) QSettings().setValue("files/" + key, saved[key]);
        else QSettings().remove("files/" + key);
      }
      Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, oldList);
    });
    Test::ScratchRepository repo;
    const auto root = repo->workdir().path();
    write(QDir(root).filePath("clean-name.txt"), "clean\n");
    write(QDir(root).filePath("dirty.txt"), "base\n");
    write(QDir(root).filePath(".gitignore"), "ignored-name.txt\n");
    git(root, {"add", "clean-name.txt", "dirty.txt", ".gitignore"});
    git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Name filter baseline"});
    write(QDir(root).filePath("dirty.txt"), "modified\n");
    write(QDir(root).filePath("untracked-name.txt"), "untracked\n");
    write(QDir(root).filePath("ignored-name.txt"), "ignored\n");
    const auto indexBefore = git(root, {"ls-files", "--stage", "-z"});
    repo->appConfig().setValue("autofetch.enable", false);
    repo->appConfig().setValue("index.enable", false);
    QPointer<MainWindow> window = new MainWindow(repo); window->resize(1450, 950); window->show();
    const auto closeWindow = qScopeGuard([&] { if (window) delete window; });
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    auto filter = view->findChild<QLineEdit *>("FileFilter"); QVERIFY(filter);
    const QStringList hidden{"clean-name.txt", "untracked-name.txt", "ignored-name.txt"};
    for (const auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout); Test::refresh(view, true);
      QTRY_VERIFY(file(tree, "dirty.txt").isValid());
      for (const auto &path : hidden) QVERIFY(!file(tree, path).isValid());
      for (const auto &path : hidden) {
        filter->setText(path);
        QTRY_VERIFY(file(tree, path).isValid());
        const auto row = file(tree, path);
        QCOMPARE(tree->model()->rowCount(), 1);
        if (path == "untracked-name.txt") {
          QVERIFY(row.data(DiffTreeModel::PatchIndexRole).toInt() >= 0);
          QCOMPARE(row.data(TreeModel::StatusRole).toString(), QString("?"));
          QVERIFY(row.data(Qt::CheckStateRole).isValid());
          QVERIFY(tree->model()->flags(row) & Qt::ItemIsUserCheckable);
        } else {
          QCOMPARE(row.data(DiffTreeModel::PatchIndexRole).toInt(), -2);
          QVERIFY(!row.data(Qt::CheckStateRole).isValid());
          QVERIFY(!(tree->model()->flags(row) & Qt::ItemIsUserCheckable));
          QVERIFY(!static_cast<TreeProxy *>(tree->model())->setData(row, Qt::Checked, Qt::CheckStateRole));
        }
        for (const auto &key : keys) if (key != "recursive") {
          QCOMPARE(QSettings().value("files/" + key).toBool(), false);
          for (auto action : window->findChildren<QAction *>("files." + key)) QVERIFY(!action->isChecked());
        }
        filter->clear();
        QTRY_VERIFY(file(tree, "dirty.txt").isValid());
        for (const auto &hiddenPath : hidden) QVERIFY(!file(tree, hiddenPath).isValid());
      }
    }
    QCOMPARE(git(root, {"ls-files", "--stage", "-z"}), indexBefore);
    QFile working(QDir(root).filePath("dirty.txt")); QVERIFY(working.open(QIODevice::ReadOnly));
    QCOMPARE(working.readAll(), QByteArray("modified\n"));
  }
  void fileTreeSurvivesSourceModelDestruction() {
    Test::ScratchRepository repo;
    auto source = new DiffTreeModel(repo);
    source->setMultiColumn(true);
    auto tree = new TreeView(nullptr, "CommitFiles");
    auto proxy = new TreeProxy(false, source, tree);
    tree->setModel(proxy);
    tree->show();
    QVERIFY(QTest::qWaitForWindowExposed(tree));
    tree->header()->resizeSection(0, 237);
    tree->hide();
    delete source;
    QCOMPARE(proxy->columnCount(), 0);
    QVERIFY(!proxy->setData({}, Qt::Checked, Qt::CheckStateRole));
    delete tree;
  }

  void statusGlyphsRemainDistinctWithoutColor() {
    using namespace FileStatusIcon;
    const QList<QPair<QString, Kind>> states{{"M", Kind::Modified}, {"A", Kind::Added},
        {"D", Kind::Deleted}, {"R", Kind::Renamed}, {"C", Kind::Copied},
        {"?", Kind::Untracked}, {"!", Kind::Conflicted}, {"=", Kind::Clean}};
    QCOMPARE(kind("MR!A"), Kind::Conflicted);
    QCOMPARE(kind("?MU"), Kind::Conflicted);
    QCOMPARE(kind("aS"), Kind::IndexFlagged);
    QImage sheet(800, 480, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::white);
    QPainter sheetPainter(&sheet);
    for (int theme = 0; theme < 2; ++theme) {
      QStyleOptionViewItem option;
      option.palette.setColor(QPalette::Text, theme ? QColor("#e5e7eb") : QColor("#20252b"));
      option.palette.setColor(QPalette::HighlightedText, Qt::white);
      option.palette.setColor(QPalette::Disabled, QPalette::Text, theme ? QColor("#737982") : QColor("#8c929a"));
      for (int mode = 0; mode < 3; ++mode) {
        option.state = mode == 2 ? QStyle::State_None : QStyle::State_Enabled;
        if (mode == 1) option.state |= QStyle::State_Selected;
        for (const auto dpr : {1.0, 1.5, 2.0}) {
          QSet<QByteArray> distinct;
          for (int column = 0; column < states.size(); ++column) {
            const auto &entry = states[column];
            QCOMPARE(kind(entry.first), entry.second);
            QImage pixels(QSize(qRound(16 * dpr), qRound(16 * dpr)), QImage::Format_ARGB32_Premultiplied);
            pixels.setDevicePixelRatio(dpr); pixels.fill(Qt::transparent);
            QPainter painter(&pixels);
            paint(&painter, QRect(0, 0, 16, 16), option, entry.second);
            painter.end();
            distinct.insert(QByteArray(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()));
            const auto expected = option.palette.color(mode == 2 ? QPalette::Disabled : QPalette::Active,
                mode == 1 ? QPalette::HighlightedText : QPalette::Text);
            int ink = 0;
            const auto rgba = pixels.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < rgba.height(); ++y) for (int x = 0; x < rgba.width(); ++x) {
              const auto color = rgba.pixelColor(x, y);
              if (color.alpha() > 120) {
                ++ink;
                QVERIFY(qAbs(color.red() - expected.red()) <= 2);
                QVERIFY(qAbs(color.green() - expected.green()) <= 2);
                QVERIFY(qAbs(color.blue() - expected.blue()) <= 2);
              }
            }
            QVERIFY(ink > 0);
            if (dpr == 1.0) {
              const QRect cell(column * 100, (theme * 3 + mode) * 80, 100, 80);
              sheetPainter.fillRect(cell, mode == 1 ? QColor("#356aa0") : theme ? QColor("#22262d") : QColor("#f7f8fa"));
              sheetPainter.setPen(expected);
              sheetPainter.drawText(cell.adjusted(4, 2, -4, -55), Qt::AlignCenter, entry.first);
              for (int state = 0; state < 3; ++state)
                paint(&sheetPainter, QRect(cell.x() + 6 + state * 30, cell.y() + 30, 24, 24), option, entry.second, state);
            }
          }
          QCOMPARE(distinct.size(), states.size());
        }
      }
    }
    sheetPainter.end();
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots);
      QVERIFY(sheet.save(QDir(shots).filePath("file-status-icons-light-dark.png")));
    }
    // Exercise the actual delegate path with native check roles and historical rows.
    QStandardItemModel model;
    for (const auto &entry : states) {
      auto item = new QStandardItem("file.txt");
      item->setData(entry.first, TreeModel::StatusRole);
      item->setCheckable(true);
      model.appendRow(item);
    }
    ViewDelegate delegate(nullptr, true, true);
    QStyleOptionViewItem option; option.rect = QRect(0, 0, 160, 24); option.state = QStyle::State_Enabled;
    QSet<QByteArray> rows;
    for (int row = 0; row < model.rowCount(); ++row) {
      QImage pixels(160, 24, QImage::Format_ARGB32_Premultiplied); pixels.fill(Qt::white);
      QPainter painter(&pixels); delegate.paint(&painter, option, model.index(row, 0)); painter.end();
      rows.insert(QByteArray(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()));
    }
    QCOMPARE(rows.size(), states.size());
    for (int row = 0; row < model.rowCount(); ++row) {
      QSet<QByteArray> stagedVariants;
      for (const auto stage : {Qt::Unchecked, Qt::PartiallyChecked, Qt::Checked}) {
        model.item(row)->setCheckState(stage);
        QImage pixels(160, 24, QImage::Format_ARGB32_Premultiplied); pixels.fill(Qt::white);
        QPainter painter(&pixels); delegate.paint(&painter, option, model.index(row, 0)); painter.end();
        stagedVariants.insert(QByteArray(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()));
      }
      QCOMPARE(stagedVariants.size(), 3);
      model.item(row)->setData(QVariant(), Qt::CheckStateRole);
    }
    rows.clear();
    for (int row = 0; row < model.rowCount(); ++row) {
      QImage pixels(160, 24, QImage::Format_ARGB32_Premultiplied); pixels.fill(Qt::white);
      QPainter painter(&pixels); delegate.paint(&painter, option, model.index(row, 0)); painter.end();
      rows.insert(QByteArray(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()));
    }
    QCOMPARE(rows.size(), states.size());
  }
  void widthsSurviveRestartAndPerspectiveSwitch() {
    const auto previous = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] { Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previous); });
    Fixture f;
    auto view = f.open();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_COMPARE(tree->model()->columnCount(), 3);
    tree->header()->resizeSection(0, 247);
    tree->header()->resizeSection(2, 193);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    tree->header()->resizeSection(0, 174);
    tree->header()->resizeSection(2, 157);
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    QCOMPARE(tree->header()->sectionSize(0), 247);
    QCOMPARE(tree->header()->sectionSize(2), 193);
    f.close();
    view = f.open();
    view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
    tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QCOMPARE(tree->header()->sectionSize(0), 247);
    QCOMPARE(tree->header()->sectionSize(2), 193);
    QCOMPARE(tree->header()->logicalIndex(1), 2);
    view->setWorkspaceLayout(RepoView::HistoryLayout);
    QCOMPARE(tree->header()->sectionSize(0), 174);
    QCOMPARE(tree->header()->sectionSize(2), 157);
  }
  void stateWordsPreserveGitContent() {
    const auto previous = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] { Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previous); });
    Fixture f;
    const auto index = git(f.root, {"ls-files", "--stage", "-z"});
    auto view = f.open();
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(file(tree, "modified.txt").isValid());
    QCOMPARE(file(tree, "modified.txt").siblingAtColumn(2).data().toString(), QString("Modified"));
    auto staged = view->findChild<TreeView *>("Staged"); QVERIFY(staged);
    QTRY_VERIFY(file(staged, "staged.txt").isValid());
    QVERIFY(file(staged, "staged.txt").siblingAtColumn(2).data().toString().contains("Staged"));
    const auto partial = file(tree, "partial.txt"); QVERIFY(partial.isValid());
    QVERIFY(partial.siblingAtColumn(2).data().toString().contains("Partially staged"));
    QCOMPARE(git(f.root, {"ls-files", "--stage", "-z"}), index);
    for (const auto layout : {RepoView::WorkingTreeLayout, RepoView::HistoryLayout}) {
      view->setWorkspaceLayout(layout);
      const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
      if (!shots.isEmpty()) {
        QDir().mkpath(shots);
        QVERIFY(f.window->grab().save(QDir(shots).filePath(layout == RepoView::WorkingTreeLayout
            ? "file-states-main.png" : "file-states-history.png")));
      }
    }
  }
  void documentIndicatorKeepsNativeStaging() {
    const auto previous = Settings::instance()->value(Setting::Id::ShowChangedFilesAsList, false);
    Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, true);
    const auto restore = qScopeGuard([&] { Settings::instance()->setValue(Setting::Id::ShowChangedFilesAsList, previous); });
    Fixture f;
    auto view = f.open();
    auto unstaged = view->findChild<TreeView *>("Unstaged");
    auto staged = view->findChild<TreeView *>("Staged");
    QVERIFY(unstaged && staged);
    QTRY_VERIFY(file(unstaged, "modified.txt").isValid());
    QCOMPARE(file(unstaged, "modified.txt").data(Qt::CheckStateRole).toInt(), int(Qt::Unchecked));
    QCOMPARE(file(unstaged, "partial.txt").data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
    QCOMPARE(file(staged, "staged.txt").data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
    auto workingBytes = [&f](const QString &name) {
      QFile source(QDir(f.root).filePath(name));
      if (!source.open(QIODevice::ReadOnly)) qFatal("Working file read failed");
      return source.readAll();
    };
    const auto modifiedBytes = workingBytes("modified.txt");
    const auto partialBytes = workingBytes("partial.txt");
    const auto target = unstaged->checkRect(file(unstaged, "modified.txt"));
    QVERIFY(target.isValid() && unstaged->visualRect(file(unstaged, "modified.txt")).contains(target.center()));
    QTest::mouseClick(unstaged->viewport(), Qt::LeftButton, Qt::NoModifier, target.center());
    QTRY_COMPARE(git(f.root, {"show", ":modified.txt"}), QByteArray("modified\n"));
    QTRY_VERIFY(file(staged, "modified.txt").isValid());
    QCOMPARE(workingBytes("modified.txt"), modifiedBytes);
    QTest::mouseClick(staged->viewport(), Qt::LeftButton, Qt::NoModifier,
                      staged->checkRect(file(staged, "modified.txt")).center());
    QTRY_COMPARE(git(f.root, {"show", ":modified.txt"}), QByteArray("base\n"));
    QCOMPARE(workingBytes("modified.txt"), modifiedBytes);

    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) {
      QDir().mkpath(shots);
      view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
      QTest::qWait(50);
      QVERIFY(f.window->grab().save(QDir(shots).filePath("document-staging-main.png")));
      view->setWorkspaceLayout(RepoView::HistoryLayout);
      QTest::qWait(50);
      QVERIFY(f.window->grab().save(QDir(shots).filePath("document-staging-history.png")));
      view->setWorkspaceLayout(RepoView::WorkingTreeLayout);
      QCoreApplication::processEvents();
    }

    unstaged->clearSelection();
    staged->clearSelection();
    view->commit();
    auto dialog = view->findChild<QDialog *>("WorkspaceCommitDialog");
    QTRY_VERIFY(dialog && dialog->isVisible());
    auto files = dialog->findChild<TreeView *>("CommitFiles");
    QVERIFY(files);
    QTRY_VERIFY(file(files, "partial.txt").isValid());
    QCOMPARE(file(files, "partial.txt").data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
    if (!shots.isEmpty()) {
      QVERIFY(dialog->grab().save(QDir(shots).filePath("document-staging-commit.png")));
    }
    QTest::mouseClick(files->viewport(), Qt::LeftButton, Qt::NoModifier,
                      files->checkRect(file(files, "partial.txt")).center());
    QTRY_COMPARE(git(f.root, {"show", ":partial.txt"}), QByteArray("partial working\n"));
    QCOMPARE(workingBytes("partial.txt"), partialBytes);
  }
};
TEST_MAIN(TestFilePresentation)
#include "FilePresentation.moc"
