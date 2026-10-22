// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "IndexEditorDialog.h"
#include "editor/TextEditor.h"
#include "Icons.h"
#include <QtConcurrent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

IndexEditorDialog::IndexEditorDialog(const git::Repository &repo, const QString &path, QWidget *parent)
    : QDialog(parent), mRepo(repo), mPath(path), mEncoding(repo.encoding()) {
  setObjectName("IndexEditorDialog");
  setWindowTitle(tr("Index Editor — %1").arg(path));
  setWindowModality(Qt::WindowModal);
  resize(1440, 760);
  auto layout = new QVBoxLayout(this);
  auto commands = new QHBoxLayout;
  auto name = new QLabel(path, this);
  name->setTextFormat(Qt::PlainText);
  name->setTextInteractionFlags(Qt::TextSelectableByMouse);
  commands->addWidget(name, 1);
  mReload = new QPushButton(Icons::get("refresh-cw"), tr("Reload"), this);
  mReload->setObjectName("IndexEditorReload");
  commands->addWidget(mReload);
  mSaveIndex = new QPushButton(tr("Save Index"), this);
  mSaveIndex->setObjectName("SaveIndexDraft");
  commands->addWidget(mSaveIndex);
  mSaveWorking = new QPushButton(tr("Save Working Tree"), this);
  mSaveWorking->setObjectName("SaveWorkingDraft");
  commands->addWidget(mSaveWorking);
  layout->addLayout(commands);
  auto explanation = new QLabel(tr("Edit what goes into the next commit independently. Changes remain drafts until you save the Index or Working Tree."), this);
  explanation->setWordWrap(true);
  layout->addWidget(explanation);
  auto splitter = new QSplitter(this);
  splitter->setChildrenCollapsible(false);
  const QStringList names{tr("HEAD — read only"), tr("Index — next commit"), tr("Working Tree")};
  for (int side = 0; side < 3; ++side) {
    auto pane = new QWidget(splitter);
    auto column = new QVBoxLayout(pane);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    mLabels[side] = new QLabel(names[side], pane);
    column->addWidget(mLabels[side]);
    auto actions = new QHBoxLayout;
    if (side != 1) {
      const int pair = side == 0 ? 0 : 1;
      auto block = new QPushButton(tr("Take block → Index"), pane);
      block->setObjectName(side == 0 ? "TakeHeadBlock" : "TakeWorkingBlock");
      connect(block, &QPushButton::clicked, this, [this, side] { take(side, false); });
      actions->addWidget(block);
      auto selection = new QPushButton(tr("Take lines → Index"), pane);
      selection->setObjectName(side == 0 ? "TakeHeadLines" : "TakeWorkingLines");
      selection->setToolTip(tr("Take the current line or selected changed lines into the Index draft"));
      connect(selection, &QPushButton::clicked, this, [this, side] { take(side, true); });
      actions->addWidget(selection);
      mEditButtons << block << selection;
      column->addLayout(actions);
      mBlocks[pair] = new QComboBox(pane);
      mBlocks[pair]->setFixedHeight(28);
      mBlocks[pair]->setObjectName(side == 0 ? "HeadIndexBlocks" : "WorkingIndexBlocks");
      column->addWidget(mBlocks[pair]);
      connect(mBlocks[pair], QOverload<int>::of(&QComboBox::activated), this, [this, side, pair](int row) {
        if (row < 0 || row >= mDifferences[pair].size()) return;
        const auto &block = mDifferences[pair][row];
        mEditors[side]->gotoLine(block.sourceStart);
        mEditors[1]->gotoLine(block.indexStart);
      });
    } else {
      for (int source : {0, 2}) {
        auto all = new QPushButton(source == 0 ? tr("Use all HEAD") : tr("Use all Working Tree"), pane);
        connect(all, &QPushButton::clicked, this, [this, source] {
          QByteArray bytes;
          QString error;
          if (sourceBytes(source, bytes, error)) replaceIndex(bytes);
          else mStatus->setText(error);
        });
        actions->addWidget(all);
        mEditButtons << all;
      }
      column->addLayout(actions);
      auto hint = new QLabel(tr("Type freely here, or take blocks and lines from either side."), pane);
      hint->setWordWrap(true);
      hint->setFixedHeight(28);
      column->addWidget(hint);
    }
    mEditors[side] = new TextEditor(pane);
    mEditors[side]->setObjectName(QStringList{"IndexEditorHead", "IndexEditorIndex", "IndexEditorWorking"}[side]);
    mEditors[side]->setStatusDiff(false);
    mEditors[side]->setReadOnly(side == 0);
    mEditors[side]->setMarginWidthN(TextEditor::LineNumber, 42);
    column->addWidget(mEditors[side], 1);
    connect(mEditors[side], &TextEditor::notifyChange, this, [this] {
      if (mApplying || !mReady) return;
      updateControls();
      mDiffTimer.start();
    });
    connect(mEditors[side], &TextEditor::savePointChanged, this, [this] {
      if (!mApplying) updateControls();
    });
    connect(mEditors[side], &TextEditor::focusChanged, this, [this, side](bool focused) {
      if (focused) mFocused = side;
    });
  }
  splitter->setSizes({480, 480, 480});
  layout->addWidget(splitter, 1);
  mStatus = new QLabel(this);
  mStatus->setObjectName("IndexEditorStatus");
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  mStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(mStatus);
  auto footer = new QHBoxLayout;
  auto find = new QLineEdit(this);
  find->setPlaceholderText(tr("Find in focused pane"));
  find->setClearButtonEnabled(true);
  footer->addWidget(find, 1);
  connect(find, &QLineEdit::returnPressed, this, [this, find] {
    mEditors[mFocused]->find(find->text());
  });
  auto findKey = new QShortcut(QKeySequence::Find, this);
  connect(findKey, &QShortcut::activated, find, QOverload<>::of(&QLineEdit::setFocus));
  auto saveKey = new QShortcut(QKeySequence::Save, this);
  connect(saveKey, &QShortcut::activated, this, [this] { save(mFocused == 2 ? SaveWorking : SaveIndex); });
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &IndexEditorDialog::reject);
  footer->addWidget(buttons);
  layout->addLayout(footer);
  mDiffTimer.setInterval(160);
  mDiffTimer.setSingleShot(true);
  connect(&mDiffTimer, &QTimer::timeout, this, &IndexEditorDialog::rebuildBlocks);
  connect(&mWatcher, &QFutureWatcher<git::IndexEditorResult>::finished, this, &IndexEditorDialog::complete);
  connect(mReload, &QPushButton::clicked, this, &IndexEditorDialog::reload);
  connect(mSaveIndex, &QPushButton::clicked, this, [this] { save(SaveIndex); });
  connect(mSaveWorking, &QPushButton::clicked, this, [this] { save(SaveWorking); });
  updateControls();
  reload();
}

IndexEditorDialog::~IndexEditorDialog() {
  // A pending save owns only value snapshots, but must finish before the
  // repository's temporary fixture or enclosing application is torn down.
  mWatcher.waitForFinished();
  for (auto editor : mEditors) QObject::disconnect(editor, nullptr, this, nullptr);
}

bool IndexEditorDialog::decode(const QByteArray &bytes, QString &text, QString &error) const {
  QStringDecoder decoder(mEncoding, QStringConverter::Flag::ConvertInitialBom);
  text = decoder(bytes);
  QStringEncoder encoder(mEncoding);
  if (text.contains(QChar::Null) || decoder.hasError() || encoder(text) != bytes) {
    error = tr("This file is binary or cannot be edited losslessly with the repository's text encoding.");
    return false;
  }
  return true;
}

bool IndexEditorDialog::editorBytes(int side, QByteArray &bytes, QString &error) const {
  const auto utf8 = mEditors[side]->get_text_range(0, mEditors[side]->textLength());
  QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::ConvertInitialBom);
  const QString text = decoder(utf8);
  QStringEncoder encoder(mEncoding);
  bytes = encoder(text);
  if (decoder.hasError() || encoder.hasError() || text.contains(QChar::Null)) {
    error = tr("This draft cannot be saved losslessly with the repository's text encoding.");
    return false;
  }
  return true;
}

bool IndexEditorDialog::dirty() const {
  return mReady && (mEditors[1]->modify() || mEditors[2]->modify());
}

bool IndexEditorDialog::sourceBytes(int side, QByteArray &bytes, QString &error) const {
  if (!editorBytes(side, bytes, error)) return false;
  if (side != 2) return true;
  QByteArray cleaned;
  if (!git::IndexEditorState::cleanWorking(mSnapshot.workdir, mPath, bytes, cleaned, error)) return false;
  bytes = cleaned;
  return true;
}

void IndexEditorDialog::reload() {
  if (mBusy) return;
  if (dirty()) {
    const auto answer = QMessageBox::warning(this, tr("Reload Index Editor?"),
        tr("Discard both unsaved drafts and reload the file?"), QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Cancel);
    if (answer != QMessageBox::Discard) return;
  }
  mBusy = true;
  mOperation = Load;
  mStatus->setText(tr("Loading HEAD, Index and Working Tree…"));
  updateControls();
  const auto workdir = mRepo.workdir().path(), path = mPath;
  mWatcher.setFuture(QtConcurrent::run([workdir, path] { return git::IndexEditorState::load(workdir, path); }));
}

void IndexEditorDialog::save(Operation operation) {
  if (mBusy || !mReady) return;
  const int side = operation == SaveIndex ? 1 : 2;
  if (!mEditors[side]->modify() && (side == 1 ? mSnapshot.indexExists : mSnapshot.workingExists)) return;
  QByteArray bytes;
  QString error;
  if (!editorBytes(side, bytes, error)) { mStatus->setText(error); return; }
  mBusy = true;
  mOperation = operation;
  mStatus->setText(operation == SaveIndex ? tr("Saving Index…") : tr("Saving Working Tree…"));
  updateControls();
  const auto snapshot = mSnapshot;
  mWatcher.setFuture(QtConcurrent::run([snapshot, bytes, operation] {
    return operation == SaveIndex ? git::IndexEditorState::saveIndex(snapshot, bytes)
                                  : git::IndexEditorState::saveWorking(snapshot, bytes);
  }));
}

void IndexEditorDialog::complete() {
  mBusy = false;
  const auto result = mWatcher.result();
  if (!result.ok()) { mStatus->setText(result.error); updateControls(); return; }
  if (mOperation == Load) {
    QString texts[3], error;
    const QByteArray bytes[]{result.snapshot.head, result.snapshot.index, result.snapshot.working};
    for (int side = 0; side < 3; ++side) {
      if (!decode(bytes[side], texts[side], error)) {
        mReady = false;
        mStatus->setText(error);
        updateControls();
        return;
      }
    }
    QScopedValueRollback guard(mApplying, true);
    for (int side = 0; side < 3; ++side) {
      mEditors[side]->setReadOnly(false);
      mEditors[side]->load(mPath, texts[side]);
      mEditors[side]->setMarginWidthN(TextEditor::LineNumber, 42);
      mEditors[side]->setReadOnly(side == 0);
    }
    mReady = true;
    mLabels[0]->setText(result.snapshot.headExists ? tr("HEAD — read only") : tr("HEAD — file not present"));
    mStatus->setText(tr("Ready. Index and Working Tree save independently."));
  } else {
    mEditors[mOperation == SaveIndex ? 1 : 2]->setSavePoint();
    mStatus->setText(mOperation == SaveIndex ? tr("Index saved. Working Tree was kept.")
                                           : tr("Working Tree saved. Index was kept."));
  }
  mSnapshot = result.snapshot;
  updateControls();
  rebuildBlocks();
  if (mOperation != Load) {
    mRepo.index().read();
    emit fileSaved();
  }
}

void IndexEditorDialog::updateControls() {
  mReload->setEnabled(!mBusy);
  mSaveIndex->setEnabled(mReady && !mBusy && (mEditors[1]->modify() || !mSnapshot.indexExists));
  mSaveWorking->setEnabled(mReady && !mBusy && (mEditors[2]->modify() || !mSnapshot.workingExists));
  for (auto editor : mEditors) if (editor) editor->setEnabled(mReady && !mBusy);
  for (auto button : mEditButtons) button->setEnabled(mReady && !mBusy);
  for (auto blocks : mBlocks) if (blocks) blocks->setEnabled(mReady && !mBusy && blocks->count() > 0);
  if (mEditors[1]) mLabels[1]->setText(tr("Index — next commit%1").arg(mEditors[1]->modify() ? " *" : ""));
  if (mEditors[2]) mLabels[2]->setText(tr("Working Tree%1").arg(mEditors[2]->modify() ? " *" : ""));
}

void IndexEditorDialog::replaceIndex(const QByteArray &bytes) {
  QString text, error;
  if (!decode(bytes, text, error)) { mStatus->setText(error); return; }
  const auto utf8 = text.toUtf8();
  auto editor = mEditors[1];
  const auto position = editor->currentPos();
  editor->beginUndoAction();
  editor->setTargetRange(0, editor->textLength());
  editor->replaceTarget(utf8.size(), utf8.constData());
  editor->endUndoAction();
  editor->setSel(qMin(position, editor->textLength()), qMin(position, editor->textLength()));
  updateControls();
  rebuildBlocks();
}

void IndexEditorDialog::take(int side, bool selection) {
  if (!mReady || mBusy) return;
  QByteArray index, source;
  QString error;
  if (!editorBytes(1, index, error) || !sourceBytes(side, source, error)) {
    mStatus->setText(error);
    return;
  }
  if (selection) {
    const auto editor = mEditors[side];
    const int first = editor->lineFromPosition(editor->selectionStart());
    const auto endPosition = editor->selectionEnd();
    const int last = editor->lineFromPosition(endPosition > editor->selectionStart() ? endPosition - 1 : endPosition);
    replaceIndex(git::IndexEditorState::takeLines(index, source, first, last - first + 1));
  } else {
    const int pair = side == 0 ? 0 : 1;
    const int row = mBlocks[pair]->currentIndex();
    const auto blocks = git::IndexEditorState::blocks(index, source);
    if (row >= 0 && row < blocks.size()) replaceIndex(git::IndexEditorState::takeBlock(index, source, blocks[row]));
  }
}

void IndexEditorDialog::rebuildBlocks() {
  if (!mReady || mBusy) return;
  QByteArray index;
  QString error;
  if (!editorBytes(1, index, error)) return;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (int pair = 0; pair < 2; ++pair) {
    const QColor color(pair == 0 ? (dark ? "#554a28" : "#fff4d8") : (dark ? "#234d38" : "#eaffea"));
    const int value = color.red() | (color.green() << 8) | (color.blue() << 16);
    for (auto editor : mEditors) {
      editor->markerDeleteAll(20 + pair);
      editor->markerDefine(20 + pair, SC_MARK_BACKGROUND);
      editor->markerSetBack(20 + pair, value);
    }
  }
  for (int pair = 0; pair < 2; ++pair) {
    const int side = pair == 0 ? 0 : 2;
    QByteArray source;
    if (!sourceBytes(side, source, error)) { mStatus->setText(error); continue; }
    const int previous = mBlocks[pair]->currentIndex();
    const QSignalBlocker blocker(mBlocks[pair]);
    mBlocks[pair]->clear();
    mDifferences[pair] = git::IndexEditorState::blocks(index, source);
    for (const auto &block : mDifferences[pair]) {
      mBlocks[pair]->addItem(block.sourceCount ? tr("Lines %1–%2 → Index").arg(block.sourceStart + 1).arg(block.sourceStart + block.sourceCount)
          : tr("Remove Index lines %1–%2").arg(block.indexStart + 1).arg(block.indexStart + block.indexCount));
      for (int row = block.indexStart; row < block.indexStart + block.indexCount; ++row)
        mEditors[1]->markerAdd(row, 20 + pair);
      for (int row = block.sourceStart; row < block.sourceStart + block.sourceCount; ++row)
        mEditors[side]->markerAdd(row, 20 + pair);
    }
    if (!mDifferences[pair].isEmpty()) mBlocks[pair]->setCurrentIndex(qBound(0, previous, int(mDifferences[pair].size()) - 1));
  }
  updateControls();
}

void IndexEditorDialog::reject() {
  if (mBusy) return;
  if (!mAllowClose && dirty()) {
    auto question = new QMessageBox(QMessageBox::Warning, tr("Close Index Editor?"),
        tr("Discard unsaved drafts? Changes you already saved will be kept."), QMessageBox::Cancel, this);
    question->setAttribute(Qt::WA_DeleteOnClose);
    auto discard = question->addButton(tr("Discard drafts"), QMessageBox::DestructiveRole);
    discard->setObjectName("DiscardIndexEditorDrafts");
    connect(discard, &QPushButton::clicked, this, [this] { mAllowClose = true; QDialog::reject(); });
    question->open();
    return;
  }
  QDialog::reject();
}
