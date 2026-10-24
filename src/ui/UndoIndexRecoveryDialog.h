// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/UndoIndexRecovery.h"
#include <QDialog>
class QComboBox;
class QTreeWidget;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QCloseEvent;
namespace git { class Repository; }

class UndoIndexRecoveryDialog : public QDialog {
  Q_OBJECT
public:
  explicit UndoIndexRecoveryDialog(const git::Repository &repo, QWidget *parent = nullptr);
  ~UndoIndexRecoveryDialog() override;
  void reject() override;
signals:
  void stagingRestored();
protected:
  void closeEvent(QCloseEvent *event) override;
private:
  void reload();
  void inspect();
  void preview();
  void updateControls();
  void confirm();
  void restore(const git::UndoIndexRecoverySnapshot &snapshot, const QStringList &paths);
  QStringList selectedPaths() const;
  QString mWorkdir;
  git::UndoIndexRecoverySnapshot mSnapshot;
  QComboBox *mBackups;
  QTreeWidget *mPaths;
  QPlainTextEdit *mPreview;
  QLabel *mStatus;
  QPushButton *mRestore, *mReload;
  quint64 mGeneration = 0, mPreviewGeneration = 0;
  bool mBusy = false, mWriting = false;
};
