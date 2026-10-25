// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Michael WERLE
//

#include "RenameBranchDialog.h"
#include "ui/MainWindow.h"
#include "git/Branch.h"
#include "ui/ExpandButton.h"
#include "ui/ReferenceList.h"
#include "ui/RepoView.h"
#include "ui/BranchNameInput.h"
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

RenameBranchDialog::RenameBranchDialog(const git::Repository &repo,
                                       const git::Branch &branch,
                                       QWidget *parent)
    : QDialog(parent) {
  Q_ASSERT(branch.isValid() && branch.isLocalBranch());
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(tr("Rename Branch"));
  setObjectName("RenameBranchDialog");

  mName = new QLineEdit(branch.name(), this);
  mName->setObjectName("RenameBranchName");
  mName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  mName->setMinimumWidth(QFontMetrics(mName->font()).averageCharWidth() * 40);

  QFormLayout *form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->addRow(tr("Name:"), mName);

  QDialogButtonBox *buttons = new QDialogButtonBox(this);
  buttons->addButton(QDialogButtonBox::Cancel);
  QPushButton *rename =
      buttons->addButton(tr("Rename Branch"), QDialogButtonBox::AcceptRole);
  rename->setObjectName("RenameBranch");
  rename->setEnabled(false);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->addLayout(form);
  auto error = new QLabel(this);
  error->setObjectName("RenameBranchError");
  error->setTextFormat(Qt::PlainText);
  error->setWordWrap(true);
  error->hide();
  layout->addWidget(error);
  layout->addWidget(buttons);

  // Update button when name text changes.
  connect(mName, &QLineEdit::textChanged, this, [this, repo, rename] {
    BranchNameInput::normalize(mName);
    const auto text = mName->text();
    rename->setEnabled(git::Branch::isNameValid(text) &&
                       !repo.lookupBranch(text, GIT_BRANCH_LOCAL).isValid());
  });

  // Perform the rename when the button is clicked
  const auto originalName = branch.name();
  const auto originalId = branch.target().id();
  connect(rename, &QPushButton::clicked, this, [this, repo, originalName, originalId, error] {
    auto current = repo.lookupBranch(originalName, GIT_BRANCH_LOCAL);
    if (!current.isValid() || current.target().id() != originalId) {
      error->setText(tr("The branch changed while this dialog was open. Close and reopen Rename Branch."));
      error->show();
      MainWindow::showOperationError(this, tr("Rename Branch"), error->text(), repo.workdir().path());
      return;
    }
    if (!current.rename(mName->text()).isValid()) {
      error->setText(tr("Unable to rename branch: %1").arg(git::Repository::lastError()));
      error->show();
      MainWindow::showOperationError(this, tr("Rename Branch"), error->text(), repo.workdir().path());
      return;
    }
    accept();
  });
}

QString RenameBranchDialog::name() const { return mName->text(); }
