// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "Test.h"
#include "editor/DiffChecks.h"
#include "editor/TextEditor.h"
#include "dialogs/DiffPanel.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/ConfigDialog.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include <QCheckBox>
#include <QFile>
#include <QProcess>
#include <QSpinBox>
#include <QToolBar>
#include <QScopeGuard>
#include <QGroupBox>
#include <QAction>

class TestDiffChecks : public QObject {
  Q_OBJECT
private slots:
  void trailingChecksOnlyAdditionsAndFixesByteRanges() {
    TextEditor editor;
    const auto source = QString::fromUtf8("context  \r\nremoved \t\r\nдодано \t\r\n\t  \r\n");
    editor.load("fixture.txt", source);
    editor.markerAdd(0, TextEditor::Context); editor.markerAdd(1, TextEditor::Deletion);
    editor.markerAdd(2, TextEditor::Addition); editor.markerAdd(3, TextEditor::Addition);
    DiffChecks::apply(&editor, {});
    QVERIFY(editor.diagnostics(0).isEmpty()); QVERIFY(editor.diagnostics(1).isEmpty());
    QCOMPARE(editor.diagnostics(2).size(), 1); QCOMPARE(editor.diagnostics(3).size(), 1);
    const auto diagnostic = editor.diagnostics(2).first();
    QCOMPARE(diagnostic.range.pos, QString::fromUtf8("додано").toUtf8().size()); QCOMPARE(diagnostic.range.len, 2);
    QVERIFY(!diagnostic.replacement.isNull()); QVERIFY(diagnostic.replacement.isEmpty());
    QCOMPARE(editor.get_text_range(0, editor.textLength()), source.toUtf8());
    editor.setReadOnly(false);
    const auto start = editor.positionFromLine(2) + diagnostic.range.pos;
    editor.setSelectionStart(start); editor.setSelectionEnd(start + diagnostic.range.len);
    editor.replaceSel(diagnostic.replacement.toUtf8().constData());
    QCOMPARE(editor.getLine(2), QString::fromUtf8("додано\r\n").toUtf8());
    TextEditor blank;
    blank.load("fixture.txt", " \t\n"); blank.markerAdd(0, TextEditor::Addition);
    DiffChecks::Options options; options.ignoreBlank = true;
    DiffChecks::apply(&blank, options); QVERIFY(blank.diagnostics(0).isEmpty());
  }
  void tabsAndLengthUseScintillaColumnsWithUnicode() {
    TextEditor editor;
    editor.load("fixture.txt", QString::fromUtf8("\tαβ\t tail\r\n")); editor.setTabWidth(4);
    editor.markerAdd(0, TextEditor::Addition);
    DiffChecks::Options options; options.trailing.enabled = false; options.tabs.enabled = true;
    options.soft.enabled = options.hard.enabled = true; options.softLimit = 5; options.hardLimit = 8;
    const auto original = editor.getLine(0);
    DiffChecks::apply(&editor, options);
    QCOMPARE(editor.diagnostics(0).size(), 2);
    const auto tabs = editor.diagnostics(0).first(), length = editor.diagnostics(0).last();
    QCOMPARE(tabs.range.pos, 0); QCOMPARE(tabs.range.len, 1); QCOMPARE(tabs.replacement, QString("    "));
    QCOMPARE(length.kind, TextEditor::Error); QVERIFY(length.replacement.isNull());
    QCOMPARE(original.mid(length.range.pos, length.range.len), QByteArray(" tail"));
    QCOMPARE(editor.getLine(0), original);
    TextEditor everywhere;
    everywhere.load("fixture.txt", QString::fromUtf8("α\tβ\n")); everywhere.markerAdd(0, TextEditor::Addition);
    options.indentationOnly = false; options.soft.enabled = options.hard.enabled = false;
    DiffChecks::apply(&everywhere, options); QCOMPARE(everywhere.diagnostics(0).size(), 1);
    QCOMPARE(everywhere.diagnostics(0).first().replacement, QString::fromUtf8("α    β"));
  }
  void nativeOptionsRetainLegacyPreferencesAndRemovePluginPages() {
    QTemporaryDir directory;
    QProcess init; init.start("git", {"-C", directory.path(), "init", "--initial-branch=main"});
    QVERIFY(init.waitForFinished()); QCOMPARE(init.exitCode(), 0);
    auto repository = git::Repository::open(directory.path());
    auto config = repository.appConfig();
    config.setValue("plugins.Whitespace.trailing.enabled", false);
    config.setValue("plugins.Whitespace.tabs.enabled", true);
    config.setValue("plugins.Whitespace.tabs", 2);
    config.setValue("plugins.Line Length.soft.enabled", true);
    config.setValue("plugins.Line Length.soft", 100);
    config.setValue("plugins.Line Length.hard", 120);
    config.setValue("plugins.Line Length.soft.kind", int(TextEditor::Note));
    auto options = DiffChecks::options(config);
    QVERIFY(!options.trailing.enabled && options.tabs.enabled && !options.indentationOnly && options.soft.enabled);
    QCOMPARE(options.softLimit, 100); QCOMPARE(options.hardLimit, 120); QCOMPARE(options.soft.kind, DiffChecks::Note);
    {
      DiffPanel panel(repository);
      auto trailing = panel.findChild<QCheckBox *>("CheckTrailingWhitespace");
      auto soft = panel.findChild<QSpinBox *>("CheckSoftLineLengthLimit"); QVERIFY(trailing && soft);
      QVERIFY(!trailing->isChecked()); QCOMPARE(soft->value(), 100);
      trailing->setChecked(true); soft->setValue(90);
    }
    options = DiffChecks::options(repository.appConfig()); QVERIFY(options.trailing.enabled); QCOMPARE(options.softLimit, 90);
    QVERIFY(!config.value<bool>("plugins.Whitespace.trailing.enabled", true)); // Native choice does not rewrite the legacy preference.
    DiffPanel reopened(repository);
    QVERIFY(reopened.findChild<QCheckBox *>("CheckTrailingWhitespace")->isChecked());
    QCOMPARE(reopened.findChild<QSpinBox *>("CheckSoftLineLengthLimit")->value(), 90);
    SettingsDialog settings(SettingsDialog::Diff);
    QVERIFY(settings.findChild<QGroupBox *>("NativeDiffChecks"));
    for (auto toolbar : settings.findChildren<QToolBar *>()) for (auto action : toolbar->actions()) QVERIFY(action->text() != "Plugins");
    QPointer<MainWindow> window = new MainWindow(repository);
    const auto cleanup = qScopeGuard([&] { if (window) delete window; });
    ConfigDialog local(window->currentView(), ConfigDialog::Diff);
    for (auto toolbar : local.findChildren<QToolBar *>()) for (auto action : toolbar->actions()) QVERIFY(action->text() != "Plugins");
  }
};
TEST_MAIN(TestDiffChecks)
#include "DiffChecks.moc"
