//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Shane Gramlich
//

#include "Test.h"
#include "dialogs/ExternalToolsDialog.h"
#include "dialogs/ExternalToolsModel.h"
#include "git/Config.h"
#include "tools/ExternalTool.h"
#include <QFile>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QTableView>
#include <QToolButton>

using namespace Test;
using namespace QTest;

class TestExternalToolsDialog : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void selectDetectedPreset_data();
  void selectDetectedPreset();
  void choosingDetectedToolPreservesCustomCommand();

private:
  QTemporaryDir mDir;
  QMap<int, QByteArray> mSearchPaths;
  QByteArray mOriginalPath;
};

void TestExternalToolsDialog::initTestCase() {
  QVERIFY(mDir.isValid());
  for (int level : {GIT_CONFIG_LEVEL_SYSTEM, GIT_CONFIG_LEVEL_GLOBAL,
                    GIT_CONFIG_LEVEL_XDG}) {
    git_buf path = GIT_BUF_INIT;
    QCOMPARE(git_libgit2_opts(GIT_OPT_GET_SEARCH_PATH, level, &path), 0);
    mSearchPaths.insert(level, QByteArray(path.ptr, path.size));
    git_buf_dispose(&path);
    QCOMPARE(git_libgit2_opts(GIT_OPT_SET_SEARCH_PATH, level,
                             mDir.path().toUtf8().constData()), 0);
  }
  QFile config(mDir.filePath(".gitconfig"));
  QVERIFY(config.open(QIODevice::WriteOnly));
  config.close();

  QFile executable(mDir.filePath("meld"));
  QVERIFY(executable.open(QIODevice::WriteOnly));
  executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\"\n");
  executable.close();
  QVERIFY(executable.setPermissions(QFileDevice::ReadOwner |
                                    QFileDevice::WriteOwner |
                                    QFileDevice::ExeOwner));
  mOriginalPath = qgetenv("PATH");
  qputenv("PATH", mDir.path().toUtf8() + QDir::listSeparator().toLatin1() +
                      mOriginalPath);
}

void TestExternalToolsDialog::cleanupTestCase() {
  qputenv("PATH", mOriginalPath);
  for (auto it = mSearchPaths.cbegin(); it != mSearchPaths.cend(); ++it)
    QCOMPARE(git_libgit2_opts(GIT_OPT_SET_SEARCH_PATH, it.key(),
                             it.value().constData()), 0);
}

void TestExternalToolsDialog::selectDetectedPreset_data() {
  addColumn<QString>("type");
  addColumn<QString>("command");
  addColumn<QStringList>("arguments");
  newRow("diff") << QString("diff")
                 << QString("meld \"$LOCAL\" \"$REMOTE\"")
                 << QStringList({"local file $value", "remote file 'quote'"});
  newRow("merge") << QString("merge")
                  << QString("meld --output \"$MERGED\" \"$LOCAL\" \"$BASE\" \"$REMOTE\"")
                  << QStringList({"--output", "merged file", "local file $value",
                                  "base file", "remote file 'quote'"});
}

void TestExternalToolsDialog::selectDetectedPreset() {
  QFETCH(QString, type);
  QFETCH(QString, command);
  QFETCH(QStringList, arguments);

  ExternalToolsDialog dialog(type);
  dialog.setAttribute(Qt::WA_DeleteOnClose, false);
  auto table = dialog.findChild<QTableView *>("DetectedExternalTools");
  auto activate = dialog.findChild<QPushButton *>("UseDetectedExternalTool");
  auto advanced = dialog.findChild<QToolButton *>("AdvancedExternalTools");
  QVERIFY(table && activate && advanced);
  QVERIFY(!advanced->isChecked());
  bool found = false;
  for (int row = 0; row < table->model()->rowCount(); ++row) {
    auto index = table->model()->index(row, ExternalToolsModel::Name);
    if (index.data().toString() == "meld") {
      QVERIFY(index.flags() & Qt::ItemIsSelectable);
      table->selectRow(row);
      found = true;
      break;
    }
  }
  QVERIFY(found && activate->isEnabled());
  const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
  if (!screenshots.isEmpty()) {
    QVERIFY(QDir().mkpath(screenshots));
    dialog.show();
    QTest::qWait(30);
    QVERIFY(dialog.grab().save(
        QDir(screenshots).filePath("external-tools-" + type + ".png")));
  }
  activate->click();
  QCOMPARE(dialog.result(), int(QDialog::Accepted));
  QCOMPARE(git::Config::global().value<QString>(type + ".tool"), QString("meld"));
  QVERIFY(git::Config::global().value<QString>(type + "tool.meld.cmd").isEmpty());

  bool shell = false;
  QCOMPARE(ExternalTool::lookupCommand(type, shell), command);
#ifndef Q_OS_WIN
  QProcess process;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("LOCAL", "local file $value");
  environment.insert("REMOTE", "remote file 'quote'");
  environment.insert("BASE", "base file");
  environment.insert("MERGED", "merged file");
  process.setProcessEnvironment(environment);
  process.start("sh", {"-c", ExternalTool::lookupCommand(type, shell)});
  QVERIFY(process.waitForFinished());
  QCOMPARE(process.exitCode(), 0);
  QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()),
           arguments.join('\n') + '\n');
#endif

  ExternalToolsDialog reopened(type);
  auto restored = reopened.findChild<QTableView *>("DetectedExternalTools");
  QVERIFY(restored);
  const auto selected = restored->selectionModel()->selectedRows();
  QCOMPARE(selected.size(), 1);
  QCOMPARE(selected.first().data().toString(), QString("meld"));
}

void TestExternalToolsDialog::choosingDetectedToolPreservesCustomCommand() {
  const QString command = "custom-diff \"$LOCAL\" \"$REMOTE\"";
  git::Config::global().setValue("difftool.meld.cmd", command);
  ExternalToolsDialog dialog("diff");
  dialog.setAttribute(Qt::WA_DeleteOnClose, false);
  auto status = dialog.findChild<QLabel *>("ExternalToolSelectionStatus");
  auto activate = dialog.findChild<QPushButton *>("UseDetectedExternalTool");
  QVERIFY(status && activate && activate->isEnabled());
  QVERIFY(status->text().contains("custom command"));
  activate->click();
  QCOMPARE(git::Config::global().value<QString>("difftool.meld.cmd"), command);
  bool shell = false;
  QCOMPARE(ExternalTool::lookupCommand("diff", shell), command);
}

TEST_MAIN(TestExternalToolsDialog)

#include "external_tools_dialog.moc"
