#include "Test.h"
#include "conf/Settings.h"
#include "dialogs/SettingsDialog.h"
#include "git/Config.h"
#ifdef Q_OS_LINUX
#include "cli/Installer_linux.h"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QTimer>
#include <QAction>
#include <QStackedWidget>
#include <QToolBar>
#include <QAbstractScrollArea>
#include <QScrollArea>
#include <QScrollBar>

class TestSettingsDialog : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void optionalCredentialHelperDoesNotInterruptSettings_data();
  void optionalCredentialHelperDoesNotInterruptSettings();
  void credentialHelperChangesRequireAnExplicitChoice();
  void identityWriteFailureRestoresActualValuesAndShowsError();
  void launcherShortcutRequiresApplyAndProtectsExistingFiles();
  void appImageLauncherUsesPersistentArchive();
  void toolsKeepEditorAndShellCommandsWithoutExternalDiffMerge();
  void pageChangesAndReshowPreserveWindowSize();
  void pagesUseOnlyNecessaryVerticalScrolling();

private:
  QTemporaryDir mConfigDir;
  QMap<int, QByteArray> mSearchPaths;
};

void TestSettingsDialog::pagesUseOnlyNecessaryVerticalScrolling() {
  SettingsDialog dialog(SettingsDialog::General);
  dialog.setAttribute(Qt::WA_DeleteOnClose, false);
  dialog.show();
  QVERIFY(QTest::qWaitForWindowExposed(&dialog));
  auto stack = dialog.findChild<QStackedWidget *>("SettingsPages");
  auto toolbar = dialog.findChild<QToolBar *>();
  QVERIFY(stack && toolbar);
  const auto selectPage = [&](int page) {
    for (auto action : toolbar->actions())
      if (action->isCheckable() && action->data().toInt() == page)
        action->trigger();
  };

  dialog.resize(dialog.minimumWidth(), 340);
  for (int page = SettingsDialog::General; page <= SettingsDialog::Hotkeys; ++page) {
    selectPage(page);
    QCoreApplication::processEvents();
    auto current = stack->currentWidget();
    auto area = qobject_cast<QAbstractScrollArea *>(current);
    QVERIFY(area);
    QCOMPARE(area->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
    QCOMPARE(area->verticalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
    QVERIFY(!area->horizontalScrollBar()->isVisible());
    if (auto scroll = qobject_cast<QScrollArea *>(area)) {
      // Hiding the bar alone is insufficient: every form must fit the viewport.
      QTRY_VERIFY2(scroll->widget()->width() <= scroll->viewport()->width(),
                   qPrintable(QString("Page %1 is wider than its viewport").arg(page)));
      const auto content = scroll->widget();
      for (auto child : content->findChildren<QWidget *>()) {
        if (!child->isVisibleTo(content) ||
            !(qobject_cast<QLabel *>(child) || qobject_cast<QLineEdit *>(child) ||
              qobject_cast<QPushButton *>(child) || qobject_cast<QCheckBox *>(child) ||
              qobject_cast<QComboBox *>(child)))
          continue;
        const auto left = child->mapTo(content, QPoint()).x();
        QVERIFY2(left >= 0 && left + child->width() <= content->width(),
                 qPrintable(QString("Page %1 clips %2 (%3)").arg(page)
                                .arg(child->metaObject()->className(), child->objectName())));
      }
    }
    const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!screenshots.isEmpty()) {
      QVERIFY(QDir().mkpath(screenshots));
      QVERIFY(dialog.grab().save(QDir(screenshots).filePath(
          QString("settings-page-%1.png").arg(page))));
    }
  }

  selectPage(SettingsDialog::General);
  auto general = qobject_cast<QScrollArea *>(stack->currentWidget());
  QVERIFY(general);
  QTRY_VERIFY(general->verticalScrollBar()->isVisible());
  const auto chosenSize = dialog.size();
  selectPage(SettingsDialog::Tools);
  auto tools = qobject_cast<QScrollArea *>(stack->currentWidget());
  QVERIFY(tools);
  QTRY_VERIFY(!tools->verticalScrollBar()->isVisible());
  QCOMPARE(dialog.size(), chosenSize);
  selectPage(SettingsDialog::General);
  dialog.resize(1000, 1200);
  QTRY_VERIFY(!general->verticalScrollBar()->isVisible());
  QVERIFY(!general->horizontalScrollBar()->isVisible());
}

void TestSettingsDialog::pageChangesAndReshowPreserveWindowSize() {
  SettingsDialog dialog(SettingsDialog::General);
  dialog.setAttribute(Qt::WA_DeleteOnClose, false); dialog.show();
  QVERIFY(QTest::qWaitForWindowExposed(&dialog));
  auto stack = dialog.findChild<QStackedWidget *>("SettingsPages"); QVERIFY(stack);
  auto toolbar = dialog.findChild<QToolBar *>(); QVERIFY(toolbar);
  dialog.resize(dialog.size() + QSize(40, 30));
  QCoreApplication::processEvents(); const auto chosenSize = dialog.size();
  for (auto page : {SettingsDialog::Diff, SettingsDialog::Tools, SettingsDialog::Window,
                    SettingsDialog::Editor, SettingsDialog::Misc, SettingsDialog::Hotkeys, SettingsDialog::General}) {
    QAction *action = nullptr;
    for (auto candidate : toolbar->actions()) if (candidate->isCheckable() && candidate->data().toInt() == page) action = candidate;
    QVERIFY(action); action->trigger(); QCoreApplication::processEvents();
    QCOMPARE(stack->currentIndex(), int(page)); QCOMPARE(dialog.size(), chosenSize);
  }
  dialog.hide(); dialog.show(); QVERIFY(QTest::qWaitForWindowExposed(&dialog));
  QCOMPARE(dialog.size(), chosenSize); dialog.close();
}

void TestSettingsDialog::initTestCase() {
  QVERIFY(mConfigDir.isValid());
  for (int level : {GIT_CONFIG_LEVEL_SYSTEM, GIT_CONFIG_LEVEL_GLOBAL,
                    GIT_CONFIG_LEVEL_XDG}) {
    git_buf path = GIT_BUF_INIT;
    QCOMPARE(git_libgit2_opts(GIT_OPT_GET_SEARCH_PATH, level, &path), 0);
    mSearchPaths.insert(level, QByteArray(path.ptr, path.size));
    git_buf_dispose(&path);
    QCOMPARE(git_libgit2_opts(GIT_OPT_SET_SEARCH_PATH, level,
                             mConfigDir.path().toUtf8().constData()), 0);
  }
}

void TestSettingsDialog::cleanupTestCase() {
  for (auto it = mSearchPaths.cbegin(); it != mSearchPaths.cend(); ++it)
    QCOMPARE(git_libgit2_opts(GIT_OPT_SET_SEARCH_PATH, it.key(),
                             it.value().constData()), 0);
}

void TestSettingsDialog::toolsKeepEditorAndShellCommandsWithoutExternalDiffMerge() {
  SettingsDialog dialog(SettingsDialog::Tools);
  auto editor = dialog.findChild<QLineEdit *>("ExternalEditorCommand");
  QVERIFY(editor);
  QVERIFY(dialog.findChild<QLineEdit *>("TerminalCommand"));
  QVERIFY(dialog.findChild<QLineEdit *>("FileManagerCommand"));
  QVERIFY(!dialog.findChild<QComboBox *>("ExternalDiffTool"));
  QVERIFY(!dialog.findChild<QComboBox *>("ExternalMergeTool"));
  editor->setText("editor --wait");
  QCOMPARE(git::Config::global().value<QString>("gui.editor"), QString("editor --wait"));
  for (auto label : dialog.findChildren<QLabel *>()) {
    QVERIFY(label->text() != "External diff:");
    QVERIFY(label->text() != "External merge:");
    QVERIFY(label->text() != "Backup files:");
  }
}

void TestSettingsDialog::optionalCredentialHelperDoesNotInterruptSettings_data() {
  QTest::addColumn<int>("page");
  QTest::addColumn<QString>("helper");
  QTest::newRow("general-without-helper")
      << int(SettingsDialog::General) << QString();
  QTest::newRow("tools-without-helper")
      << int(SettingsDialog::Tools) << QString();
  QTest::newRow("general-with-existing-helper")
      << int(SettingsDialog::General) << QString("custom-helper --option");
}

void TestSettingsDialog::optionalCredentialHelperDoesNotInterruptSettings() {
  QFETCH(int, page);
  QFETCH(QString, helper);

  QFile file(mConfigDir.filePath(".gitconfig"));
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QByteArray contents = "[user]\n\tname = Settings Test\n";
  if (!helper.isEmpty())
    contents += "[credential]\n\thelper = " + helper.toUtf8() + '\n';
  QCOMPARE(file.write(contents), qint64(contents.size()));
  file.close();

  bool interrupted = false;
  QTimer dismissUnexpectedModal;
  connect(&dismissUnexpectedModal, &QTimer::timeout, this, [&] {
    for (auto widget : QApplication::topLevelWidgets()) {
      if (auto message = qobject_cast<QMessageBox *>(widget)) {
        interrupted = true;
        message->accept();
      }
    }
  });
  dismissUnexpectedModal.start(0);
  SettingsDialog dialog(static_cast<SettingsDialog::Index>(page));
  dismissUnexpectedModal.stop();
  QVERIFY(!interrupted);

  auto enabled = dialog.findChild<QCheckBox *>("UseCredentialHelper");
  auto choice = dialog.findChild<QComboBox *>("CredentialHelper");
  auto help = dialog.findChild<QLabel *>("CredentialHelperHelp");
  QVERIFY(enabled && choice && help);
  QCOMPARE(enabled->isChecked(), !helper.isEmpty());
  QCOMPARE(choice->isEnabled(), !helper.isEmpty());
  QVERIFY(help->text().contains("SSH"));
  if (!helper.isEmpty())
    QCOMPARE(choice->currentText(), helper);

  const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
  if (!screenshots.isEmpty() && page == SettingsDialog::General && helper.isEmpty()) {
    QVERIFY(QDir().mkpath(screenshots));
    dialog.show();
    QTest::qWait(30);
    QVERIFY(dialog.grab().save(QDir(screenshots).filePath("settings-credentials.png")));
  }

  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(file.readAll(), contents);
}

void TestSettingsDialog::credentialHelperChangesRequireAnExplicitChoice() {
  QFile file(mConfigDir.filePath(".gitconfig"));
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  file.close();

  SettingsDialog dialog(SettingsDialog::General);
  auto enabled = dialog.findChild<QCheckBox *>("UseCredentialHelper");
  auto choice = dialog.findChild<QComboBox *>("CredentialHelper");
  QVERIFY(enabled && choice);
  QCOMPARE(choice->currentText(), QString("cache"));
  enabled->setChecked(true);
  QCOMPARE(git::Config::global().value<QString>("credential.helper"),
           QString("cache"));
  QVERIFY(choice->isEnabled());

  choice->setCurrentText("custom-helper");
  QCOMPARE(git::Config::global().value<QString>("credential.helper"),
           QString("custom-helper"));
  enabled->setChecked(false);
  QVERIFY(!choice->isEnabled());
  QVERIFY(git::Config::global().value<QString>("credential.helper").isEmpty());

  choice->setCurrentText("cache");
  QVERIFY(git::Config::global().value<QString>("credential.helper").isEmpty());
  enabled->setChecked(true);
  QCOMPARE(git::Config::global().value<QString>("credential.helper"),
           QString("cache"));
}

void TestSettingsDialog::identityWriteFailureRestoresActualValuesAndShowsError() {
  QFile file(mConfigDir.filePath(".gitconfig"));
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  const QByteArray original = "[user]\n\tname = Actual Name\n\temail = actual@example.invalid\n";
  QCOMPARE(file.write(original), qint64(original.size())); file.close();
  SettingsDialog dialog(SettingsDialog::General);
  auto name = dialog.findChild<QLineEdit *>("GitUserName");
  auto email = dialog.findChild<QLineEdit *>("GitUserEmail");
  QVERIFY(name && email);
  QFile lock(file.fileName() + ".lock");
  QVERIFY(lock.open(QIODevice::WriteOnly)); lock.close();
  const auto cleanup = qScopeGuard([&] { lock.remove(); });
  QVERIFY(!git::Config::global().setValue("user.name", QString("Blocked Native Write")));
  name->setText("Unsaved Name");
  // Typing is a draft: neither writing nor popup validation occurs per key.
  QCoreApplication::processEvents();
  QVERIFY(!dialog.findChild<QMessageBox *>("GitOperationErrorDialog"));
  QCOMPARE(git::Config::global().value<QString>("user.name"), QString("Actual Name"));
  QVERIFY(QMetaObject::invokeMethod(name, "editingFinished", Qt::DirectConnection));
  QTRY_VERIFY(dialog.findChild<QMessageBox *>("GitOperationErrorDialog"));
  QCOMPARE(name->text(), QString("Actual Name"));
  QCOMPARE(email->text(), QString("actual@example.invalid"));
  QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(), original); file.close();
  dialog.findChild<QMessageBox *>("GitOperationErrorDialog")->close();
  QVERIFY(lock.remove());
  email->setText("saved@example.invalid");
  QVERIFY(QMetaObject::invokeMethod(email, "editingFinished", Qt::DirectConnection));
  QCOMPARE(git::Config::global().value<QString>("user.email"), QString("saved@example.invalid"));
}

void TestSettingsDialog::launcherShortcutRequiresApplyAndProtectsExistingFiles() {
#ifndef Q_OS_LINUX
  QSKIP("The direct symlink installer is Linux-specific.");
#else
  auto settings = Settings::instance();
  const auto savedName = settings->value(Setting::Id::TerminalName);
  const auto savedPath = settings->value(Setting::Id::TerminalPath);
  auto restore = qScopeGuard([settings, savedName, savedPath] {
    settings->setValue(Setting::Id::TerminalName, savedName);
    settings->setValue(Setting::Id::TerminalPath, savedPath);
  });
  const auto location = mConfigDir.filePath("shortcut folder");
  QVERIFY(QDir().mkpath(location));
  settings->setValue(Setting::Id::TerminalName, QString("gm"));
  settings->setValue(Setting::Id::TerminalPath, location);

  SettingsDialog dialog(SettingsDialog::Terminal);
  QCOMPARE(dialog.windowTitle(), QString("General"));
  auto name = dialog.findChild<QLineEdit *>("LauncherShortcutName");
  auto path = dialog.findChild<QLineEdit *>("LauncherShortcutLocation");
  auto apply = dialog.findChild<QPushButton *>("ApplyLauncherShortcut");
  QVERIFY(name && path && apply);
  QCOMPARE(name->text(), QString("gm"));
  QCOMPARE(path->text(), location);

  name->setText("gm-test");
  const auto target = QDir(location).filePath("gm-test");
  QVERIFY(apply->isEnabled());
  QVERIFY(!QFileInfo::exists(target));
  QCOMPARE(settings->value(Setting::Id::TerminalName).toString(), QString("gm"));
  apply->click();
  QCOMPARE(QFileInfo(target).symLinkTarget(), QCoreApplication::applicationFilePath());
  QCOMPARE(settings->value(Setting::Id::TerminalName).toString(), QString("gm-test"));
  QVERIFY(!apply->isEnabled());
  QCOMPARE(apply->text(), QString("Applied"));

  QFile occupied(QDir(location).filePath("another-tool"));
  QVERIFY(occupied.open(QIODevice::WriteOnly));
  QCOMPARE(occupied.write("keep this file"), qint64(14));
  occupied.close();
  name->setText("another-tool");
  QVERIFY(!apply->isEnabled());
  apply->click();
  QVERIFY(occupied.open(QIODevice::ReadOnly));
  QCOMPARE(occupied.readAll(), QByteArray("keep this file"));
  QCOMPARE(settings->value(Setting::Id::TerminalName).toString(), QString("gm-test"));

  name->setText("gm-draft");
  path->setText(mConfigDir.filePath("unapplied folder"));
  QVERIFY(apply->isEnabled());
  QCOMPARE(settings->value(Setting::Id::TerminalPath).toString(), location);
  QVERIFY(!QFileInfo::exists(path->text()));
#endif
}

void TestSettingsDialog::appImageLauncherUsesPersistentArchive() {
#ifndef Q_OS_LINUX
  QSKIP("AppImage launcher resolution is Linux-specific.");
#else
  QTemporaryDir fixture;
  QVERIFY(fixture.isValid());
  const QDir root(fixture.path());
  QVERIFY(root.mkpath("mount/usr/bin"));
  const auto appDir = root.filePath("mount");
  const auto packaged = root.filePath("mount/usr/bin/git-manager");
  const auto appRun = root.filePath("mount/AppRun");
  const auto archive = root.filePath("Git Manager.AppImage");
  const auto unrelated = root.filePath("system-git-manager");
  const QByteArray type2Header = QByteArray::fromHex("7f454c4602010100414902");
  for (const auto &path : {packaged, appRun, archive, unrelated}) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(type2Header), qint64(type2Header.size()));
    file.close();
    QVERIFY(file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                QFileDevice::ExeOwner));
  }
  QCOMPARE(launcher::sourcePath(packaged, appDir, archive), archive);
  // An independent .deb/.rpm executable must ignore inherited AppImage variables.
  QCOMPARE(launcher::sourcePath(unrelated, appDir, archive), unrelated);
  QVERIFY(launcher::sourcePath(packaged, appDir, "relative.AppImage").isEmpty());
  QVERIFY(launcher::sourcePath(packaged, appDir, packaged).isEmpty());
  QFile image(archive);
  QVERIFY(image.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QCOMPARE(image.write("not an AppImage"), qint64(15));
  image.close();
  QVERIFY(launcher::sourcePath(packaged, appDir, archive).isEmpty());
  QVERIFY(image.remove());
  QVERIFY(launcher::sourcePath(packaged, appDir, archive).isEmpty());
#endif
}

TEST_MAIN(TestSettingsDialog)

#include "SettingsDialog.moc"
