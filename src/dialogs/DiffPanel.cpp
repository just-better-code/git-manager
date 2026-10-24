//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "DiffPanel.h"
#include "ConfigDialog.h"
#include "conf/Settings.h"
#include "git/Config.h"
#include "ui/MainWindow.h"
#include "ui/RepoView.h"
#include "editor/DiffChecks.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QGroupBox>

DiffPanel::DiffPanel(const git::Repository &repo, QWidget *parent)
    : QWidget(parent),
      mConfig(repo ? repo.gitConfig() : git::Config::global()),
      mChecks(repo ? repo.appConfig() : git::Config::appGlobal()) {
  // diff context
  QSpinBox *context = new QSpinBox(this);
  QLabel *contextLabel = new QLabel(tr("lines"), this);
  QHBoxLayout *contextLayout = new QHBoxLayout;
  contextLayout->addWidget(context);
  contextLayout->addWidget(contextLabel);
  contextLayout->addStretch();
  context->setValue(mConfig.value<int>("diff.context", 3));

  auto contextSignal = QOverload<int>::of(&QSpinBox::valueChanged);
  connect(context, contextSignal, [this](int value) {
    mConfig.setValue("diff.context", value);
    for (MainWindow *window : MainWindow::windows()) {
      for (int i = 0; i < window->count(); ++i)
        window->view(i)->refresh();
    }
  });

  // encoding

  static std::array encodings{
      "Utf8",  "Utf16",   "Utf16LE", "Utf16BE",
      "Utf32", "Utf32LE", "Utf32BE", "Latin1",
  };

  QComboBox *encoding = new QComboBox(this);
  encoding->addItem(tr("System Locale"), -1);
  encoding->insertSeparator(encoding->count());
  for (int i = 0; i < static_cast<int>(encodings.size()); i++) {
    encoding->addItem(encodings[i], i);
  }
  QString name = mConfig.value<QString>("gui.encoding");
  if (!name.isEmpty())
    encoding->setCurrentIndex(encoding->findText(name));

  auto encodingSignal = QOverload<int>::of(&QComboBox::currentIndexChanged);
  connect(encoding, encodingSignal, [this, encoding](int index) {
    if (encoding->itemData(index).toInt() < 0) {
      mConfig.remove("gui.encoding");
    } else {
      mConfig.setValue("gui.encoding", encoding->itemText(index));
    }

    for (MainWindow *window : MainWindow::windows()) {
      for (int i = 0; i < window->count(); ++i)
        window->view(i)->refresh();
    }
  });

  // Wrap lines
  QCheckBox *wrapLines = new QCheckBox(tr("Wrap lines"), this);
  wrapLines->setChecked(Settings::instance()->isTextEditorWrapLines());
  connect(wrapLines, &QCheckBox::toggled, [](bool wrap) {
    Settings::instance()->setTextEditorWrapLines(wrap);
  });

  QFormLayout *layout = new QFormLayout(this);
  layout->addRow(tr("Context lines:"), contextLayout);
  layout->addRow(tr("Wrap lines:"), wrapLines);
  layout->addRow(tr("Character Encoding:"), encoding);

  const auto options = DiffChecks::options(mChecks);
  auto checks = new QGroupBox(tr("Text checks — Unified diff"), this);
  checks->setObjectName("NativeDiffChecks");
  checks->setToolTip(tr("Built-in diagnostics inspect added lines. They never modify files automatically."));
  auto checkLayout = new QFormLayout(checks);
  const auto refresh = [repo] {
    for (auto window : MainWindow::windows()) for (int i = 0; i < window->count(); ++i)
      if (!repo || window->view(i)->repo().dir() == repo.dir()) window->view(i)->refresh(true);
  };
  auto toggle = [&](const QString &text, const char *name, const QString &key, bool enabled) {
    auto box = new QCheckBox(text, checks); box->setObjectName(name); box->setChecked(enabled);
    connect(box, &QCheckBox::toggled, this, [this, key, refresh](bool value) { mChecks.setValue(key, value); refresh(); });
    checkLayout->addRow(box); return box;
  };
  toggle(tr("Trailing whitespace"), "CheckTrailingWhitespace", "checks.whitespace.trailing.enabled", options.trailing.enabled);
  auto tabs = toggle(tr("Tab characters"), "CheckTabCharacters", "checks.whitespace.tabs.enabled", options.tabs.enabled);
  auto tabScope = new QComboBox(checks); tabScope->setObjectName("CheckTabScope");
  tabScope->addItem(tr("In indentation"), 1); tabScope->addItem(tr("Everywhere"), 2);
  tabScope->setCurrentIndex(options.indentationOnly ? 0 : 1); tabScope->setEnabled(tabs->isChecked());
  connect(tabs, &QCheckBox::toggled, tabScope, &QWidget::setEnabled);
  connect(tabScope, &QComboBox::currentIndexChanged, this, [this, tabScope, refresh] {
    mChecks.setValue("checks.whitespace.tab-scope", tabScope->currentData().toInt()); refresh();
  });
  checkLayout->addRow(tr("Tab scope:"), tabScope);
  toggle(tr("Ignore whitespace-only lines"), "CheckIgnoreBlank", "checks.whitespace.ignore-blank", options.ignoreBlank);
  auto limit = [&](const QString &text, const char *name, const QString &key, const DiffChecks::Rule &rule, int value) {
    auto enabled = toggle(text, name, key + ".enabled", rule.enabled);
    auto spin = new QSpinBox(checks); spin->setObjectName(QString::fromLatin1(name) + "Limit");
    spin->setRange(1, 10000); spin->setValue(value); spin->setEnabled(rule.enabled);
    connect(enabled, &QCheckBox::toggled, spin, &QWidget::setEnabled);
    checkLayout->addRow(tr("Column limit:"), spin); return spin;
  };
  auto soft = limit(tr("Soft line-length warning"), "CheckSoftLineLength", "checks.length.soft", options.soft, options.softLimit);
  auto hard = limit(tr("Hard line-length limit"), "CheckHardLineLength", "checks.length.hard", options.hard, options.hardLimit);
  hard->setMinimum(soft->value());
  connect(soft, &QSpinBox::valueChanged, this, [this, hard, refresh](int value) {
    hard->setMinimum(value); mChecks.setValue("checks.length.soft-limit", value); refresh();
  });
  connect(hard, &QSpinBox::valueChanged, this, [this, refresh](int value) {
    mChecks.setValue("checks.length.hard-limit", value); refresh();
  });
  layout->addRow(checks);

  // Remaining settings are strictly global.
  if (qobject_cast<ConfigDialog *>(parent))
    return;

  // ignore whitespace
  // The ignore whitespace option is global because it's
  // not a config setting. It's a flag (-w) to git diff.
  QCheckBox *ignoreWs = new QCheckBox(tr("Ignore Whitespace (-w)"), this);
  ignoreWs->setChecked(Settings::instance()->isWhitespaceIgnored());
  connect(ignoreWs, &QCheckBox::toggled, [](bool checked) {
    Settings::instance()->setWhitespaceIgnored(checked);
  });

  // auto collapse
  Settings *settings = Settings::instance();
  QCheckBox *collapseAdded = new QCheckBox(tr("Added files"), this);
  collapseAdded->setChecked(
      settings->value(Setting::Id::AutoCollapseAddedFiles).toBool());
  connect(collapseAdded, &QCheckBox::toggled, [settings](bool checked) {
    settings->setValue(Setting::Id::AutoCollapseAddedFiles, checked);
  });

  QCheckBox *collapseDeleted = new QCheckBox(tr("Deleted files"), this);
  collapseDeleted->setChecked(
      settings->value(Setting::Id::AutoCollapseDeletedFiles).toBool());
  connect(collapseDeleted, &QCheckBox::toggled, [settings](bool checked) {
    settings->setValue(Setting::Id::AutoCollapseDeletedFiles, checked);
  });

  layout->addRow(tr("Whitespace:"), ignoreWs);
  layout->addRow(tr("Auto Collapse:"), collapseAdded);
  layout->addRow(QString(), collapseDeleted);
}
