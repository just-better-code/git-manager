// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/IndexEditorState.h"
#include "git/Repository.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QTimer>
#include <QStringConverter>

class TextEditor;
class QLabel;
class QComboBox;
class QPushButton;

class IndexEditorDialog : public QDialog {
  Q_OBJECT
public:
  IndexEditorDialog(const git::Repository &repo, const QString &path, QWidget *parent = nullptr);
  ~IndexEditorDialog() override;
  void reject() override;
signals:
  void fileSaved();
private:
  enum Operation { Load, SaveIndex, SaveWorking };
  void reload();
  void save(Operation operation);
  void complete();
  bool editorBytes(int side, QByteArray &bytes, QString &error) const;
  bool sourceBytes(int side, QByteArray &bytes, QString &error) const;
  bool decode(const QByteArray &bytes, QString &text, QString &error) const;
  void updateControls();
  void rebuildBlocks();
  void take(int side, bool selection);
  void replaceIndex(const QByteArray &bytes);
  bool dirty() const;
  git::Repository mRepo;
  QString mPath;
  QStringConverter::Encoding mEncoding;
  git::IndexEditorSnapshot mSnapshot;
  QFutureWatcher<git::IndexEditorResult> mWatcher;
  QTimer mDiffTimer;
  TextEditor *mEditors[3]{};
  QLabel *mLabels[3]{};
  QComboBox *mBlocks[2]{};
  QList<git::IndexEditorState::Block> mDifferences[2];
  QList<QPushButton *> mEditButtons;
  QPushButton *mSaveIndex, *mSaveWorking, *mReload;
  QLabel *mStatus;
  Operation mOperation = Load;
  int mFocused = 1;
  bool mReady = false, mBusy = false, mApplying = false, mAllowClose = false;
};
