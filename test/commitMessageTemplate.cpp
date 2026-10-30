#include "Test.h"

#include "ui/TemplateButton.h"
#include "ui/TemplateDialog.h"

#include <QLineEdit>
#include <QTextEdit>
#include <QListWidget>
#include <QComboBox>
#include <QMenu>
#include <QSettings>
#include <QScopeGuard>

class TestCommitMessageTemplate : public QObject {
  Q_OBJECT

private slots:
  void testImportExport();
  void testMoveUp();
  void testMoveDown();
  void testRemove();
  void testRemoveNoItemAvailable();
  void testExamplesAreExplicitAndPreserveOwnTemplates();
  void testExampleEditorRequiresAddAndKeepsExistingName();
};

void TestCommitMessageTemplate::testExamplesAreExplicitAndPreserveOwnTemplates() {
  QSettings settings; settings.beginGroup("templates");
  QMap<QString, QVariant> saved;
  for (const auto &key : settings.allKeys()) saved[key] = settings.value(key);
  const auto restore = qScopeGuard([saved] {
    QSettings settings; settings.beginGroup("templates"); settings.remove("");
    for (auto it = saved.cbegin(); it != saved.cend(); ++it) settings.setValue(it.key(), it.value());
  });
  settings.remove(""); settings.setValue("Own template", "Own %|subject\\nBody"); settings.endGroup();
  TemplateButton button;
  int applied = 0; QString value;
  connect(&button, &TemplateButton::templateChanged, this, [&](QString &text) { ++applied; value = text; });
  QCOMPARE(applied, 0);
  QCOMPARE(button.templates().size(), 1);
  QCOMPARE(button.templates().first().name, QString("Own template"));
  QCOMPARE(button.templates().first().value, QString("Own %|subject\nBody"));
  auto examples = static_cast<QToolButton *>(&button)->menu()->findChild<QMenu *>("CommitTemplateExamples"); QVERIFY(examples);
  const auto presets = TemplateButton::standardTemplates();
  QVERIFY(presets.first().value.isEmpty()); QVERIFY(presets.size() >= 7);
  examples->findChild<QAction *>("CommitTemplateExample0")->trigger();
  QCOMPARE(applied, 1); QVERIFY(value.isEmpty());
  examples->findChild<QAction *>("CommitTemplateExample2")->trigger();
  QCOMPARE(applied, 2); QCOMPARE(value, presets[2].value); QVERIFY(value.startsWith("feat: %|"));
  QCOMPARE(button.templates().size(), 1);
  QCOMPARE(QSettings().value("templates/Own template").toString(), QString("Own %|subject\\nBody"));
}

void TestCommitMessageTemplate::testExampleEditorRequiresAddAndKeepsExistingName() {
  const auto example = TemplateButton::standardTemplates()[2];
  QList<TemplateButton::Template> templates{{example.name, "Own content"}};
  {
    TemplateDialog dialog(templates);
    auto picker = dialog.findChild<QComboBox *>("CommitTemplateExamplePicker"); QVERIFY(picker);
    picker->setCurrentIndex(3);
    QCOMPARE(dialog.mTemplate->toPlainText(), example.value);
    QVERIFY(dialog.mName->text() != example.name);
    QCOMPARE(dialog.mNew.size(), 1); QCOMPARE(templates.first().value, QString("Own content"));
    dialog.addTemplate();
    QCOMPARE(dialog.mNew.size(), 2); QCOMPARE(dialog.mNew.first().value, QString("Own content"));
    dialog.reject();
  }
  QCOMPARE(templates.size(), 1); QCOMPARE(templates.first().value, QString("Own content"));
  TemplateDialog dialog(templates);
  dialog.findChild<QComboBox *>("CommitTemplateExamplePicker")->setCurrentIndex(3);
  dialog.addTemplate(); dialog.applyTemplates();
  QCOMPARE(templates.size(), 2); QCOMPARE(templates[1].value, example.value);
}

void TestCommitMessageTemplate::testImportExport() {
  QList<TemplateButton::Template> templates;
  QTemporaryFile f;
  QVERIFY(f.open());
  QVERIFY(!f.fileName().isEmpty());

  {
    TemplateDialog d(templates);

    d.mName->setText(QStringLiteral("Template1"));
    d.mTemplate->setPlainText(QStringLiteral("ContentTemplate1:"));
    d.addTemplate();

    d.mName->setText(QStringLiteral("Template2"));
    d.mTemplate->setPlainText(
        QStringLiteral("ContentTemplate2: %|\nfiles: ${files:3}\t"));
    d.addTemplate();
    d.exportTemplates(f.fileName());
  }

  {
    TemplateDialog d(templates);
    QCOMPARE(d.mTemplates.length(), 0);
    QCOMPARE(d.mTemplateList->count(), 0);
    d.importTemplates(f.fileName());
    d.applyTemplates();
    QCOMPARE(d.mTemplates.length(), 2);
    QCOMPARE(d.mTemplates.at(0).name, QStringLiteral("Template1"));
    QCOMPARE(d.mTemplates.at(0).value, QStringLiteral("ContentTemplate1:"));
    QCOMPARE(d.mTemplates.at(1).name, QStringLiteral("Template2"));
    QCOMPARE(d.mTemplates.at(1).value,
             QStringLiteral("ContentTemplate2: %|\nfiles: ${files:3}\t"));

    QCOMPARE(d.mTemplateList->count(), 2);
  }
}

void TestCommitMessageTemplate::testMoveUp() {
  QList<TemplateButton::Template> templates;
  TemplateDialog d(templates);

  d.mName->setText(QStringLiteral("Template1"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate1:"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template2"));
  d.mTemplate->setPlainText(
      QStringLiteral("ContentTemplate2: %|\nfiles: ${files:3}\t"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template3"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate3:"));
  d.addTemplate();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template2"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template3"));

  d.mTemplateList->setCurrentRow(1);
  d.moveTemplateUp();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template2"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template3"));

  d.mTemplateList->setCurrentRow(0);
  d.moveTemplateUp();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template2"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template3"));
}

void TestCommitMessageTemplate::testMoveDown() {
  QList<TemplateButton::Template> templates;
  TemplateDialog d(templates);

  d.mName->setText(QStringLiteral("Template1"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate1:"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template2"));
  d.mTemplate->setPlainText(
      QStringLiteral("ContentTemplate2: %|\nfiles: ${files:3}\t"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template3"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate3:"));
  d.addTemplate();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template2"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template3"));

  d.mTemplateList->setCurrentRow(1);
  d.moveTemplateDown();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template3"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template2"));

  d.mTemplateList->setCurrentRow(2);
  d.moveTemplateDown();

  QCOMPARE(d.mNew.count(), 3);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template3"));
  QCOMPARE(d.mNew.at(2).name, QStringLiteral("Template2"));
  QCOMPARE(d.mTemplateList->count(), 3);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->item(2)->text(), QStringLiteral("Template2"));
}

void TestCommitMessageTemplate::testRemove() {
  QList<TemplateButton::Template> templates;
  TemplateDialog d(templates);

  d.mName->setText(QStringLiteral("Template1"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate1:"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template2"));
  d.mTemplate->setPlainText(
      QStringLiteral("ContentTemplate2: %|\nfiles: ${files:3}\t"));
  d.addTemplate();

  d.mName->setText(QStringLiteral("Template3"));
  d.mTemplate->setPlainText(QStringLiteral("ContentTemplate3:"));
  d.addTemplate();

  d.mTemplateList->setCurrentRow(1);
  d.removeTemplate();

  QCOMPARE(d.mNew.count(), 2);
  QCOMPARE(d.mNew.at(0).name, QStringLiteral("Template1"));
  QCOMPARE(d.mNew.at(1).name, QStringLiteral("Template3"));
  QCOMPARE(d.mTemplateList->count(), 2);
  QCOMPARE(d.mTemplateList->item(0)->text(), QStringLiteral("Template1"));
  QCOMPARE(d.mTemplateList->item(1)->text(), QStringLiteral("Template3"));

  QCOMPARE(d.mName->text(), QStringLiteral("Template3"));
  QCOMPARE(d.mTemplate->toPlainText(), QStringLiteral("ContentTemplate3:"));
}

void TestCommitMessageTemplate::testRemoveNoItemAvailable() {
  QList<TemplateButton::Template> templates;
  TemplateDialog d(templates);
  d.removeTemplate();

  // Should not crash!
}

TEST_MAIN(TestCommitMessageTemplate)
#include "commitMessageTemplate.moc"
