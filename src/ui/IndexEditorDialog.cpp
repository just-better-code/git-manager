// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "IndexEditorDialog.h"
#include "MainWindow.h"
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
#include <QCheckBox>
#include <QToolButton>
#include <QPainter>
#include <QMouseEvent>
#include <functional>
#include <limits>

namespace {
constexpr int kIndexEntryCreated = 0x49450001;
constexpr int kIndexEntryDeleted = 0x49450002;
}

class IndexEditorOverview : public QWidget {
public:
  struct Span { int side, pair, block, first, count; QColor color; };
  IndexEditorOverview(QWidget *parent, std::function<void(int, int)> jump)
      : QWidget(parent), mJump(std::move(jump)) {
    setObjectName("IndexEditorOverview");
    setFixedWidth(42);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("HEAD | Index | Working Tree. Click a marked block to navigate; the outlined bands show visible lines."));
  }
  void setContent(QList<Span> spans, QList<int> lines, QList<QPair<int, int>> visible) {
    mSpans = std::move(spans);
    mLines = std::move(lines);
    mVisible = std::move(visible);
    update();
  }
protected:
  QRectF spanRect(int side, int first, int count) const {
    const qreal scale = qMax(1, height() - 4) / qreal(qMax(1, mLines.value(side, 1)));
    const qreal top = qBound(2., 2. + first * scale, qreal(qMax(2, height() - 3)));
    return {side * 14. + 2, top, 10, qMin(qMax(2., count * scale), qMax(2., height() - top - 2))};
  }
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Window));
    for (int side = 0; side < 3; ++side) {
      painter.fillRect(QRect(side * 14 + 2, 2, 10, qMax(0, height() - 4)), palette().color(QPalette::Base));
      for (const auto &span : mSpans)
        if (span.side == side) {
          auto area = spanRect(side, span.first, span.count);
          if (side == 1) { area.setX(area.x() + span.pair * 5); area.setWidth(5); }
          painter.fillRect(area, span.color);
        }
      const auto visible = mVisible.value(side);
      auto area = spanRect(side, visible.first, visible.second);
      painter.setPen(palette().color(QPalette::Highlight));
      painter.setBrush(Qt::NoBrush);
      painter.drawRect(area.adjusted(0, 0, -1, -1));
    }
  }
  void mousePressEvent(QMouseEvent *event) override {
    if (event->button() != Qt::LeftButton) return;
    const int side = qBound(0, int(event->position().x()) / 14, 2);
    const Span *nearest = nullptr;
    qreal distance = std::numeric_limits<qreal>::max();
    for (const auto &span : mSpans) {
      if (span.side != side) continue;
      const auto area = spanRect(side, span.first, span.count);
      const qreal next = qAbs(area.center().y() - event->position().y());
      if (next < distance) { nearest = &span; distance = next; }
    }
    if (nearest) mJump(nearest->pair, nearest->block);
  }
private:
  std::function<void(int, int)> mJump;
  QList<Span> mSpans;
  QList<int> mLines;
  QList<QPair<int, int>> mVisible;
};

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
        {
          QScopedValueRollback guard(mSyncingScroll, true);
          mEditors[side]->gotoLine(block.sourceStart);
          mEditors[1]->gotoLine(block.indexStart);
        }
        synchronizeScroll(1);
      });
    } else {
      for (int source : {0, 2}) {
        auto all = new QPushButton(source == 0 ? tr("Use all HEAD") : tr("Use all Working Tree"), pane);
        all->setObjectName(source == 0 ? "UseAllHead" : "UseAllWorking");
        connect(all, &QPushButton::clicked, this, [this, source] {
          QByteArray bytes;
          QString error;
          if (sourceBytes(source, bytes, error))
            replaceIndex(bytes, source == 0 ? mSnapshot.headExists : mSnapshot.workingExists || mEditors[2]->modify());
          else { mStatus->setText(error); MainWindow::showOperationError(this, tr("Transfer to Index"), error, mRepo.workdir().path()); }
        });
        actions->addWidget(all);
        mEditButtons << all;
      }
      mDeleteIndex = new QPushButton(Icons::get("minus"), tr("Delete from Index"), pane);
      mDeleteIndex->setObjectName("DeleteIndexDraft");
      mDeleteIndex->setToolTip(tr("Remove this file from the next commit when you Save Index. The Working Tree file is kept."));
      connect(mDeleteIndex, &QPushButton::clicked, this, [this] {
        replaceIndex({}, false);
        mStatus->setText(tr("Deletion drafted. Save Index removes the entry and keeps the Working Tree. Edit or take content to recreate the entry."));
      });
      actions->addWidget(mDeleteIndex);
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
      mNavigationDirty = true;
      updateControls();
      mDiffTimer.start();
    });
    if (side == 1) {
      connect(mEditors[side], &TextEditor::notify, this, [this](Scintilla::NotificationData *notification) {
        if (mApplying || !mReady || notification->nmhdr.code != Scintilla::Notification::Modified) return;
        const int flags = int(notification->modificationType);
        if (flags & SC_MOD_CONTAINER) {
          const bool created = notification->token == kIndexEntryCreated;
          if (!created && notification->token != kIndexEntryDeleted) return;
          mIndexExists = flags & SC_PERFORMED_UNDO ? !created : created;
        } else if ((flags & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) &&
                   !(flags & (SC_PERFORMED_UNDO | SC_PERFORMED_REDO)) && !mIndexExists) {
          mIndexExists = true;
          mEditors[1]->addUndoAction(kIndexEntryCreated, UNDO_MAY_COALESCE);
          mStatus->setText(tr("Index entry recreated in the draft. Save Index to keep it."));
        } else return;
        mNavigationDirty = true;
        updateControls();
        mDiffTimer.start();
      });
    }
    connect(mEditors[side], &TextEditor::savePointChanged, this, [this] {
      if (!mApplying) updateControls();
    });
    connect(mEditors[side], &TextEditor::focusChanged, this, [this, side](bool focused) {
      if (focused) mFocused = side;
    });
    connect(mEditors[side], &TextEditor::verticalScrolled, this,
            [this, side](int) { synchronizeScroll(side); });
    connect(mEditors[side], &TextEditor::verticalRangeChanged, this,
            [this](int, int) { if (mReady) updateOverview(); });
  }
  splitter->setSizes({480, 480, 480});
  auto content = new QHBoxLayout;
  content->addWidget(splitter, 1);
  mOverview = new IndexEditorOverview(this, [this](int pair, int block) { jumpToChange(pair, block); });
  content->addWidget(mOverview);
  layout->addLayout(content, 1);
  mStatus = new QLabel(this);
  mStatus->setObjectName("IndexEditorStatus");
  mStatus->setTextFormat(Qt::PlainText);
  mStatus->setWordWrap(true);
  mStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(mStatus);
  auto footer = new QHBoxLayout;
  mNavigationPair = new QComboBox(this);
  mNavigationPair->setObjectName("IndexEditorNavigationPair");
  mNavigationPair->addItems({tr("HEAD ↔ Index"), tr("Index ↔ Working Tree")});
  mNavigationPair->setToolTip(tr("Choose the comparison used by Previous/Next change (Shift+F6 / F6)."));
  footer->addWidget(mNavigationPair);
  mPreviousChange = new QToolButton(this);
  mPreviousChange->setObjectName("IndexEditorPreviousChange");
  mPreviousChange->setIcon(Icons::get("arrow-up"));
  mPreviousChange->setToolTip(tr("Previous change (Shift+F6)"));
  mPreviousChange->setAccessibleName(tr("Previous change"));
  footer->addWidget(mPreviousChange);
  mNextChange = new QToolButton(this);
  mNextChange->setObjectName("IndexEditorNextChange");
  mNextChange->setIcon(Icons::get("arrow-down"));
  mNextChange->setToolTip(tr("Next change (F6)"));
  mNextChange->setAccessibleName(tr("Next change"));
  footer->addWidget(mNextChange);
  mNavigationPosition = new QLabel(this);
  mNavigationPosition->setObjectName("IndexEditorNavigationPosition");
  footer->addWidget(mNavigationPosition);
  mLinkScrolling = new QCheckBox(tr("Link scrolling"), this);
  mLinkScrolling->setObjectName("IndexEditorLinkScroll");
  mLinkScrolling->setChecked(true);
  footer->addWidget(mLinkScrolling);
  connect(mNavigationPair, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          [this] { updateNavigation(); });
  connect(mPreviousChange, &QToolButton::clicked, this, [this] { navigateChange(true); });
  connect(mNextChange, &QToolButton::clicked, this, [this] { navigateChange(false); });
  connect(mLinkScrolling, &QCheckBox::toggled, this, [this](bool linked) {
    if (linked) synchronizeScroll(mScrollAnchor);
  });
  auto nextChange = new QShortcut(QKeySequence(Qt::Key_F6), this);
  connect(nextChange, &QShortcut::activated, this, [this] { navigateChange(false); });
  auto previousChange = new QShortcut(QKeySequence("Shift+F6"), this);
  connect(previousChange, &QShortcut::activated, this, [this] { navigateChange(true); });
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
  for (auto child : findChildren<QObject *>()) QObject::disconnect(child, nullptr, this, nullptr);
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
  return mReady && (mEditors[1]->modify() || mEditors[2]->modify() || mIndexExists != mSnapshot.indexExists);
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
  if (side == 1 ? !mEditors[1]->modify() && mIndexExists == mSnapshot.indexExists
                : !mEditors[2]->modify() && mSnapshot.workingExists) return;
  QByteArray bytes;
  QString error;
  if (!editorBytes(side, bytes, error)) { mStatus->setText(error); MainWindow::showOperationError(this, operation == SaveIndex ? tr("Save Index") : tr("Save Working Tree"), error, mRepo.workdir().path()); return; }
  mBusy = true;
  mOperation = operation;
  mStatus->setText(operation == SaveIndex ? tr("Saving Index…") : tr("Saving Working Tree…"));
  updateControls();
  const auto snapshot = mSnapshot;
  const bool indexExists = mIndexExists;
  mWatcher.setFuture(QtConcurrent::run([snapshot, bytes, operation, indexExists] {
    return operation == SaveIndex ? (indexExists ? git::IndexEditorState::saveIndex(snapshot, bytes)
                                               : git::IndexEditorState::removeIndex(snapshot))
                                  : git::IndexEditorState::saveWorking(snapshot, bytes);
  }));
}

void IndexEditorDialog::complete() {
  mBusy = false;
  const auto result = mWatcher.result();
  if (!result.ok()) {
    mStatus->setText(result.error); updateControls();
    MainWindow::showOperationError(this, mOperation == Load ? tr("Open Index Editor") : mOperation == SaveIndex ? tr("Save Index") : tr("Save Working Tree"), result.error, mRepo.workdir().path());
    return;
  }
  if (mOperation == Load) {
    QString texts[3], error;
    const QByteArray bytes[]{result.snapshot.head, result.snapshot.index, result.snapshot.working};
    for (int side = 0; side < 3; ++side) {
      if (!decode(bytes[side], texts[side], error)) {
        mReady = false;
        mStatus->setText(error);
        MainWindow::showOperationError(this, tr("Open Index Editor"), error, mRepo.workdir().path());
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
    mIndexExists = result.snapshot.indexExists;
    mLabels[0]->setText(result.snapshot.headExists ? tr("HEAD — read only") : tr("HEAD — file not present"));
    mStatus->setText(tr("Ready. Index and Working Tree save independently."));
  } else {
    if (mOperation == SaveIndex) mIndexExists = result.snapshot.indexExists;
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
  mSaveIndex->setEnabled(mReady && !mBusy && (mEditors[1]->modify() || mIndexExists != mSnapshot.indexExists));
  if (mDeleteIndex) mDeleteIndex->setEnabled(mReady && !mBusy && mIndexExists);
  mSaveWorking->setEnabled(mReady && !mBusy && (mEditors[2]->modify() || !mSnapshot.workingExists));
  for (auto editor : mEditors) if (editor) editor->setEnabled(mReady && !mBusy);
  for (auto button : mEditButtons) button->setEnabled(mReady && !mBusy);
  for (auto blocks : mBlocks) if (blocks) blocks->setEnabled(mReady && !mBusy && blocks->count() > 0);
  updateNavigation();
  if (mEditors[1]) {
    const bool changed = mEditors[1]->modify() || mIndexExists != mSnapshot.indexExists;
    mLabels[1]->setText((mIndexExists ? tr("Index — next commit%1") : tr("Index — file not present%1")).arg(changed ? " *" : ""));
  }
  if (mEditors[2]) mLabels[2]->setText(tr("Working Tree%1").arg(mEditors[2]->modify() ? " *" : ""));
}

void IndexEditorDialog::replaceIndex(const QByteArray &bytes, bool exists) {
  QString text, error;
  if (!decode(bytes, text, error)) { mStatus->setText(error); MainWindow::showOperationError(this, tr("Transfer to Index"), error, mRepo.workdir().path()); return; }
  const auto utf8 = text.toUtf8();
  auto editor = mEditors[1];
  const auto position = editor->currentPos();
  QScopedValueRollback guard(mApplying, true);
  editor->beginUndoAction();
  editor->setTargetRange(0, editor->textLength());
  editor->replaceTarget(utf8.size(), utf8.constData());
  if (exists != mIndexExists)
    editor->addUndoAction(exists ? kIndexEntryCreated : kIndexEntryDeleted, 0);
  editor->endUndoAction();
  editor->setSel(qMin(position, editor->textLength()), qMin(position, editor->textLength()));
  mIndexExists = exists;
  mNavigationDirty = true;
  mStatus->setText(exists ? tr("Index entry drafted. Save Index to keep it; the Working Tree is unchanged.")
                         : tr("Deletion drafted. Save Index removes the entry and keeps the Working Tree."));
  updateControls();
  rebuildBlocks();
}

void IndexEditorDialog::take(int side, bool selection) {
  if (!mReady || mBusy) return;
  QByteArray index, source;
  QString error;
  if (!editorBytes(1, index, error) || !sourceBytes(side, source, error)) {
    mStatus->setText(error);
    MainWindow::showOperationError(this, tr("Transfer to Index"), error, mRepo.workdir().path());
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
    if (!sourceBytes(side, source, error)) {
      // Debounced comparison also runs while typing. Report actual filter
      // failures once, while ordinary draft encoding validation stays inline.
      QByteArray draft;
      QString encodingError;
      if (editorBytes(side, draft, encodingError) && property("lastIndexComparisonError").toString() != error) {
        setProperty("lastIndexComparisonError", error);
        MainWindow::showOperationError(this, tr("Compare Index"), error, mRepo.workdir().path());
      }
      mStatus->setText(error); continue;
    }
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
  auto visibleBytes = [this](int side) {
    auto bytes = mEditors[side]->get_text_range(0, mEditors[side]->textLength());
    return bytes.replace("\r\n", "\n").replace('\r', '\n');
  };
  const auto visibleIndex = visibleBytes(1);
  for (int pair = 0; pair < 2; ++pair) {
    mNavigationDifferences[pair] = git::IndexEditorState::blocks(visibleIndex, visibleBytes(pair == 0 ? 0 : 2));
    if (mNavigationDifferences[pair].isEmpty()) mCurrentBlock[pair] = -1;
    else mCurrentBlock[pair] = qMin(mCurrentBlock[pair], int(mNavigationDifferences[pair].size()) - 1);
  }
  mNavigationDirty = false;
  updateControls();
  synchronizeScroll(mScrollAnchor);
  updateOverview();
}

int IndexEditorDialog::correspondingLine(int pair, int line, bool toIndex) const {
  int offset = 0;
  for (const auto &block : mNavigationDifferences[pair]) {
    const int from = toIndex ? block.sourceStart : block.indexStart;
    const int fromCount = toIndex ? block.sourceCount : block.indexCount;
    const int to = toIndex ? block.indexStart : block.sourceStart;
    const int toCount = toIndex ? block.indexCount : block.sourceCount;
    if (line < from) return line + offset;
    if (fromCount && line < from + fromCount) return to + qMin(line - from, toCount);
    offset = to + toCount - from - fromCount;
  }
  return line + offset;
}

void IndexEditorDialog::synchronizeScroll(int side) {
  if (!mReady || mBusy || mApplying || mSyncingScroll) return;
  mScrollAnchor = side;
  if (mLinkScrolling->isChecked() && !mNavigationDirty) {
    QScopedValueRollback guard(mSyncingScroll, true);
    const int visible = mEditors[side]->firstVisibleLine();
    const int line = mEditors[side]->docLineFromVisible(visible);
    const int subline = visible - mEditors[side]->visibleFromDocLine(line);
    const int indexLine = side == 1 ? line : correspondingLine(side == 0 ? 0 : 1, line, true);
    for (int target = 0; target < 3; ++target) {
      if (target == side) continue;
      int next = target == 1 ? indexLine : correspondingLine(target == 0 ? 0 : 1, indexLine, false);
      next = qBound(0, next, int(mEditors[target]->lineCount()) - 1);
      const int wrapped = qMax(0, qMin(subline, int(mEditors[target]->wrapCount(next)) - 1));
      mEditors[target]->setFirstVisibleLine(mEditors[target]->visibleFromDocLine(next) + wrapped);
    }
  }
  updateOverview();
}

void IndexEditorDialog::updateNavigation() {
  if (!mNavigationPair) return;
  const int pair = mNavigationPair->currentIndex();
  const int count = mNavigationDifferences[pair].size();
  const bool enabled = mReady && !mBusy && !mNavigationDirty;
  mNavigationPair->setEnabled(mReady && !mBusy);
  mPreviousChange->setEnabled(enabled && count > 0);
  mNextChange->setEnabled(enabled && count > 0);
  mLinkScrolling->setEnabled(mReady && !mBusy);
  mOverview->setEnabled(enabled);
  mNavigationPosition->setText(tr("%1 / %2").arg(mCurrentBlock[pair] + 1).arg(count));
}

void IndexEditorDialog::navigateChange(bool previous) {
  if (!mReady || mBusy) return;
  if (mNavigationDirty) rebuildBlocks();
  const int pair = mNavigationPair->currentIndex();
  const int count = mNavigationDifferences[pair].size();
  if (!count) return;
  int block = mCurrentBlock[pair];
  block = block < 0 ? (previous ? count - 1 : 0) : (block + (previous ? -1 : 1) + count) % count;
  jumpToChange(pair, block);
}

void IndexEditorDialog::jumpToChange(int pair, int block) {
  if (!mReady || mBusy || mNavigationDirty || block < 0 || block >= mNavigationDifferences[pair].size()) return;
  const auto &change = mNavigationDifferences[pair][block];
  mCurrentBlock[pair] = block;
  mNavigationPair->setCurrentIndex(pair);
  const int lines[]{pair == 0 ? change.sourceStart : correspondingLine(0, change.indexStart, false),
                    change.indexStart,
                    pair == 1 ? change.sourceStart : correspondingLine(1, change.indexStart, false)};
  QScopedValueRollback guard(mSyncingScroll, true);
  const int anchor = qMax(0, change.indexStart - 3);
  for (int side = 0; side < 3; ++side) {
    const int line = qBound(0, lines[side], int(mEditors[side]->lineCount()) - 1);
    mEditors[side]->ensureVisible(line);
    mEditors[side]->gotoLine(line);
    const int top = side == 1 ? anchor : correspondingLine(side == 0 ? 0 : 1, anchor, false);
    mEditors[side]->setFirstVisibleLine(mEditors[side]->visibleFromDocLine(
        qBound(0, top, int(mEditors[side]->lineCount()) - 1)));
  }
  for (int row = 0; row < mDifferences[pair].size(); ++row)
    if (mDifferences[pair][row].indexStart == change.indexStart && mDifferences[pair][row].indexCount == change.indexCount) {
      mBlocks[pair]->setCurrentIndex(row);
      break;
    }
  updateNavigation();
  updateOverview();
}

void IndexEditorDialog::updateOverview() {
  if (!mReady || !mOverview) return;
  QList<IndexEditorOverview::Span> spans;
  QList<int> lines;
  QList<QPair<int, int>> visible;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (int side = 0; side < 3; ++side) {
    lines << int(mEditors[side]->lineCount());
    const int first = mEditors[side]->docLineFromVisible(mEditors[side]->firstVisibleLine());
    const int last = mEditors[side]->docLineFromVisible(mEditors[side]->firstVisibleLine() + mEditors[side]->linesOnScreen());
    visible << qMakePair(first, qMax(1, last - first));
  }
  for (int pair = 0; pair < 2; ++pair) {
    const QColor color(pair == 0 ? (dark ? "#c6a654" : "#d1a43e") : (dark ? "#6ab87b" : "#55a96b"));
    for (int block = 0; block < mNavigationDifferences[pair].size(); ++block) {
      const auto &change = mNavigationDifferences[pair][block];
      spans << IndexEditorOverview::Span{1, pair, block, change.indexStart, change.indexCount, color};
      spans << IndexEditorOverview::Span{pair == 0 ? 0 : 2, pair, block, change.sourceStart, change.sourceCount, color};
    }
  }
  mOverview->setContent(std::move(spans), std::move(lines), std::move(visible));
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
