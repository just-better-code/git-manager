// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "conf/Settings.h"
#include "dialogs/NewBranchDialog.h"
#include "dialogs/RenameBranchDialog.h"
#include "dialogs/SettingsDialog.h"
#include "git/Config.h"
#include "git/GitFlow.h"
#include "ui/GitFlowDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>

class TestBranchNaming : public QObject {
  Q_OBJECT
  QVariant mOriginalEnabled, mOriginalReplacement;
  static QByteArray git(const QString &root, const QStringList &args) {
    QProcess process;
    process.start("git", QStringList{"-C", root} + args);
    if (!process.waitForFinished(30000) || process.exitCode())
      qFatal("Fixture Git failed: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void configure(bool enabled, const QString &replacement = "-") {
    Settings::instance()->setValue(Setting::Id::ReplaceBranchNameSpaces, enabled);
    Settings::instance()->setValue(Setting::Id::BranchNameSpaceReplacement, replacement);
  }
  struct Fixture {
    Test::ScratchRepository repo;
    QString root;
    Fixture() {
      root = repo->workdir().path();
      repo->appConfig().setValue("autofetch.enable", false);
      QFile file(QDir(root).filePath("base.txt"));
      if (!file.open(QIODevice::WriteOnly) || file.write("base\n") != 5) qFatal("Fixture write failed");
      file.close();
      git(root, {"add", "."});
      git(root, {"-c", "commit.gpgsign=false", "commit", "-m", "Base"});
      git(root, {"branch", "-M", "main"});
    }
  };
  static void screenshot(QWidget *widget, const QString &name) {
    const auto path = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!path.isEmpty()) { QDir().mkpath(path); widget->grab().save(QDir(path).filePath(name)); }
  }
private slots:
  void initTestCase() {
    mOriginalEnabled = Settings::instance()->value(Setting::Id::ReplaceBranchNameSpaces, false);
    mOriginalReplacement = Settings::instance()->value(Setting::Id::BranchNameSpaceReplacement, QString("-"));
  }
  void cleanupTestCase() {
    Settings::instance()->setValue(Setting::Id::ReplaceBranchNameSpaces, mOriginalEnabled);
    Settings::instance()->setValue(Setting::Id::BranchNameSpaceReplacement, mOriginalReplacement);
  }
  void preferencesSaveAndReopen() {
    configure(false);
    {
      SettingsDialog dialog(SettingsDialog::General);
      dialog.show();
      QVERIFY(QTest::qWaitForWindowExposed(&dialog));
      const auto enabled = dialog.findChild<QCheckBox *>("ReplaceBranchNameSpaces");
      const auto replacement = dialog.findChild<QLineEdit *>("BranchNameSpaceReplacement");
      QVERIFY(enabled && replacement);
      QVERIFY(!enabled->isChecked());
      QCOMPARE(replacement->text(), QString("-"));
      QVERIFY(!replacement->isEnabled());
      enabled->setChecked(true);
      QVERIFY(replacement->isEnabled());
      replacement->setText("_");
      QCOMPARE(Settings::instance()->normalizeBranchName("feature one"), QString("feature_one"));
      QCOMPARE(QSettings().value(Setting::key(Setting::Id::ReplaceBranchNameSpaces)).toBool(), true);
      QCOMPARE(QSettings().value(Setting::key(Setting::Id::BranchNameSpaceReplacement)).toString(), QString("_"));
      screenshot(&dialog, "branch-name-settings.png");
    }
    SettingsDialog reopened(SettingsDialog::General);
    const auto enabled = reopened.findChild<QCheckBox *>("ReplaceBranchNameSpaces");
    const auto replacement = reopened.findChild<QLineEdit *>("BranchNameSpaceReplacement");
    QVERIFY(enabled && enabled->isChecked());
    QVERIFY(replacement && replacement->isEnabled());
    QCOMPARE(replacement->text(), QString("_"));
    enabled->setChecked(false);
    QCOMPARE(Settings::instance()->normalizeBranchName(" a  b\t "), QString(" a  b\t "));
  }
  void visibleNamesPreserveCursorAndGitValidation() {
    Fixture fixture;
    configure(false);
    QPointer<NewBranchDialog> dialog = new NewBranchDialog(fixture.repo, fixture.repo->head().target());
    dialog->show();
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    const auto input = dialog->findChild<QLineEdit *>("NewBranchName");
    const auto create = dialog->findChild<QPushButton *>("CreateBranch");
    QVERIFY(input && create);
    input->setText("raw space");
    QCOMPARE(input->text(), QString("raw space"));
    QVERIFY(!create->isEnabled());
    configure(true);
    input->setText("foobar");
    input->setCursorPosition(3);
    input->setFocus();
    QTest::keyClicks(input, " ");
    QCOMPARE(input->text(), QString("foo-bar"));
    QCOMPARE(input->cursorPosition(), 4);
    QVERIFY(create->isEnabled());
    configure(true, "__");
    QTest::keyClicks(input, " ");
    QCOMPARE(input->text(), QString("foo-__bar"));
    QCOMPARE(input->cursorPosition(), 6);
    QCOMPARE(Settings::instance()->normalizeBranchName(" a\tb\nc "), QString("__a\tb\nc__"));
    configure(true, "..");
    input->setText("bad name");
    QCOMPARE(input->text(), QString("bad..name"));
    QVERIFY(!create->isEnabled());
    configure(true);
    input->setText("valid  name");
    QCOMPARE(input->text(), QString("valid--name"));
    QVERIFY(create->isEnabled());
    delete dialog;
  }
  void createAndRenameUseTheVisibleFinalName() {
    Fixture fixture;
    configure(true);
    const auto head = fixture.repo->head().target().id();
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, false);
    view->promptToCreateBranch(fixture.repo->head().target());
    const auto createDialog = view->findChild<NewBranchDialog *>();
    QVERIFY(createDialog);
    const auto input = createDialog->findChild<QLineEdit *>("NewBranchName");
    const auto create = createDialog->findChild<QPushButton *>("CreateBranch");
    QVERIFY(input && create);
    input->setText("feature one");
    QCOMPARE(createDialog->name(), QString("feature-one"));
    QVERIFY(create->isEnabled());
    screenshot(createDialog, "normalized-new-branch.png");
    create->click();
    QTRY_VERIFY(fixture.repo->lookupBranch("feature-one", GIT_BRANCH_LOCAL).isValid());
    QCOMPARE(fixture.repo->lookupBranch("feature-one", GIT_BRANCH_LOCAL).target().id(), head);
    QVERIFY(fixture.repo->lookupBranch("main", GIT_BRANCH_LOCAL).isValid());
    view->promptToRenameBranch(fixture.repo->lookupBranch("feature-one", GIT_BRANCH_LOCAL));
    const auto renameDialog = view->findChild<RenameBranchDialog *>();
    QVERIFY(renameDialog);
    const auto renamed = renameDialog->findChild<QLineEdit *>("RenameBranchName");
    const auto rename = renameDialog->findChild<QPushButton *>("RenameBranch");
    QVERIFY(renamed && rename);
    configure(true, "_");
    renamed->setText("feature renamed");
    QCOMPARE(renameDialog->name(), QString("feature_renamed"));
    QVERIFY(rename->isEnabled());
    rename->click();
    QTRY_VERIFY(fixture.repo->lookupBranch("feature_renamed", GIT_BRANCH_LOCAL).isValid());
    QVERIFY(!fixture.repo->lookupBranch("feature-one", GIT_BRANCH_LOCAL).isValid());
    QCOMPARE(fixture.repo->lookupBranch("feature_renamed", GIT_BRANCH_LOCAL).target().id(), head);
    QCOMPARE(fixture.repo->lookupBranch("main", GIT_BRANCH_LOCAL).target().id(), head);
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void flowOnlyNormalizesNewStartNames() {
    if (qEnvironmentVariableIsEmpty("GIT_MANAGER_GIT_FLOW")) {
      const auto engine = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../tools/git-flow");
      if (QFileInfo(engine).isExecutable()) qputenv("GIT_MANAGER_GIT_FLOW", engine.toUtf8());
    }
    QVERIFY2(!git::GitFlow::version().isEmpty(), "Pinned git-flow-next is required for this naming scenario.");
    Fixture fixture;
    configure(true, "_");
    git::GitFlow flow(fixture.root);
    QSignalSpy initialized(&flow, &git::GitFlow::finished);
    QVERIFY(flow.run(git::GitFlow::initializeArguments(true, "main", {}, {})));
    QVERIFY(initialized.wait(30000));
    QVERIFY(initialized.first().first().toBool());
    QPointer<MainWindow> window = new MainWindow(fixture.repo);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    const auto view = window->currentView();
    Test::refresh(view, false);
    QPointer<GitFlowDialog> dialog = new GitFlowDialog(view);
    dialog->selectOperation("feature", "start");
    dialog->show();
    const auto name = dialog->findChild<QComboBox *>("FlowBranchName");
    const auto operation = dialog->findChild<QComboBox *>("FlowOperation");
    const auto prefix = dialog->findChild<QLineEdit *>("FlowFeaturePrefix");
    const auto run = dialog->findChild<QPushButton *>("RunGitFlow");
    QVERIFY(name && operation && prefix && run);
    const auto configuredPrefix = prefix->text();
    name->setEditText("demo topic");
    QCOMPARE(name->currentText(), QString("demo_topic"));
    QCOMPARE(prefix->text(), configuredPrefix);
    screenshot(dialog, "normalized-flow-start.png");
    run->click();
    QTRY_COMPARE_WITH_TIMEOUT(git(fixture.root, {"branch", "--show-current"}), (configuredPrefix + "demo_topic").toUtf8(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(run->isEnabled(), 30000);
    operation->setCurrentIndex(operation->findData("finish"));
    name->setEditText(" existing ref ");
    QCOMPARE(name->currentText(), QString(" existing ref "));
    QCOMPARE(prefix->text(), configuredPrefix);
    dialog->close();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestBranchNaming)
#include "BranchNaming.moc"
