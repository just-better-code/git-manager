// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef OPERATIONERRORDIALOG_H
#define OPERATIONERRORDIALOG_H

#include <QMessageBox>
#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QPushButton>

class OperationErrorDialog : public QMessageBox {
public:
  using QMessageBox::QMessageBox;
  static QPushButton *addCopyButton(QMessageBox *dialog, const QString &text) {
    auto button = dialog->addButton(text, QMessageBox::ActionRole);
    // Keep the button in the native layout, but bypass the button box's
    // completion path. Qt 6.4 calls done() before setting clickedButton().
    // Direct clicked handlers still run; Close/Escape keep their native wiring.
    if (auto buttons = dialog->findChild<QDialogButtonBox *>())
      QObject::disconnect(button, &QAbstractButton::clicked, buttons, nullptr);
    return button;
  }
};

#endif
