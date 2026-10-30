#include "TemplateButton.h"

#include "TemplateDialog.h"

#include <QMenu>
#include <QTranslator>
#include <QSettings>

namespace {
const QString configTemplate = "Configure templates"; // TODO: translation
const QString kTemplatesKey = "templates";
const QString separator = ":";
} // namespace

const QString TemplateButton::cursorPositionString = QStringLiteral("%|");
// Showing the position where the files shall be placed
// The number regex dertermines how many filenames shall be shown and if
// there are more it will be replaced by ...
const QString TemplateButton::filesPosition =
    QStringLiteral("${files:([0-9]*)}");

QList<TemplateButton::Template> TemplateButton::standardTemplates() {
  return {
      {tr("Blank message"), QString()},
      {tr("Short subject"), "%|[Summarize the change]"},
      {tr("Feature (feat)"), "feat: %|[describe the new capability]\n\n[Explain why it is needed and how it changes behavior.]\n\nTests: [describe verification]"},
      {tr("Bug fix (fix)"), "fix: %|[describe the corrected behavior]\n\nProblem: [what failed and when]\nSolution: [how this change fixes it]\n\nTests: [regression checked]"},
      {tr("Refactoring (refactor)"), "refactor: %|[describe the structural improvement]\n\n[Explain the reason and confirm that behavior is preserved.]\n\nTests: [checks run]"},
      {tr("Tests (test)"), "test: %|[describe the scenario covered]\n\n[Explain the regression or behavior these tests protect.]"},
      {tr("Documentation (docs)"), "docs: %|[describe the documentation update]\n\n[Name the audience and information added or corrected.]"},
      {tr("Maintenance (chore)"), "chore: %|[describe the maintenance task]\n\n[Explain the reason and any setup or workflow impact.]"},
      {tr("Summary and changed files"), "%|[Summarize the change]\n\nFiles: ${files:3}"}};
}

TemplateButton::TemplateButton(QWidget *parent) : QToolButton(parent) {
  setPopupMode(QToolButton::InstantPopup);
  mMenu = new QMenu(this);

  mTemplates = loadTemplates();
  updateMenu();

  setMenu(mMenu);

  connect(mMenu, &QMenu::triggered, this,
          &TemplateButton::actionTriggered);
}

void TemplateButton::actionTriggered(QAction *action) {
  if (action->property("standardTemplateIndex").isValid()) {
    const auto examples = standardTemplates();
    const auto index = action->property("standardTemplateIndex").toInt();
    if (index >= 0 && index < examples.size()) {
      auto value = examples[index].value;
      emit templateChanged(value);
    }
    return;
  }
  if (action->text() == configTemplate) {
    TemplateDialog dialog(mTemplates, this);
    if (dialog.exec()) {
      storeTemplates();
      updateMenu();
    }
    return;
  }

  for (auto templ : mTemplates) {
    if (templ.name == action->text()) {
      emit templateChanged(templ.value);
      break;
    }
  }
}

void TemplateButton::updateMenu() {
  mMenu->clear();

  for (auto templ : mTemplates)
    mMenu->addAction(templ.name);

  mMenu->addSeparator();
  auto examples = mMenu->addMenu(tr("Examples"));
  examples->setObjectName("CommitTemplateExamples");
  const auto presets = standardTemplates();
  for (int i = 0; i < presets.size(); ++i) {
    auto action = examples->addAction(presets[i].name);
    action->setProperty("standardTemplateIndex", i);
    action->setObjectName("CommitTemplateExample" + QString::number(i));
  }
  mMenu->addAction(configTemplate);

  setMenu(mMenu);
}

const QList<TemplateButton::Template> &TemplateButton::templates() {
  return mTemplates;
}

void TemplateButton::storeTemplates() {
  QSettings settings;
  settings.beginGroup(kTemplatesKey);

  // delete old templates
  QList<TemplateButton::Template> old = loadTemplates();
  for (auto templ : old)
    settings.remove(templ.name);

  for (auto templ : mTemplates) {
    QString value = templ.value;
    value = value.replace("\n", "\\n");
    value = value.replace("\t", "\\t");
    settings.setValue(templ.name, value);
  }
  settings.endGroup();
}

QList<TemplateButton::Template> TemplateButton::loadTemplates() {
  QSettings settings;
  settings.beginGroup(kTemplatesKey);

  QStringList list = settings.allKeys();
  QList<TemplateButton::Template> templates;

  for (auto templateName : list) {
    QString value = settings.value(templateName).toString();
    value = value.replace("\\n", "\n");
    value = value.replace("\\t", "\t");
    Template t;
    t.name = templateName;
    t.value = value;
    templates.append(t);
  }

  settings.endGroup();
  return templates;
}
