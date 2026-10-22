//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Shane Gramlich
//

#include "ExternalToolsDialog.h"
#include "dialogs/ExternalToolsModel.h"
#include "git/Config.h"
#include "ui/Footer.h"
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>

ExternalToolsDialog::ExternalToolsDialog(const QString &type, QWidget *parent)
    : QDialog(parent) {
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("Configure External Tools"));
  setModal(false);
  resize(800, 460);

  QDialogButtonBox *buttons =
      new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::close);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

  QVBoxLayout *externalToolsLayout = new QVBoxLayout(this);
  externalToolsLayout->setSpacing(10);
  externalToolsLayout->addLayout(createDetectedLayout(type));

  auto advanced = new QToolButton(this);
  advanced->setObjectName("AdvancedExternalTools");
  advanced->setText(tr("Advanced: custom commands"));
  advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  advanced->setCheckable(true);
  advanced->setArrowType(Qt::RightArrow);
  auto custom = new QWidget(this);
  custom->setLayout(createUserDefinedLayout(type));
  custom->hide();
  connect(advanced, &QToolButton::toggled, this, [advanced, custom](bool show) {
    advanced->setArrowType(show ? Qt::DownArrow : Qt::RightArrow);
    custom->setVisible(show);
  });
  externalToolsLayout->addWidget(advanced);
  externalToolsLayout->addWidget(custom);
  externalToolsLayout->addWidget(buttons);
}

QVBoxLayout *ExternalToolsDialog::createDetectedLayout(const QString &type) {
  QLabel *title = new QLabel(tr("Detected Tools"));
  title->setStyleSheet("QLabel {padding: 0px 0px 5px 0px;}");

  QTableView *table = new QTableView(this);
  table->setObjectName("DetectedExternalTools");
  table->verticalHeader()->setVisible(false);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setShowGrid(false);
  table->setModel(new ExternalToolsModel(type, true, this));
  table->horizontalHeader()->setSectionResizeMode(ExternalToolsModel::Arguments,
                                                  QHeaderView::Stretch);
  table->resizeColumnsToContents();

  auto activate = new QPushButton(type == "diff" ? tr("Use for Diff")
                                                : tr("Use for Merge"), this);
  activate->setObjectName("UseDetectedExternalTool");
  auto status = new QLabel(this);
  status->setObjectName("ExternalToolSelectionStatus");
  status->setWordWrap(true);

  const auto key = QString("%1.tool").arg(type);
  const auto current = git::Config::global().value<QString>(key);
  auto updateSelection = [table, activate, status, type, current] {
    const auto selected = table->selectionModel()->selectedRows();
    activate->setEnabled(selected.size() == 1);
    QString text = current.isEmpty()
                       ? tr("No external tool selected. Built-in views remain available.")
                       : tr("Current tool: %1").arg(current);
    if (!selected.isEmpty()) {
      const auto name = selected.first().data().toString();
      const auto command = git::Config::global().value<QString>(
          QString("%1tool.%2.cmd").arg(type, name));
      if (!command.isEmpty())
        text += '\n' + tr("This tool has a custom command, preserved in Advanced.");
    }
    status->setText(text);
  };
  connect(table->selectionModel(), &QItemSelectionModel::selectionChanged,
          this, updateSelection);
  for (int row = 0; row < table->model()->rowCount(); ++row) {
    const auto index = table->model()->index(row, ExternalToolsModel::Name);
    if (index.data().toString() == current &&
        (index.flags() & Qt::ItemIsSelectable)) {
      table->selectRow(row);
      break;
    }
  }
  if (!table->selectionModel()->hasSelection())
    table->selectRow(0);
  updateSelection();

  connect(activate, &QPushButton::clicked, this, [this, table, key, status] {
    const auto selected = table->selectionModel()->selectedRows();
    if (selected.size() != 1)
      return;
    const auto name = selected.first().data().toString();
    git::Config::global().setValue(key, name);
    if (git::Config::global().value<QString>(key) != name) {
      status->setText(tr("Could not save the selected tool to Git configuration."));
      return;
    }
    accept();
  });

  QVBoxLayout *layout = new QVBoxLayout;
  layout->setSpacing(0);
  layout->addWidget(title);
  layout->addWidget(table);
  layout->addWidget(status);
  layout->addWidget(activate, 0, Qt::AlignRight);

  return layout;
}

QVBoxLayout *ExternalToolsDialog::createUserDefinedLayout(const QString &type) {
  QLabel *title = new QLabel(tr("User Defined Tools"));
  title->setStyleSheet("QLabel {padding: 0px 0px 5px 0px;}");

  ExternalToolsModel *model = new ExternalToolsModel(type, false, this);

  QTableView *table = new QTableView(this);
  table->verticalHeader()->setVisible(false);
  table->setEditTriggers(QAbstractItemView::SelectedClicked);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  table->setShowGrid(false);
  table->setModel(model);
  table->sortByColumn(1, Qt::AscendingOrder);
  table->horizontalHeader()->setSectionResizeMode(ExternalToolsModel::Arguments,
                                                  QHeaderView::Stretch);
  table->resizeColumnsToContents();

  Footer *footer = new Footer(table);
  connect(footer, &Footer::plusClicked, [this, table, model] {
    model->add(QFileDialog::getOpenFileName(this, tr("Select Executable")));
    model->refresh();
    table->resizeColumnsToContents();
  });

  connect(footer, &Footer::minusClicked, [table, model] {
    QModelIndexList indexes = table->selectionModel()->selectedRows(0);
    for (const QModelIndex &index : indexes)
      model->remove(index.data(Qt::DisplayRole).toString());
    model->refresh();
    table->resizeColumnsToContents();
  });

  // Enable/disable minus button.
  auto updateMinusButton = [table, footer] {
    footer->setMinusEnabled(table->selectionModel()->hasSelection());
  };

  connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          updateMinusButton);
  connect(table->model(), &QAbstractItemModel::modelReset, this,
          updateMinusButton);

  QVBoxLayout *layout = new QVBoxLayout;
  layout->setSpacing(0);
  layout->addWidget(title);
  layout->addWidget(table);
  layout->addWidget(footer);

  return layout;
}
