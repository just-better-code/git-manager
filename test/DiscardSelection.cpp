// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/ToolBar.h"
#include "ui/TreeView.h"
#include <QAction>
#include <QFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QToolButton>

class TestDiscardSelection : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static git::Repository prepare(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Discard Fixture"}); git(path, {"config", "user.email", "discard@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"}); git(path, {"config", "core.autocrlf", "false"});
    git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    for (const auto &file : {"selected[1].txt", "other.txt"}) write(QDir(path).filePath(file), "committed\n");
    git(path, {"add", "."}); git(path, {"commit", "-m", "Base"});
    write(QDir(path).filePath("selected[1].txt"), "selected staging\n");
    write(QDir(path).filePath("other.txt"), "other staging\n"); git(path, {"add", "."});
    write(QDir(path).filePath("selected[1].txt"), "selected working\r\n");
    write(QDir(path).filePath("other.txt"), "other working\r\n");
    write(QDir(path).filePath("untracked.bin"), QByteArray("private\0bytes\r\n", 15));
    auto repository = git::Repository::open(path); repository.appConfig().setValue("autofetch.enable", false); return repository;
  }
  static bool select(TreeView *tree, const QString &name) {
    const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::EditRole, name, 1, Qt::MatchFixedString | Qt::MatchRecursive);
    if (found.isEmpty()) return false;
    tree->setCurrentIndex(found.first());
    tree->selectionModel()->select(found.first(), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    return true;
  }
  struct ToolbarSettings {
    QMap<QString, QVariant> saved;
    ToolbarSettings() {
      for (const auto key : {"toolbar/commands", "toolbar/configVersion", "toolbar/textBelowIcons"}) {
        saved.insert(key, QSettings().value(key)); QSettings().remove(key);
      }
    }
    ~ToolbarSettings() {
      for (auto it = saved.cbegin(); it != saved.cend(); ++it)
        if (it.value().isValid()) QSettings().setValue(it.key(), it.value()); else QSettings().remove(it.key());
    }
  };
private slots:
  void visibleDiscardPinsPathsAndKeepsOtherStaging() {
    ToolbarSettings settings;
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto view = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    auto tree = view->findChild<TreeView *>("Unstaged"); QVERIFY(tree);
    QTRY_VERIFY(select(tree, "selected[1].txt"));
    auto discard = window->findChild<QAction *>("command.discard"); QVERIFY(discard);
    QTRY_VERIFY(discard->isEnabled());
    auto button = qobject_cast<QToolButton *>(window->toolBar()->widgetForAction(discard)); QVERIFY(button);
    QTRY_VERIFY(button->isVisible()); QCOMPARE(button->text(), QString("Discard"));
    const auto head = git(directory.path(), {"rev-parse", "HEAD"});
    const auto index = read(repository.dir().filePath("index"));
    const auto selected = read(directory.filePath("selected[1].txt"));
    const auto other = read(directory.filePath("other.txt")), untracked = read(directory.filePath("untracked.bin"));
    const auto otherEntry = git(directory.path(), {"ls-files", "--stage", "--", "other.txt"});
    QTest::mouseClick(button, Qt::LeftButton);
    QPointer<QMessageBox> confirmation = view->findChild<QMessageBox *>("DiscardSelectionConfirmation"); QVERIFY(confirmation);
    QVERIFY(confirmation->informativeText().contains("staged and working"));
    confirmation->button(QMessageBox::Cancel)->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(confirmation.isNull());
    QCOMPARE(read(repository.dir().filePath("index")), index);
    QCOMPARE(read(directory.filePath("selected[1].txt")), selected);
    QCOMPARE(read(directory.filePath("other.txt")), other); QCOMPARE(read(directory.filePath("untracked.bin")), untracked);
    window->activateWindow(); window->setFocus();
    QTest::mouseClick(button, Qt::LeftButton);
    confirmation = view->findChild<QMessageBox *>("DiscardSelectionConfirmation"); QVERIFY(confirmation);
    QVERIFY(select(tree, "other.txt")); // The reviewed selection remains the original literal path.
    auto accept = confirmation->findChild<QPushButton *>("DiscardButton"); QVERIFY(accept); accept->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isLoading(), 15000);
    QCOMPARE(read(directory.filePath("selected[1].txt")), QByteArray("committed\n"));
    QCOMPARE(git(directory.path(), {"show", ":selected[1].txt"}), QByteArray("committed\n"));
    QCOMPARE(git(directory.path(), {"ls-files", "--stage", "--", "other.txt"}), otherEntry);
    QCOMPARE(git(directory.path(), {"show", ":other.txt"}), QByteArray("other staging\n"));
    QCOMPARE(read(directory.filePath("other.txt")), other); QCOMPARE(read(directory.filePath("untracked.bin")), untracked);
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), head);
    QTRY_VERIFY(select(tree, "untracked.bin")); QTRY_VERIFY(!discard->isEnabled());
    view->selectCommit(repository.head().target(), "selected[1].txt");
    QTRY_VERIFY(view->commits().size() == 1); QTRY_VERIFY(!discard->isEnabled());
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) { QDir().mkpath(shots); window->grab().save(QDir(shots).filePath("discard-toolbar.png")); }
  }
  void defaultMigrationAndExplicitRemovalPersist() {
    ToolbarSettings settings;
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    const auto defaults = window->toolBar()->commandIds();
    QCOMPARE(defaults.indexOf("discard"), defaults.indexOf("unstage") + 1);
    auto previous = defaults; previous.removeOne("discard");
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QSettings().setValue("toolbar/commands", previous); QSettings().setValue("toolbar/configVersion", 4);
    window = new MainWindow(repository); window->show(); QCOMPARE(window->toolBar()->commandIds(), defaults);
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    const QStringList custom{"stage", "spacer", "search"}; window->toolBar()->applyCommands(custom, false);
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window = new MainWindow(repository); window->show(); QCOMPARE(window->toolBar()->commandIds(), custom);
    QTRY_VERIFY_WITH_TIMEOUT(!window->currentView()->isLoading(), 15000);
    QVERIFY(!window->toolBar()->commandIds().contains("discard"));
  }
};
TEST_MAIN(TestDiscardSelection)
#include "DiscardSelection.moc"
