// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "languages.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QDialog>
#include <QFile>
#include <QMenuBar>
#include <QPushButton>
#include <QTranslator>
#include <algorithm>

class TestLanguages : public QObject {
  Q_OBJECT
private slots:
  void resolvesOnlyAvailableCatalogs() {
    QStringList codes;
    for (auto code : Languages::languages) codes << code;
    QVERIFY(codes.contains("uk"));
    QVERIFY(codes.contains("en"));
    QVERIFY(!codes.contains("ru"));
    QCOMPARE(codes.size(), 3); // two catalogs plus the automatic selection
    QCOMPARE(Languages::resolve({"uk-UA"}), QString("uk"));
    QCOMPARE(Languages::resolve({"en-GB"}), QString("en"));
    QCOMPARE(Languages::resolve({"ru-RU"}), QString("en"));
    QCOMPARE(Languages::resolve({"de-DE", "uk-UA"}), QString("uk"));
    QCOMPARE(Languages::resolve({}), QString("en"));
  }
  void ukrainianCatalogRendersMainAndCommit() {
    QTranslator translator;
    const auto catalog = QDir(QCoreApplication::applicationDirPath()).filePath("../l10n/gittyup_uk.qm");
    QVERIFY2(translator.load(catalog), qPrintable(catalog));
    QCOMPARE(translator.translate("MenuBar", "File"), QString("Файл"));
    QCOMPARE(translator.translate("GitFlowDialog", "Pending Git Flow operation"), QString("Незавершена операція Git Flow"));
    QVERIFY(QApplication::installTranslator(&translator));
    struct RemoveTranslator {
      QTranslator *translator;
      ~RemoveTranslator() { QApplication::removeTranslator(translator); }
    } remove{&translator};
    Test::ScratchRepository repo;
    QVERIFY(Test::forceAdd(repo->workdir().path(), "hello.txt", "hello\n"));
    QFile file(repo->workdir().filePath("hello.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("hello\n"), qint64(6));
    file.close();
    repo->index().read();
    auto window = new MainWindow(repo);
    window->resize(1600, 1000);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto view = window->currentView();
    Test::refresh(view, true);
    const auto menus = window->menuBar()->actions();
    QVERIFY(std::any_of(menus.begin(), menus.end(), [](auto action) { return action->text() == "Файл"; }));
    const auto shots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!shots.isEmpty()) QVERIFY(window->grab().save(QDir(shots).filePath("uk-main.png")));
    view->commit();
    auto dialog = view->findChild<QDialog *>("WorkspaceCommitDialog");
    QTRY_VERIFY(dialog && dialog->isVisible());
    QCOMPARE(dialog->windowTitle(), QString("Коміт"));
    QCOMPARE(dialog->findChild<QPushButton *>("CancelCommit")->text(), QString("Скасувати"));
    if (!shots.isEmpty()) QVERIFY(dialog->grab().save(QDir(shots).filePath("uk-commit.png")));
    dialog->reject();
    window->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
};
TEST_MAIN(TestLanguages)
#include "Languages.moc"
