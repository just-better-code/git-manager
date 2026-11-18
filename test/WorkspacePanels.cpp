// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "ui/MenuBar.h"
#include "ui/CommitEditor.h"
#include "ui/DetailView.h"
#include "ui/TabWidget.h"
#include "git/Config.h"
#include "log/LogView.h"
#include "log/LogEntry.h"
#include "log/LogModel.h"
#include "log/LogDelegate.h"
#include <QAction>
#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSplitter>
#include <QTextEdit>
#include <QStyleOptionViewItem>
#include <QLayout>
#include <QDebug>
#include <QTreeView>

class TestWorkspacePanels : public QObject {
  Q_OBJECT
  static QByteArray git(const QString &path, const QStringList &args) {
    QProcess process; process.start("git", QStringList{"-C", path} + args);
    if (!process.waitForFinished(30000) || process.exitCode()) qFatal("Fixture Git: %s", process.readAllStandardError().constData());
    return process.readAllStandardOutput().trimmed();
  }
  static void write(const QString &path, const QByteArray &bytes) {
    QFile file(path); if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Fixture write failed");
  }
  static QByteArray read(const QString &path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) qFatal("Fixture read failed"); return file.readAll();
  }
  static git::Repository prepare(const QString &path) {
    git(path, {"init", "--initial-branch=main"});
    git(path, {"config", "user.name", "Panel Fixture"}); git(path, {"config", "user.email", "panels@example.invalid"});
    git(path, {"config", "commit.gpgsign", "false"}); git(path, {"config", "core.hooksPath", QDir(path).filePath("no-hooks")});
    write(QDir(path).filePath("file.txt"), "base\n"); git(path, {"add", "file.txt"}); git(path, {"commit", "-m", "Initial"});
    write(QDir(path).filePath("file.txt"), "staged\n"); git(path, {"add", "file.txt"});
    write(QDir(path).filePath("file.txt"), "working\n"); write(QDir(path).filePath("untracked.bin"), QByteArray("draft\0\r\n", 8));
    auto repository = git::Repository::open(path); repository.appConfig().setValue("autofetch.enable", false);
    return repository;
  }
  static void trigger(MainWindow *window, const QString &id) {
    auto action = window->findChild<QAction *>("command." + id);
    if (!action || !action->isEnabled()) qFatal("Panel action unavailable: %s", qPrintable(id));
    action->trigger();
  }
  static bool focused(QWidget *root) {
    auto focus = QApplication::focusWidget(); return focus && (focus == root || root->isAncestorOf(focus));
  }
  static void screenshot(QWidget *widget, const QString &name) {
    const auto directory = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!directory.isEmpty()) { QDir().mkpath(directory); widget->grab().save(QDir(directory).filePath(name)); }
  }
  static void perspectives() {
    QTest::addColumn<int>("perspective");
    QTest::newRow("Main") << int(RepoView::WorkingTreeLayout);
    QTest::newRow("History") << int(RepoView::HistoryLayout);
  }
private slots:
  void commitAndStatusRefreshKeepLiveGeometry_data() { perspectives(); }
  void commitAndStatusRefreshKeepLiveGeometry() {
    QFETCH(int, perspective);
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository);
    window->resize(1500, 960); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto repo = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    repo->setWorkspaceLayout(RepoView::WorkspaceLayout(perspective));
    window->resetPerspective();
    auto outer = qobject_cast<QSplitter *>(window->centralWidget());
    auto navigation = window->findChild<QSplitter *>("RepositoryNavigation");
    auto details = repo->findChild<QSplitter *>("WorkspaceDetailsSplitter");
    auto files = repo->panelWidget(RepoView::FilesPanel);
    auto fileSplitter = files ? files->findChild<QSplitter *>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
    QVERIFY(outer && navigation && details && fileSplitter);
    outer->setSizes({290, 1200});
    navigation->setSizes({350, 570});
    repo->setSizes(perspective == RepoView::WorkingTreeLayout
        ? QList<int>{250, 360, 250, 0} : QList<int>{480, 350, 0});
    if (perspective == RepoView::HistoryLayout) details->setSizes({740, 450});
    QCoreApplication::processEvents();
    const auto windowSize = window->size();
    const auto outerSizes = outer->sizes(), navigationSizes = navigation->sizes();
    const auto rootSizes = repo->sizes(), detailSizes = details->sizes();
    const auto fileSizes = fileSplitter->sizes();
    QVERIFY(rootSizes.first() > 0);
    QVERIFY(rootSizes.last() == 0);
    const auto head = git(directory.path(), {"rev-parse", "HEAD"});

    QSignalSpy status(repo, &RepoView::statusChanged);
    QVERIFY(repo->commit(QStringLiteral("Panel geometry")));
    QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    QVERIFY(git(directory.path(), {"rev-parse", "HEAD"}) != head);
    QCoreApplication::processEvents();
    QCOMPARE(window->size(), windowSize);
    QCOMPARE(outer->sizes(), outerSizes);
    QCOMPARE(navigation->sizes(), navigationSizes);
    QCOMPARE(repo->sizes(), rootSizes);
    QCOMPARE(details->sizes(), detailSizes);
    QCOMPARE(fileSplitter->sizes(), fileSizes);

    auto errorLog = repo->addLogEntry("Fixture operation", "Geometry error");
    errorLog->setErrorDialogHandled();
    errorLog->addEntry(LogEntry::Error, "Fixture failure");
    QCoreApplication::processEvents();
    QCOMPARE(window->size(), windowSize);
    QCOMPARE(outer->sizes(), outerSizes);
    QCOMPARE(navigation->sizes(), navigationSizes);
    QCOMPARE(repo->sizes(), rootSizes);
    QCOMPARE(details->sizes(), detailSizes);
    QCOMPARE(fileSplitter->sizes(), fileSizes);

    status.clear();
    repo->refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    QCoreApplication::processEvents();
    QCOMPARE(window->size(), windowSize);
    QCOMPARE(outer->sizes(), outerSizes);
    QCOMPARE(navigation->sizes(), navigationSizes);
    QCOMPARE(repo->sizes(), rootSizes);
    QCOMPARE(details->sizes(), detailSizes);
    QCOMPARE(fileSplitter->sizes(), fileSizes);
  }
  void hideAndFocusRestore_data() { perspectives(); }
  void hideAndFocusRestore() {
    QFETCH(int, perspective);
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto repo = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    repo->setWorkspaceLayout(RepoView::WorkspaceLayout(perspective)); window->resetPerspective();
    const QList<QPair<QString, QWidget *>> panels{
        {"Repositories", window->findChild<QWidget *>("RepositoriesPanel")},
        {"Branches", repo->panelWidget(RepoView::BranchesPanel)}, {"Files", repo->panelWidget(RepoView::FilesPanel)},
        {"Changes", repo->panelWidget(RepoView::ChangesPanel)}, {"Journal", repo->panelWidget(RepoView::JournalPanel)},
        {"Output", repo->panelWidget(RepoView::OutputPanel)}};
    for (const auto &panel : panels) {
      trigger(window, "focus" + panel.first); QTRY_VERIFY(focused(panel.second));
      auto details = repo->findChild<DetailView *>(); QVERIFY(details);
      auto metadata = details->findChild<QWidget *>("HistoricalCommitDetails"); QVERIFY(metadata);
      if (panel.first == "Files") { repo->selectFirstCommit(); QTRY_VERIFY(metadata->isHidden()); }
      auto expanding = repo->panelWidget(perspective == RepoView::WorkingTreeLayout ? RepoView::ChangesPanel : RepoView::JournalPanel);
      const auto previousSpace = perspective == RepoView::WorkingTreeLayout ? expanding->height() : expanding->width();
      const auto releasedSpace = perspective == RepoView::WorkingTreeLayout ? details->height() : details->width();
      if (panel.first == "Changes") { window->setPanelMaximized(true); QVERIFY(window->isPanelMaximized()); }
      QVERIFY(window->canHideView()); trigger(window, "hideView");
      QVERIFY(!window->isPanelMaximized()); QVERIFY(panel.second->isHidden());
      if (panel.first == "Files") {
        QTRY_VERIFY(details->isHidden());
        if (perspective == RepoView::WorkingTreeLayout) {
          QTRY_VERIFY(repo->findChild<QSplitter *>("WorkspaceDetailsSplitter")->isHidden());
          QTRY_VERIFY(expanding->height() > previousSpace + qMax(1, releasedSpace / 4));
        } else {
          QTRY_VERIFY(expanding->width() > previousSpace + qMax(1, releasedSpace / 2));
          repo->selectCommit(repository.head().target(), "file.txt");
          QTRY_VERIFY(metadata->isVisible()); QTRY_VERIFY(details->isVisible());
          QVERIFY(panel.second->isHidden());
        }
      }
      trigger(window, "focus" + panel.first); QTRY_VERIFY(focused(panel.second));
      QTRY_VERIFY(panel.second->isVisible() && panel.second->width() > 0 && panel.second->height() > 0);
    }
    trigger(window, "focusChanges"); trigger(window, "hideView");
    const auto other = perspective == RepoView::WorkingTreeLayout ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout;
    repo->setWorkspaceLayout(other); QVERIFY(!repo->panelWidget(RepoView::ChangesPanel)->isHidden());
    repo->setWorkspaceLayout(RepoView::WorkspaceLayout(perspective)); QVERIFY(repo->panelWidget(RepoView::ChangesPanel)->isHidden());
    auto files = repo->panelWidget(RepoView::FilesPanel);
    auto inner = files->findChild<QSplitter *>(QString(), Qt::FindDirectChildrenOnly);
    auto details = repo->findChild<DetailView *>();
    QVERIFY(inner && files->layout() && details && details->layout());
    const auto describe = [](const QRect &rect) {
      return QString("(%1,%2 %3x%4)").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
    };
    const auto geometryDiagnostic = [&] {
      return QString("Files inner splitter %1; Files layout %2; Files geometry %3; Details layout %4; Details geometry %5; root sizes %6")
          .arg(describe(inner->geometry()), describe(files->layout()->contentsRect()), describe(files->geometry()),
               describe(details->layout()->contentsRect()), describe(details->geometry()),
               [&] { QStringList values; for (int size : repo->sizes()) values << QString::number(size); return values.join(','); }());
    };
    const auto changesIndex = repo->indexOf(repo->panelWidget(RepoView::ChangesPanel));
    QVERIFY(changesIndex >= 0);
    QTRY_VERIFY2_WITH_TIMEOUT(repo->sizes().value(changesIndex) == 0, qPrintable(geometryDiagnostic()), 5000);
    const auto rootCovered = [&] {
      int bottom = 0;
      for (int index = 0; index < repo->count(); ++index) {
        auto child = repo->widget(index);
        if (child->isHidden() || child->height() <= 0) continue;
        if (child->y() < bottom || child->y() - bottom > repo->handleWidth()) return false;
        bottom = child->geometry().bottom() + 1;
      }
      return qAbs(bottom - repo->contentsRect().bottom() - 1) <= repo->handleWidth();
    };
    QTRY_VERIFY2_WITH_TIMEOUT(rootCovered(), qPrintable(geometryDiagnostic()), 5000);
    if (auto notice = files->findChild<QWidget *>("FileInventoryNotice"))
      QTRY_VERIFY2_WITH_TIMEOUT(notice->isHidden(), qPrintable(geometryDiagnostic()), 5000);
    QTRY_VERIFY2_WITH_TIMEOUT(inner->geometry() == files->layout()->contentsRect(), qPrintable(geometryDiagnostic()), 5000);
    if (perspective == RepoView::WorkingTreeLayout)
      QTRY_VERIFY2_WITH_TIMEOUT(files->geometry() == details->layout()->contentsRect(), qPrintable(geometryDiagnostic()), 5000);
    if (!qEnvironmentVariableIsEmpty("GIT_MANAGER_PANEL_GEOMETRY")) {
      const auto dump = [&](QWidget *widget, const QString &label) {
        if (!widget) return;
        const auto policy = widget->sizePolicy();
        qInfo().noquote() << "PanelGeometry" << perspective << label
            << widget->metaObject()->className() << widget->objectName()
            << "rect" << widget->geometry() << "inWindow" << widget->mapTo(window, QPoint())
            << "hidden" << widget->isHidden() << "visible" << widget->isVisible()
            << "min" << widget->minimumSize() << "minHint" << widget->minimumSizeHint()
            << "max" << widget->maximumSize() << "hint" << widget->sizeHint()
            << "policy" << int(policy.horizontalPolicy()) << int(policy.verticalPolicy())
            << "stretch" << policy.horizontalStretch() << policy.verticalStretch();
        if (auto splitter = qobject_cast<QSplitter *>(widget))
          qInfo() << "PanelGeometry splitter" << splitter << "orientation" << splitter->orientation()
                  << "sizes" << splitter->sizes() << "count" << splitter->count() << "handleWidth" << splitter->handleWidth();
        if (widget->layout()) qInfo() << "PanelGeometry layout" << widget->layout()->metaObject()->className()
                                    << widget->layout()->contentsRect() << "constraint" << widget->layout()->sizeConstraint();
      };
      for (auto ancestor = files; ancestor; ancestor = ancestor->parentWidget()) {
        dump(ancestor, "Files ancestor"); if (ancestor == repo) break;
      }
      for (int index = 0; index < repo->count(); ++index) dump(repo->widget(index), "Repo child " + QString::number(index));
      for (auto widget : files->findChildren<QWidget *>()) {
        if (auto splitter = qobject_cast<QSplitter *>(widget)) {
          dump(splitter, "Files internal splitter");
          for (int index = 0; index < splitter->count(); ++index) dump(splitter->widget(index), "Files splitter child " + QString::number(index));
        } else if (auto tree = qobject_cast<QTreeView *>(widget)) {
          dump(tree, "Files tree"); dump(tree->viewport(), "Files tree viewport");
        }
      }
    }
    screenshot(window, QString("hidden-changes-%1.png").arg(perspective));
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(window.isNull());
    window = new MainWindow(repository); window->show(); repo = window->currentView();
    QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    QCOMPARE(int(repo->workspaceLayout()), perspective); QVERIFY(repo->panelWidget(RepoView::ChangesPanel)->isHidden());
    trigger(window, "focusChanges"); QTRY_VERIFY(focused(repo->panelWidget(RepoView::ChangesPanel)));
    window->resetPerspective(); QVERIFY(!repo->panelWidget(RepoView::ChangesPanel)->isHidden());
  }
  void detachedOutputRetainsNativeModelAndDraft_data() { perspectives(); }
  void inactiveOutputAttachClearsTheOwningHiddenFlag() {
    QTemporaryDir firstDirectory, secondDirectory;
    auto first = prepare(firstDirectory.path()), second = prepare(secondDirectory.path());
    QPointer<MainWindow> window = new MainWindow(first); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto owner = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!owner->isLoading(), 15000);
    owner->setWorkspaceLayout(RepoView::WorkingTreeLayout); window->resetPerspective();
    trigger(window, "focusOutput"); trigger(window, "hideView");
    QVERIFY(owner->panelWidget(RepoView::OutputPanel)->isHidden());
    trigger(window, "outputWindow");
    QPointer<QDialog> detached = window->findChild<QDialog *>("OutputWindow"); QVERIFY(detached);
    auto other = window->addTab(second); QTRY_VERIFY_WITH_TIMEOUT(!other->isLoading(), 15000);
    QCOMPARE(window->currentView(), other);
    auto captured = detached->findChild<LogView *>("DetachedOutputView"); QVERIFY(captured);
    auto entry = owner->addLogEntry("Still belongs to repository A", "Captured output");
    QVERIFY(static_cast<LogModel *>(captured->model())->index(entry).isValid());
    detached->findChild<QPushButton *>("AttachOutput")->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(detached.isNull());
    QCOMPARE(window->currentView(), other);
    window->tabWidget()->setCurrentIndex(0);
    QTRY_COMPARE(window->currentView(), owner);
    auto embedded = owner->panelWidget(RepoView::OutputPanel);
    QTRY_VERIFY(embedded->isVisible() && embedded->height() > 0);
    QVERIFY(owner->isLogVisible()); QVERIFY(!embedded->property("workspacePanelHidden").toBool());
    QVERIFY(!QSettings().value("workspace/0/hiddenPanels").toStringList().contains("output"));
    window->activateWindow(); window->setFocus(); QTRY_VERIFY(window->isActiveWindow());
    trigger(window, "focusOutput"); QTRY_VERIFY(focused(embedded));
    QCOMPARE(owner->count(), 4);
  }
  void detachedOutputRetainsNativeModelAndDraft() {
    QFETCH(int, perspective);
    QTemporaryDir directory; auto repository = prepare(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    auto repo = window->currentView(); QTRY_VERIFY_WITH_TIMEOUT(!repo->isLoading(), 15000);
    repo->setWorkspaceLayout(RepoView::WorkspaceLayout(perspective)); window->resetPerspective();
    repo->commit();
    auto draftDialog = repo->findChild<QDialog *>("WorkspaceCommitDialog"); QVERIFY(draftDialog);
    auto draft = repo->findChild<QTextEdit *>("MessageEditor"); QVERIFY(draft);
    draft->setPlainText("Preserve my editable draft"); draftDialog->findChild<QPushButton *>("CancelCommit")->click();
    window->activateWindow(); window->setFocus();
    const auto head = git(directory.path(), {"rev-parse", "HEAD"});
    const auto index = read(repository.dir().filePath("index")), working = read(QDir(directory.path()).filePath("file.txt"));
    const auto untracked = read(QDir(directory.path()).filePath("untracked.bin"));
    auto embedded = qobject_cast<LogView *>(repo->panelWidget(RepoView::OutputPanel)); QVERIFY(embedded);
    QPointer<QAbstractItemModel> nativeModel = embedded->model();
    auto before = repo->addLogEntry("Before detach", "Output fixture");
    trigger(window, "outputWindow"); QVERIFY(window->isOutputDetached());
    QPointer<QDialog> detached = window->findChild<QDialog *>("OutputWindow"); QVERIFY(detached);
    auto output = detached->findChild<LogView *>("DetachedOutputView"); QVERIFY(output);
    QCOMPARE(output->model(), nativeModel.data()); QCOMPARE(embedded->model(), nativeModel.data());
    QVERIFY(embedded->isHidden()); QCOMPARE(repo->count(), perspective == RepoView::WorkingTreeLayout ? 4 : 3);
    auto after = repo->addLogEntry("After detach", "Live output");
    auto native = static_cast<LogModel *>(nativeModel.data());
    QVERIFY(native->index(before).isValid()); QTRY_VERIFY(native->index(after).isValid());
    after->setText("Updated while detached"); QVERIFY(native->index(after).data().toString().contains("Updated while detached"));
    const auto selected = native->index(after);
    output->selectionModel()->select(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    output->copy(); QVERIFY(QApplication::clipboard()->text().contains("Updated while detached"));
    QSignalSpy cancel(embedded, &LogView::operationCanceled);
    after->setBusy(true); output->scrollTo(selected);
    QTRY_VERIFY(!output->visualRect(selected).isEmpty());
    QStyleOptionViewItem option; option.initFrom(output); option.widget = output; option.rect = output->visualRect(selected);
    auto delegate = static_cast<LogDelegate *>(output->itemDelegate());
    const auto cancelPosition = delegate->decorationRect(option, selected).center();
    QTest::mouseClick(output->viewport(), Qt::LeftButton, Qt::NoModifier, cancelPosition);
    QCOMPARE(cancel.size(), 1); QCOMPARE(cancel.first().first().value<QModelIndex>(), selected); after->setBusy(false);
    repo->setWorkspaceLayout(otherLayout(perspective));
    QCOMPARE(repo->count(), perspective == RepoView::WorkingTreeLayout ? 3 : 4); QVERIFY(window->isOutputDetached()); QVERIFY(embedded->isHidden());
    trigger(window, "focusOutput"); QTRY_VERIFY(focused(output));
    screenshot(detached, QString("output-window-%1.png").arg(perspective));
    screenshot(window, QString("output-detached-workspace-%1.png").arg(perspective));
    detached->findChild<QPushButton *>("AttachOutput")->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(detached.isNull()); QVERIFY(!window->isOutputDetached());
    QCOMPARE(embedded->model(), nativeModel.data()); QVERIFY(native->index(before).isValid()); QVERIFY(native->index(after).isValid());
    window->activateWindow(); window->setFocus(); QTRY_VERIFY(window->isActiveWindow());
    trigger(window, "focusOutput"); QTRY_VERIFY(focused(embedded));
    QCOMPARE(draft->toPlainText(), QString("Preserve my editable draft")); QVERIFY(!draftDialog->isVisible());
    QCOMPARE(git(directory.path(), {"rev-parse", "HEAD"}), head); QCOMPARE(read(repository.dir().filePath("index")), index);
    QCOMPARE(read(QDir(directory.path()).filePath("file.txt")), working); QCOMPARE(read(QDir(directory.path()).filePath("untracked.bin")), untracked);
    trigger(window, "outputWindow"); detached = window->findChild<QDialog *>("OutputWindow"); QVERIFY(detached);
    detached->resize(620, 280); QTRY_COMPARE(detached->size(), QSize(620, 280));
    const auto outputSize = detached->size();
    QVERIFY(window->close()); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(window.isNull()); QVERIFY(detached.isNull()); QVERIFY(nativeModel.isNull());
    window = new MainWindow(repository); window->show(); repo = window->currentView();
    QTRY_VERIFY(window->isOutputDetached());
    detached = window->findChild<QDialog *>("OutputWindow"); QVERIFY(detached);
    QTRY_COMPARE(detached->size(), outputSize);
    output = detached->findChild<LogView *>("DetachedOutputView"); QVERIFY(output);
    auto fresh = repo->addLogEntry("Reopened repository output", "Fresh output");
    QVERIFY(static_cast<LogModel *>(output->model())->index(fresh).isValid());
    trigger(window, "attachOutput"); QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); QVERIFY(detached.isNull());
    QCOMPARE(repo->count(), perspective == RepoView::WorkingTreeLayout ? 3 : 4);
  }
private:
  static RepoView::WorkspaceLayout otherLayout(int layout) {
    return layout == RepoView::WorkingTreeLayout ? RepoView::HistoryLayout : RepoView::WorkingTreeLayout;
  }
};
TEST_MAIN(TestWorkspacePanels)
#include "WorkspacePanels.moc"
