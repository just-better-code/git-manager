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
#include "ui/ReferenceView.h"
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QFile>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTimer>
#include <QToolButton>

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
  static bool screenshot(QWidget *widget, const QString &name) {
    const auto path = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    return path.isEmpty() || (QDir().mkpath(path) && widget->grab().save(QDir(path).filePath(name)));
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
    QVERIFY(screenshot(dialog, "flow-start-feature-before-geometry.png"));
    const auto name = dialog->findChild<QLineEdit *>("FlowStartName");
    const auto operation = dialog->findChild<QComboBox *>("FlowOperation");
    const auto prefix = dialog->findChild<QLineEdit *>("FlowFeaturePrefix");
    const auto run = dialog->findChild<QPushButton *>("RunGitFlow");
    QVERIFY(name && operation && prefix && run);
    QVERIFY(name->isVisible());
    QVERIFY(!dialog->findChild<QComboBox *>("FlowBranchName")->isVisible());
    QVERIFY(!dialog->findChild<QToolButton *>("AdvancedFlowFinish")->isVisible());
    QCOMPARE(dialog->width(), 300);
    QVERIFY(name->width() >= dialog->width() - 40);
    const auto startPoint = dialog->findChild<QComboBox *>("FlowStartPoint");
    const auto startFetch = dialog->findChild<QComboBox *>("FlowStartFetch");
    QVERIFY(startPoint && startFetch && startPoint->isVisible() && startFetch->isVisible());
    const auto fits = [dialog](QWidget *field) {
      const QRect bounds(field->mapTo(dialog, QPoint(0, 0)), field->size());
      return dialog->contentsRect().contains(bounds);
    };
    QVERIFY(fits(name));
    QVERIFY(fits(startPoint));
    QVERIFY(fits(startFetch));
    const auto configuredPrefix = prefix->text();
    name->setText("demo topic");
    QCOMPARE(name->text(), QString("demo_topic"));
    QCOMPARE(prefix->text(), configuredPrefix);
    QVERIFY(screenshot(dialog, "flow-start-feature-300.png"));
    dialog->resize(520, dialog->height());
    QCOMPARE(dialog->width(), 520);
    QVERIFY(fits(name));
    QVERIFY(fits(startPoint));
    QVERIFY(fits(startFetch));
    QVERIFY(screenshot(dialog, "flow-start-feature-expanded.png"));
    run->click();
    QTRY_COMPARE_WITH_TIMEOUT(git(fixture.root, {"branch", "--show-current"}), (configuredPrefix + "demo_topic").toUtf8(), 30000);
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 30000);
    dialog = new GitFlowDialog(view);
    dialog->selectOperation("feature", "finish");
    dialog->show();
    auto existingName = dialog->findChild<QComboBox *>("FlowBranchName"); QVERIFY(existingName);
    existingName->setEditText(" existing ref ");
    QCOMPARE(existingName->currentText(), QString(" existing ref "));
    QCOMPARE(dialog->findChild<QLineEdit *>("FlowFeaturePrefix")->text(), configuredPrefix);
    dialog->close();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void renameCurrentPreservesTrackingAndStaging() {
    Fixture f;
    configure(false);
    git(f.root, {"branch", "upstream"});
    git(f.root, {"branch", "--set-upstream-to=upstream", "main"});
    QFile file(QDir(f.root).filePath("draft.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("draft\n"); file.close();
    git(f.root, {"add", "draft.txt"});
    const auto tree = git(f.root, {"write-tree"});
    const auto head = git(f.root, {"rev-parse", "HEAD"});
    QPointer<RenameBranchDialog> dialog = new RenameBranchDialog(f.repo, f.repo->head());
    dialog->show(); QVERIFY(QTest::qWaitForWindowExposed(dialog));
    dialog->findChild<QLineEdit *>("RenameBranchName")->setText("feature/renamed-current");
    QTest::mouseClick(dialog->findChild<QPushButton *>("RenameBranch"), Qt::LeftButton);
    QTRY_VERIFY(dialog.isNull() || !dialog->isVisible());
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("feature/renamed-current"));
    QCOMPARE(git(f.root, {"rev-parse", "HEAD"}), head);
    QCOMPARE(git(f.root, {"write-tree"}), tree);
    QCOMPARE(git(f.root, {"rev-parse", "--symbolic-full-name", "@{upstream}"}), QByteArray("refs/heads/upstream"));
    QVERIFY(!f.repo->lookupBranch("main", GIT_BRANCH_LOCAL).isValid());
  }
  void renameFailureRemainsVisible() {
    Fixture f; configure(false);
    QPointer<RenameBranchDialog> dialog = new RenameBranchDialog(f.repo, f.repo->head());
    dialog->show(); QVERIFY(QTest::qWaitForWindowExposed(dialog));
    dialog->findChild<QLineEdit *>("RenameBranchName")->setText("renamed");
    QFile lock(f.repo->dir().filePath("refs/heads/main.lock"));
    QVERIFY(lock.open(QIODevice::WriteOnly)); lock.close();
    QTest::mouseClick(dialog->findChild<QPushButton *>("RenameBranch"), Qt::LeftButton);
    QVERIFY(dialog && dialog->isVisible());
    auto error = dialog->findChild<QLabel *>("RenameBranchError");
    QVERIFY(error && error->isVisible() && !error->text().isEmpty());
    QTRY_VERIFY(dialog->findChild<QMessageBox *>("GitOperationErrorDialog"));
    auto failure = dialog->findChild<QMessageBox *>("GitOperationErrorDialog");
    QVERIFY(failure->isVisible());
    // The common error dialog abbreviates lengthy diagnostics in its summary;
    // retain the complete inline failure in the expanded details.
    QVERIFY(failure->informativeText().contains(MainWindow::summarizeOperationError(error->text())));
    QVERIFY(failure->detailedText().contains(error->text()));
    QVERIFY(failure->detailedText().contains(f.root));
    failure->accept();
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("main"));
    QVERIFY(!f.repo->lookupBranch("renamed", GIT_BRANCH_LOCAL).isValid());
    QVERIFY(lock.remove());
    QTest::mouseClick(dialog->findChild<QPushButton *>("RenameBranch"), Qt::LeftButton);
    QTRY_VERIFY(dialog.isNull() || !dialog->isVisible());
    QCOMPARE(git(f.root, {"branch", "--show-current"}), QByteArray("renamed"));
  }
  void currentBranchContextMenuOpensRename() {
    Fixture f;
    QPointer<MainWindow> window = new MainWindow(f.repo);
    window->show(); QVERIFY(QTest::qWaitForWindowExposed(window));
    Test::refresh(window->currentView(), false);
    ReferenceView *refs = nullptr;
    for (auto candidate : window->findChildren<ReferenceView *>())
      if (!candidate->isPopup() && candidate->isVisible()) { refs = candidate; break; }
    QVERIFY(refs);
    const auto findHead = [&](const auto &self, const QModelIndex &parent) -> QModelIndex {
      for (int row = 0; row < refs->model()->rowCount(parent); ++row) {
        const auto index = refs->model()->index(row, 0, parent);
        const auto ref = index.data(Qt::UserRole).value<git::Reference>();
        if (ref.isValid() && ref.isLocalBranch() && ref.isHead()) return index;
        const auto child = self(self, index); if (child.isValid()) return child;
      }
      return {};
    };
    QTRY_VERIFY(findHead(findHead, {}).isValid());
    const auto index = findHead(findHead, {});
    refs->expandAll(); refs->scrollTo(index);
    bool enabled = false;
    QTimer::singleShot(0, [&] {
      auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) return;
      for (auto action : menu->actions()) if (action->objectName() == "branch.rename") {
        enabled = action->isEnabled(); action->trigger(); break;
      }
      menu->close();
    });
    const auto point = refs->visualRect(index).center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, refs->viewport()->mapToGlobal(point));
    QApplication::sendEvent(refs->viewport(), &event);
    QVERIFY(enabled);
    auto dialog = window->currentView()->findChild<RenameBranchDialog *>();
    QVERIFY(dialog && dialog->isVisible());
    QCOMPARE(dialog->name(), QString("main"));
    delete window;
  }
};
TEST_MAIN(TestBranchNaming)
#include "BranchNaming.moc"
