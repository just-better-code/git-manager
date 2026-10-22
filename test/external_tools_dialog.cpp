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
#include "git/Config.h"
#include "tools/ExternalTool.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QRadioButton>
#include <QSettings>

using namespace Test;
using namespace QTest;

class TestExternalToolsDialog : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void cleanupTestCase();
  void init();
  void availableChoicesAndIndependentSelections();
  void editedArgumentsPersistAndReachNativeCommand();
  void legacyCustomPreservedAndExplicitPresetIsIndependent();
  void customExecutableAndBuiltInFallback();
private:
  QString runTemplate(const QString &type);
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
  QFile executable(mDir.filePath("meld"));
  QVERIFY(executable.open(QIODevice::WriteOnly));
  executable.write("#!/bin/sh\nprintf '%s\\n' \"$@\"\n");
  executable.close();
  QVERIFY(executable.setPermissions(QFileDevice::ReadOwner |
                                    QFileDevice::WriteOwner |
                                    QFileDevice::ExeOwner));
  mOriginalPath = qgetenv("PATH");
  qputenv("PATH", mDir.path().toUtf8());
}

void TestExternalToolsDialog::cleanupTestCase() {
  qputenv("PATH", mOriginalPath);
  for (auto it = mSearchPaths.cbegin(); it != mSearchPaths.cend(); ++it)
    QCOMPARE(git_libgit2_opts(GIT_OPT_SET_SEARCH_PATH, it.key(),
                             it.value().constData()), 0);
}

void TestExternalToolsDialog::init() {
  QFile config(mDir.filePath(".gitconfig"));
  QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Truncate));
  config.close();
  QSettings settings;
  settings.remove("externalTools");
}

QString TestExternalToolsDialog::runTemplate(const QString &type) {
  bool shell = false;
  QProcess process;
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("LOCAL", "local file $value");
  environment.insert("REMOTE", "remote file 'quote'");
  environment.insert("BASE", "base file");
  environment.insert("MERGED", "merged file");
  process.setProcessEnvironment(environment);
  process.start("/bin/sh", {"-c", ExternalTool::lookupCommand(type, shell)});
  if (!process.waitForFinished() || process.exitCode() != 0)
    return "ERROR: " + QString::fromUtf8(process.readAllStandardError());
  return QString::fromUtf8(process.readAllStandardOutput());
}

void TestExternalToolsDialog::availableChoicesAndIndependentSelections() {
  ExternalToolsDialog dialog("diff");
  dialog.setAttribute(Qt::WA_DeleteOnClose, false);
  for (const QString &type : {QString("diff"), QString("merge")}) {
    auto builtin = dialog.findChild<QRadioButton *>(type + "Tool.builtin");
    auto meld = dialog.findChild<QRadioButton *>(type + "Tool.meld");
    QVERIFY(builtin && meld);
    QVERIFY(builtin->isChecked());
    const auto presets = ExternalTool::readBuiltInTools(type);
    for (const auto &preset : presets) {
      auto radio = dialog.findChild<QRadioButton *>(type + "Tool." + preset.name);
      QCOMPARE(radio != nullptr, preset.found);
      if (radio)
        QVERIFY(radio->isEnabled());
    }
  }
  dialog.findChild<QRadioButton *>("diffTool.meld")->click();
  QCOMPARE(git::Config::global().value<QString>("diff.tool"), QString("meld"));
  QVERIFY(git::Config::global().value<QString>("merge.tool").isEmpty());
  QVERIFY(dialog.findChild<QRadioButton *>("mergeTool.builtin")->isChecked());
  dialog.findChild<QRadioButton *>("mergeTool.meld")->click();
  QCOMPARE(git::Config::global().value<QString>("merge.tool"), QString("meld"));
  QVERIFY(git::Config::global().value<QString>("difftool.meld.cmd").isEmpty());
  QCOMPARE(runTemplate("merge"), QString("--output\nmerged file\nlocal file $value\nbase file\nremote file 'quote'\n"));
  const auto screenshots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
  if (!screenshots.isEmpty()) {
    QVERIFY(QDir().mkpath(screenshots));
    dialog.show();
    QTest::qWait(30);
    QVERIFY(dialog.grab().save(QDir(screenshots).filePath("external-tools.png")));
  }
  ExternalToolsDialog reopened("merge");
  QVERIFY(reopened.findChild<QRadioButton *>("diffTool.meld")->isChecked());
  QVERIFY(reopened.findChild<QRadioButton *>("mergeTool.meld")->isChecked());
}

void TestExternalToolsDialog::editedArgumentsPersistAndReachNativeCommand() {
  const QString arguments = "--label \"A B\" \"$LOCAL\" \"$REMOTE\"";
  ExternalToolsDialog dialog("diff");
  auto args = dialog.findChild<QLineEdit *>("diffArgs.meld");
  QVERIFY(args);
  args->setText(arguments);
  QVERIFY(QMetaObject::invokeMethod(args, "editingFinished"));
  dialog.findChild<QRadioButton *>("diffTool.meld")->click();
  bool shell = false;
  QCOMPARE(ExternalTool::lookupCommand("diff", shell), "meld " + arguments);
  QCOMPARE(runTemplate("diff"), QString("--label\nA B\nlocal file $value\nremote file 'quote'\n"));
  ExternalToolsDialog reopened("diff");
  QCOMPARE(reopened.findChild<QLineEdit *>("diffArgs.meld")->text(), arguments);
  QVERIFY(reopened.findChild<QRadioButton *>("diffTool.meld")->isChecked());
  args->setText("\"$LOCAL\" \"$REMOTE\"");
  QVERIFY(QMetaObject::invokeMethod(args, "editingFinished"));
  QCOMPARE(ExternalTool::lookupCommand("diff", shell), QString("meld \"$LOCAL\" \"$REMOTE\""));
}

void TestExternalToolsDialog::legacyCustomPreservedAndExplicitPresetIsIndependent() {
  auto config = git::Config::global();
  const QString legacy = "other-diff --old \"$LOCAL\" \"$REMOTE\"";
  config.setValue("diff.tool", QString("meld"));
  config.setValue("difftool.meld.cmd", legacy);
  config.setValue("difftool.meld.shell", true);
  config.setValue("mergetool.my.custom.cmd", QString("legacy-merge \"$MERGED\""));
  config.setValue("merge.tool", QString("my.custom"));
  QFile file(mDir.filePath(".gitconfig"));
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto before = file.readAll();
  file.close();
  ExternalToolsDialog dialog("diff");
  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(file.readAll(), before);
  file.close();
  QVERIFY(dialog.findChild<QCheckBox *>("diffUseCustom")->isChecked());
  QVERIFY(dialog.findChild<QCheckBox *>("mergeUseCustom")->isChecked());
  QCOMPARE(dialog.findChild<QComboBox *>("mergeCustomChoice")->currentData().toString(), QString("my.custom"));
  const auto definitions = ExternalTool::readGlobalTools("merge");
  QCOMPARE(definitions.size(), 1);
  QCOMPARE(definitions.first().name, QString("my.custom"));
  QCOMPARE(dialog.findChild<QLineEdit *>("diffCustomCommand")->text(), QString("other-diff"));
  dialog.findChild<QRadioButton *>("diffTool.meld")->click();
  QCOMPARE(config.value<QString>("difftool.meld.cmd"), legacy);
  QVERIFY(config.value<bool>("difftool.meld.shell"));
  QCOMPARE(config.value<QString>("diff.tool"), QString("git-manager-preset-meld"));
  bool shell = false;
  QCOMPARE(ExternalTool::lookupCommand("diff", shell), QString("meld \"$LOCAL\" \"$REMOTE\""));
  QVERIFY(!shell);
  ExternalToolsDialog reopened("diff");
  QVERIFY(reopened.findChild<QRadioButton *>("diffTool.meld")->isChecked());
  QVERIFY(!reopened.findChild<QCheckBox *>("diffUseCustom")->isChecked());
  auto choice = reopened.findChild<QComboBox *>("diffCustomChoice");
  choice->setCurrentIndex(choice->findData("meld"));
  reopened.findChild<QCheckBox *>("diffUseCustom")->click();
  QCOMPARE(ExternalTool::lookupCommand("diff", shell), legacy);
  QVERIFY(shell);
  ExternalToolsDialog customAgain("diff");
  QVERIFY(customAgain.findChild<QCheckBox *>("diffUseCustom")->isChecked());
}

void TestExternalToolsDialog::customExecutableAndBuiltInFallback() {
  const auto executable = mDir.filePath("my tool $special");
  QVERIFY(QFile::copy(mDir.filePath("meld"), executable));
  ExternalToolsDialog dialog("diff");
  auto custom = dialog.findChild<QCheckBox *>("diffUseCustom");
  auto command = dialog.findChild<QLineEdit *>("diffCustomCommand");
  auto args = dialog.findChild<QLineEdit *>("diffCustomArguments");
  QVERIFY(custom && command && args);
  custom->click();
  command->setText(executable);
  args->setText("\"$LOCAL\" \"$REMOTE\"");
  QVERIFY(QMetaObject::invokeMethod(command, "editingFinished"));
  QCOMPARE(runTemplate("diff"), QString("local file $value\nremote file 'quote'\n"));
  const auto config = git::Config::global();
  const auto saved = config.value<QString>("difftool.git-manager-custom.cmd");
  QVERIFY(!saved.isEmpty());
  dialog.findChild<QRadioButton *>("diffTool.builtin")->click();
  QCOMPARE(config.value<QString>("difftool.git-manager-custom.cmd"), saved);
  bool shell = false;
  QVERIFY(ExternalTool::lookupCommand("diff", shell).isEmpty());
  ExternalToolsDialog reopened("diff");
  QVERIFY(reopened.findChild<QRadioButton *>("diffTool.builtin")->isChecked());
  QCOMPARE(reopened.findChild<QLineEdit *>("diffCustomCommand")->text(), executable);
}

TEST_MAIN(TestExternalToolsDialog)
#include "external_tools_dialog.moc"
