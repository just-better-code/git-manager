// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "dialogs/AboutDialog.h"
#include "ui/GitFlowDialog.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QAction>
#include <QComboBox>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSvgRenderer>
#include <QToolButton>

class TestCommandIcons : public QObject {
  Q_OBJECT
  static QStringList names() {
    return {"stage", "unstage", "history", "merge", "rebase", "amend",
        "flow-start", "flow-update", "flow-finish", "flow-publish", "flow-track",
        "flow-configure", "flow-continue", "flow-abort", "flow-recovery"};
  }
  static QImage render(const QIcon &icon, qreal dpr = 1, QIcon::Mode mode = QIcon::Normal) {
    return icon.pixmap(QSize(24, 24), dpr, mode).toImage().convertToFormat(QImage::Format_ARGB32);
  }
private slots:
  void vectorsFollowPaletteAndDeviceRatio() {
    const auto original = QApplication::palette();
    const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
    QImage sheet(1080, 570, QImage::Format_ARGB32); sheet.fill(Qt::white);
    QPainter painter(&sheet);
    const auto icons = names();
    for (int theme = 0; theme < 2; ++theme) {
      QPalette palette = original;
      palette.setColor(QPalette::Active, QPalette::WindowText, theme ? QColor("#e5e7eb") : QColor("#20252b"));
      palette.setColor(QPalette::Active, QPalette::HighlightedText, theme ? QColor("#ffffff") : QColor("#ffffff"));
      palette.setColor(QPalette::Disabled, QPalette::WindowText, theme ? QColor("#737982") : QColor("#9ca3ab"));
      QApplication::setPalette(palette);
      for (int row = 0; row < 3; ++row) {
        const qreal dpr = row == 0 ? 1 : row == 1 ? 1.5 : 2;
        for (int column = 0; column < icons.size(); ++column) {
          const auto name = "command-" + icons[column];
          QFile svg(":/lucide/" + name + ".svg"); QVERIFY(svg.open(QIODevice::ReadOnly));
          const auto bytes = svg.readAll();
          QSvgRenderer renderer(bytes); QVERIFY(renderer.isValid()); QCOMPARE(renderer.viewBox(), QRect(0, 0, 24, 24));
          QVERIFY(bytes.contains("stroke-width=\"2\"")); QVERIFY(bytes.contains("currentColor"));
          const auto icon = Icons::get(name); QVERIFY(!icon.isNull());
          for (const auto mode : {QIcon::Normal, QIcon::Disabled, QIcon::Selected}) {
            const auto pixels = render(icon, dpr, mode); QCOMPARE(pixels.size(), QSize(qRound(24 * dpr), qRound(24 * dpr)));
            const auto expected = palette.color(mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
                mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::WindowText);
            int ink = 0;
            for (int y = 0; y < pixels.height(); ++y) for (int x = 0; x < pixels.width(); ++x) {
              const auto color = pixels.pixelColor(x, y);
              if (color.alpha() > 240) {
                ++ink;
                // Qt's premultiplied antialiasing can round a channel by one.
                QVERIFY(qAbs(color.red() - expected.red()) <= 1);
                QVERIFY(qAbs(color.green() - expected.green()) <= 1);
                QVERIFY(qAbs(color.blue() - expected.blue()) <= 1);
              }
            }
            QVERIFY(ink > 0);
          }
          const QRect cell(column * 72, (theme * 3 + row) * 95, 72, 95);
          painter.fillRect(cell, theme ? QColor("#22262d") : QColor("#f7f8fa"));
          painter.setPen(palette.color(QPalette::WindowText));
          painter.drawPixmap(cell.x() + 24, cell.y() + 8, icon.pixmap(QSize(24, 24), dpr));
          painter.setFont(QFont("Sans", 8));
          painter.drawText(cell.adjusted(2, 36, -2, -2), Qt::AlignHCenter | Qt::TextWordWrap,
              icons[column] + "\nDPR " + QString::number(dpr));
        }
      }
    }
    painter.end();
    const auto directory = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!directory.isEmpty()) { QDir().mkpath(directory); QVERIFY(sheet.save(QDir(directory).filePath("command-icons-light-dark.png"))); }
    auto sameIcon = Icons::get("command-stage");
    QApplication::setPalette(original); const auto before = render(sameIcon);
    auto changed = original; changed.setColor(QPalette::WindowText, QColor("#813dd0"));
    QApplication::setPalette(changed); QVERIFY(render(sameIcon) != before);
    QSet<QByteArray> distinct;
    for (const auto &name : names()) {
      const auto pixels = render(Icons::get("command-" + name));
      distinct.insert(QByteArray(reinterpret_cast<const char *>(pixels.constBits()), pixels.sizeInBytes()));
    }
    QCOMPARE(distinct.size(), names().size());
  }
  void commandAndFlowControlsUseApprovedGlyphs() {
    QTemporaryDir directory;
    QProcess init; init.start("git", {"-C", directory.path(), "init", "--initial-branch=main"});
    QVERIFY(init.waitForFinished()); QCOMPARE(init.exitCode(), 0);
    auto repository = git::Repository::open(directory.path());
    QPointer<MainWindow> window = new MainWindow(repository); window->show();
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    const QMap<QString, QString> expected{{"stage", "stage"}, {"stageAll", "stage"}, {"unstage", "unstage"},
        {"unstageAll", "unstage"}, {"merge", "merge"}, {"rebase", "rebase"}, {"amend", "amend"}};
    for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
      QAction *found = nullptr;
      for (auto action : window->findChildren<QAction *>())
        if (action->property("toolbarCommandId").toString() == it.key()) { found = action; break; }
      QVERIFY2(found, qPrintable(it.key()));
      QCOMPARE(render(found->icon()), render(Icons::get("command-" + it.value())));
    }
    auto history = window->findChild<QAction *>("command.history"); QVERIFY(history);
    QCOMPARE(render(history->icon()), render(Icons::get("command-history")));
    auto dialog = new GitFlowDialog(window->currentView());
    auto operations = dialog->findChild<QComboBox *>("FlowOperation"); QVERIFY(operations);
    for (const auto &operation : {"start", "finish", "update", "publish", "track"}) {
      const auto index = operations->findData(operation); QVERIFY(index >= 0);
      QCOMPARE(render(operations->itemIcon(index)), render(Icons::flow(operation)));
    }
    auto next = dialog->findChild<QPushButton *>("ContinueGitFlow");
    auto abort = dialog->findChild<QPushButton *>("AbortGitFlow");
    auto advanced = dialog->findChild<QToolButton *>("AdvancedFlowFinish"); QVERIFY(next && abort && advanced);
    QCOMPARE(render(next->icon()), render(Icons::flow("continue")));
    QCOMPARE(render(abort->icon()), render(Icons::flow("abort")));
    QCOMPARE(render(advanced->icon()), render(Icons::flow("configure")));
    delete dialog;
    const auto directoryShots = qEnvironmentVariable("GIT_MANAGER_SCREENSHOT_DIR");
    if (!directoryShots.isEmpty()) {
      AboutDialog about(window);
      about.setAttribute(Qt::WA_DeleteOnClose, false);
      about.show();
      QVERIFY(QTest::qWaitForWindowExposed(&about));
      QDir().mkpath(directoryShots);
      QVERIFY(about.grab().save(QDir(directoryShots).filePath("about-git-manager.png")));
    }
  }
};
TEST_MAIN(TestCommandIcons)
#include "CommandIcons.moc"
