// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictSolverDialog.h"
#include "Icons.h"
#include "MainWindow.h"
#include "editor/TextEditor.h"
#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace {
QString decode(const QByteArray &bytes) {
  // Preserve an initial BOM as editable content in Scintilla.
  return QString::fromUtf8(QByteArray(" ") + bytes).mid(1);
}
bool editable(const QByteArray &bytes) {
  return bytes.size() <= 8 * 1024 * 1024 && !bytes.contains('\0') && decode(bytes).toUtf8() == bytes;
}
void display(TextEditor *editor, const QString &path, const git::ConflictVersion &v) {
  editor->setReadOnly(false);
  editor->load(path, !v.exists ? QObject::tr("[File absent — this version deletes the result]")
               : editable(v.bytes) ? decode(v.bytes)
               : QObject::tr("[Binary, non-UTF-8 or large file: %1 bytes. Choose the whole file to retain exact bytes.]").arg(v.bytes.size()));
  editor->setWrapMode(SC_WRAP_NONE);
  editor->setReadOnly(true);
}
int lineBoundary(TextEditor *editor, int line) {
  return line <= 0 ? 0 : line >= editor->lineCount() ? editor->textLength() : editor->positionFromLine(line);
}
int marker(DiffConnections::Kind kind) {
  return 20 + int(kind);
}
void mark(TextEditor *editor, int first, int count, DiffConnections::Kind kind) {
  const int last = qMin(first + count, int(editor->lineCount()));
  for (int row = qMax(0, first); row < last; ++row) editor->markerAdd(row, marker(kind));
}
}

ConflictSolverDialog::ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent)
    : QDialog(parent, Qt::Window), mRepo(repo) {
  setObjectName("ConflictSolverDialog");
  setWindowTitle(tr("Resolve Conflicts — %1").arg(path));
  setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
  setWindowModality(Qt::WindowModal);
  resize(1400, 900);
  setWindowState(windowState() | Qt::WindowMaximized);
  const auto error = git::ConflictSolverState::load(repo.workdir().path(), path, mSnapshot);
  mReady = error.isEmpty();
  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(5);

  auto hint = new QLabel(tr("%1 · %2 — edit the complete Result, or take a version of the selected change. Save Working keeps the Index unresolved; Save and Mark Resolved stages the result.").arg(mSnapshot.operationLabel, path), this);
  hint->setObjectName("ConflictExplanation");
  hint->setTextFormat(Qt::PlainText); hint->setWordWrap(true); layout->addWidget(hint);
  if (mSnapshot.operationLabel.contains("rebase", Qt::CaseInsensitive)) {
    auto inversion = new QLabel(tr("Rebase: Left is the target history already rebased onto; Right is your commit being replayed. Git's ‘ours’ / ‘theirs’ names are reversed from the original branch viewpoint."), this);
    inversion->setObjectName("ConflictRebaseExplanation"); inversion->setWordWrap(true); layout->addWidget(inversion);
  }

  auto navigation = new QHBoxLayout;
  navigation->setSpacing(4);
  auto button = [this](QHBoxLayout *row, const QString &name, const QString &id, const QString &icon = QString()) {
    auto control = new QPushButton(name, this);
    control->setObjectName(id); control->setAutoDefault(false);
    if (!icon.isEmpty()) control->setIcon(Icons::get(icon));
    row->addWidget(control);
    return control;
  };
  mPreviousChange = button(navigation, tr("Prev. Change"), "ConflictPreviousChange", "arrow-up");
  mNextChange = button(navigation, tr("Next Change"), "ConflictNextChange", "arrow-down");
  mChangeStatus = new QLabel(this); mChangeStatus->setObjectName("ConflictChangePosition"); navigation->addWidget(mChangeStatus);
  navigation->addStretch();
  mPrevious = button(navigation, tr("Prev. Conflict"), "ConflictPrevious", "arrow-up");
  mNext = button(navigation, tr("Next Conflict"), "ConflictNext", "arrow-down");
  mBlocks = new QComboBox(this); mBlocks->setObjectName("ConflictBlocks");
  mBlocks->setMinimumContentsLength(18); mBlocks->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  navigation->addWidget(mBlocks, 1);
  layout->addLayout(navigation);

  auto choices = new QHBoxLayout;
  choices->setSpacing(4);
  auto undo = button(choices, tr("Undo"), "ConflictUndo");
  auto redo = button(choices, tr("Redo"), "ConflictRedo");
  const QStringList takeNames{tr("Take Left"), tr("Take Right"), tr("Both: Left → Right"), tr("Both: Right → Left")};
  const QStringList takeIds{"ConflictTakeLeft", "ConflictTakeRight", "ConflictTakeBoth", "ConflictTakeBothReverse"};
  for (int side = 0; side < 4; ++side) {
    mTake[side] = button(choices, takeNames[side], takeIds[side],
        side == 0 ? "chevron-right" : side == 1 ? "chevron-left" : QString());
    connect(mTake[side], &QPushButton::clicked, this, [this, side] { takeBlock(side); });
  }
  auto whole = new QToolButton(this); whole->setText(tr("Replace Entire File…")); whole->setPopupMode(QToolButton::InstantPopup);
  whole->setObjectName("ConflictWholeFileMenu");
  auto menu = new QMenu(whole); whole->setMenu(menu);
  const QStringList wholeNames{tr("Replace entire file with Base"), tr("Replace entire file with Left"), tr("Replace entire file with Right"), tr("Restore original Working draft")};
  const QStringList ids{"ConflictUseBase", "ConflictUseOurs", "ConflictUseTheirs", "ConflictUseWorking"};
  const git::ConflictVersion versions[]{mSnapshot.base, mSnapshot.ours, mSnapshot.theirs, mSnapshot.working};
  for (int side = 0; side < 4; ++side) {
    // Keep the original actions and object names available in the menu.
    auto action = new QWidgetAction(menu);
    auto choose = new QPushButton(wholeNames[side], menu);
    choose->setObjectName(ids[side]); choose->setEnabled(mReady);
    action->setDefaultWidget(choose); menu->addAction(action);
    connect(choose, &QPushButton::clicked, this, [this, menu, version = versions[side]] { menu->hide(); use(version); });
  }
  choices->addStretch();
  layout->addLayout(choices);
  // Keep the merge decisions and the presentation controls on separate
  // compact rows: neither set of actions is truncated on a narrow screen.
  auto presentation = new QHBoxLayout;
  presentation->setSpacing(4);
  mLayoutMode = new QComboBox(this); mLayoutMode->setObjectName("ConflictLayout");
  mLayoutMode->addItems({tr("All Panes"), tr("Left + Result"), tr("Result + Right"), tr("Result Below")});
  presentation->addWidget(new QLabel(tr("Layout:"), this));
  presentation->addWidget(mLayoutMode);
  mShowBase = new QCheckBox(tr("Show Base"), this); mShowBase->setObjectName("ConflictShowBase"); presentation->addWidget(mShowBase);
  mLinkScroll = new QCheckBox(tr("Link scrolling"), this); mLinkScroll->setObjectName("ConflictLinkScrolling");
  mLinkScroll->setChecked(true); presentation->addWidget(mLinkScroll);
  presentation->addStretch(); presentation->addWidget(whole);
  layout->addLayout(presentation);

  // All editors retain the complete document and their native state in every
  // layout. Reposition the existing widgets instead of recreating a draft.
  mSplitter = new QSplitter(Qt::Vertical, this);
  mSplitter->setChildrenCollapsible(false); layout->addWidget(mSplitter, 1);
  mWorkspace = new QWidget(mSplitter);
  mGrid = new QGridLayout(mWorkspace);
  mGrid->setContentsMargins(0, 0, 0, 0);
  mGrid->setHorizontalSpacing(0); mGrid->setVerticalSpacing(4);
  mBasePane = new QWidget(mSplitter);
  auto baseColumn = new QVBoxLayout(mBasePane); baseColumn->setContentsMargins(0, 0, 0, 0);
  const QStringList labels{tr("Left — %1").arg(mSnapshot.oursLabel),
      tr("Right — %1").arg(mSnapshot.theirsLabel), tr("Base — %1").arg(mSnapshot.baseLabel),
      tr("Working Result — editable merged file")};
  const QStringList labelIds{"ConflictLeftLabel", "ConflictRightLabel", "ConflictBaseLabel", "ConflictResultLabel"};
  const QStringList editorIds{"ConflictOurs", "ConflictTheirs", "ConflictBase", "ConflictResult"};
  for (int side = 0; side < 4; ++side) {
    auto pane = side == 2 ? mBasePane : mWorkspace;
    auto label = mLabels[side] = new QLabel(labels[side], pane);
    label->setObjectName(labelIds[side]); label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true); label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto text = new TextEditor(pane);
    if (side == 3) mEditor = text; else mAlternatives[side] = text;
    text->setObjectName(editorIds[side]);
    text->setStatusDiff(false); text->setReadOnly(true); text->setMarginWidthN(TextEditor::LineNumber, 42);
    text->setWrapMode(SC_WRAP_NONE); text->setMinimumWidth(0);
    text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    if (side == 3) text->setSelAlpha(90);
    // No artificial placeholder lines: each editor keeps its source line
    // coordinates, and the linked viewport is mapped by the comparisons.
    connect(text, &TextEditor::settingsChanged, this, [text, side] {
      text->setWrapMode(SC_WRAP_NONE);
      if (side == 3) text->setSelAlpha(90);
    });
    connect(text, &TextEditor::verticalScrolled, this, [this, side](int) { observeScroll(side); });
    connect(text, &TextEditor::updateUi, this, [this, side](Scintilla::Update) { observeScroll(side); });
    connect(text, &TextEditor::painted, this, [this, side] { observeScroll(side); });
    if (side == 2) { baseColumn->addWidget(label); baseColumn->addWidget(text, 1); }
  }
  for (int side = 0; side < 2; ++side) {
    mConnections[side] = new DiffConnections(mWorkspace, [this, side](QPainter &painter, const QRect &rect) {
      paintConnections(side, painter, rect);
    });
    mConnections[side]->setObjectName(side == 0 ? "ConflictLeftConnections" : "ConflictRightConnections");
  }
  mSplitter->addWidget(mWorkspace);
  mSplitter->addWidget(mBasePane);
  mBasePane->hide();
  updateLayout();
  connect(mLayoutMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { updateLayout(); });
  connect(mShowBase, &QCheckBox::toggled, this, [this](bool shown) {
    mBasePane->setVisible(shown);
    if (shown) mSplitter->setSizes({700, 270});
    scheduleLayoutSync();
  });
  connect(mLinkScroll, &QCheckBox::toggled, this, [this](bool checked) {
    if (checked) synchronizeScroll(3);
  });
  connect(undo, &QPushButton::clicked, mEditor, [this] { if (mEditable) mEditor->undo(); });
  connect(redo, &QPushButton::clicked, mEditor, [this] { if (mEditable) mEditor->redo(); });

  mStatus = new QLabel(this); mStatus->setObjectName("ConflictStatus"); mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText); layout->addWidget(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  mSaveWorking = buttons->addButton(tr("Save Working"), QDialogButtonBox::ActionRole); mSaveWorking->setObjectName("ConflictSaveWorking");
  mSaveWorking->setToolTip(tr("Save the Result to Working without staging or marking the conflict resolved (Ctrl+S)."));
  mSaveWorking->setAutoDefault(false); mSaveWorking->setDefault(false);
  connect(mSaveWorking, &QPushButton::clicked, this, [this] { saveWorking(); });
  auto saveKey = new QShortcut(QKeySequence::Save, this);
  connect(saveKey, &QShortcut::activated, this, [this] { saveWorking(); });
  mSave = buttons->addButton(tr("Save and Mark Resolved"), QDialogButtonBox::AcceptRole); mSave->setObjectName("ConflictSaveResolved");
  mSave->setAutoDefault(false); mSave->setDefault(false);
  connect(mSave, &QPushButton::clicked, this, &ConflictSolverDialog::save);
  connect(buttons, &QDialogButtonBox::rejected, this, &ConflictSolverDialog::reject); layout->addWidget(buttons);
  connect(mBlocks, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) { selectBlock(index); });
  connect(mPrevious, &QPushButton::clicked, this, [this] { navigateConflict(true); });
  connect(mNext, &QPushButton::clicked, this, [this] { navigateConflict(false); });
  connect(mPreviousChange, &QPushButton::clicked, this, [this] { navigateChange(true); });
  connect(mNextChange, &QPushButton::clicked, this, [this] { navigateChange(false); });
  connect(new QShortcut(QKeySequence(Qt::Key_F6), this), &QShortcut::activated, this, [this] { navigateChange(false); });
  connect(new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F6), this), &QShortcut::activated, this, [this] { navigateChange(true); });
  mComparisonTimer.setSingleShot(true); mComparisonTimer.setInterval(80);
  connect(&mComparisonTimer, &QTimer::timeout, this, &ConflictSolverDialog::rebuildComparisons);
  connect(mEditor, &TextEditor::notify, this, [this](Scintilla::NotificationData *notification) {
    if (mApplying || notification->nmhdr.code != Scintilla::Notification::Modified) return;
    if (int(notification->modificationType) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) rebuildBlocks(false);
  });
  if (mReady) {
    QScopedValueRollback guard(mApplying, true);
    const git::ConflictVersion sources[]{mSnapshot.ours, mSnapshot.theirs, mSnapshot.base};
    for (int side = 0; side < 3; ++side)
      display(mAlternatives[side], path, sources[side]);
    mResult = mSnapshot.working; mEditable = mResult.exists && editable(mResult.bytes);
    display(mEditor, path, mResult); mEditor->setReadOnly(!mEditable);
    rebuildBlocks(); selectBlock(mConflicts.isEmpty() ? -1 : 0);
  } else {
    updateNavigation();
    mSave->setEnabled(false); mSaveWorking->setEnabled(false); mStatus->setText(error);
    MainWindow::showOperationError(this, tr("Open Conflict Solver"), error, mRepo.workdir().path());
  }
}
ConflictSolverDialog::~ConflictSolverDialog() {
  // Child teardown must not rebuild blocks after the draft members disappear.
  mComparisonTimer.stop();
  disconnect(&mComparisonTimer, nullptr, this, nullptr);
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
}
QByteArray ConflictSolverDialog::draftBytes() const { return mEditable ? mEditor->get_text_range(0, mEditor->textLength()) : mResult.bytes; }
bool ConflictSolverDialog::dirty() const { return mResult.exists != mSnapshot.working.exists || mResult.mode != mSnapshot.working.mode || draftBytes() != mSnapshot.working.bytes; }
void ConflictSolverDialog::reject() {
  if (mReady && dirty()) {
    const auto answer = QMessageBox::question(this, tr("Save Conflict Draft?"), tr("Save your choices and edits to Working before closing? Unresolved conflicts will remain in the Index."), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel || (answer == QMessageBox::Save && !saveWorking())) return;
  }
  QDialog::reject();
}
void ConflictSolverDialog::use(const git::ConflictVersion &version) {
  if (dirty() && QMessageBox::question(this, tr("Replace Entire Result?"), tr("This replaces the entire result, including clean context and your current draft. Replace it?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
  QScopedValueRollback guard(mApplying, true);
  const bool nextEditable = version.exists && editable(version.bytes);
  if (mEditable && nextEditable) {
    mEditor->beginUndoAction(); mEditor->setTargetRange(0, mEditor->textLength()); mEditor->replaceTarget(version.bytes.size(), version.bytes.constData()); mEditor->endUndoAction();
  } else { display(mEditor, mSnapshot.path, version); }
  mResult = version; mEditable = nextEditable; mEditor->setReadOnly(!mEditable);
  rebuildBlocks(); selectBlock(mConflicts.isEmpty() ? -1 : 0);
}
void ConflictSolverDialog::rebuildBlocks(bool immediate) {
  if (!mReady) return;
  // Marker updates emit notifications of their own; do not treat them as a
  // document edit. Parse conflict markers now (save and block actions must be
  // exact immediately) and debounce the more expensive whole-file comparison.
  QScopedValueRollback guard(mApplying, true);
  const int previous = mActive;
  const auto bytes = draftBytes();
  mConflicts = mEditable ? git::ConflictSolverState::conflictBlocks(bytes, mSnapshot) : QVector<git::ConflictBlock>{};
  const bool markersRemain = mEditable && git::ConflictSolverState::hasConflictMarkers(bytes, mSnapshot.markerSize);
  { const QSignalBlocker blocker(mBlocks); mBlocks->clear();
    for (int i = 0; i < mConflicts.size(); ++i)
      mBlocks->addItem(tr("Conflict %1 · line %2").arg(i + 1).arg(mEditor->lineFromPosition(mConflicts[i].start) + 1));
  }
  mComparisonDirty = true; mCurrentChange = -1;
  mScrollAnchor = 3;
  selectBlock(previous < 0 || mConflicts.isEmpty() ? -1 : qMin(previous, int(mConflicts.size()) - 1), false);
  mSave->setEnabled(mReady && !markersRemain);
  mSaveWorking->setEnabled(mReady && dirty());
  mStatus->setText(!mResult.exists ? tr("Result deletes this file. Save and Mark Resolved confirms the deletion.")
      : !mEditable ? tr("Exact source bytes retained. Save Working saves only the file; Save and Mark Resolved also stages it.")
      : mConflicts.isEmpty() && markersRemain ? tr("Incomplete conflict markers remain. You can Save Working and finish later. Remove the markers before Save and Mark Resolved.")
      : mConflicts.isEmpty() ? tr("0 unresolved conflicts. Review the Result, then Save and Mark Resolved. Save Working leaves the Index unresolved.")
      : tr("%1 unresolved conflict(s). Red spans mark unresolved conflicts; other colors mark ordinary differences.").arg(mConflicts.size()));
  mStatus->setText(mStatus->text() + " " + (dirty() ? tr("Unsaved changes.") : tr("Working contains this draft; the Index is still unresolved.")));
  if (immediate) rebuildComparisons();
  else {
    // Disable stale comparison controls while offsets change. Repainting
    // the full-file marker ranges is part of the debounced comparison too.
    updateGutters(); mComparisonTimer.start();
  }
}

void ConflictSolverDialog::rebuildComparisons() {
  mComparisonTimer.stop();
  if (!mReady || !mComparisonDirty) return;
  QScopedValueRollback guard(mApplying, true);
  const auto bytes = draftBytes();
  const git::ConflictVersion sources[]{mSnapshot.ours, mSnapshot.theirs, mSnapshot.base};
  for (int side = 0; side < 3; ++side) {
    mComparable[side] = mEditable && sources[side].exists && editable(sources[side].bytes);
    mComparisons[side] = mComparable[side] ? conflict::compare(sources[side].bytes, bytes, mConflicts, side) : conflict::Comparison{};
  }
  mChanges.clear();
  // Every marker conflict is navigable even when a source is absent or binary.
  for (int i = 0; i < mConflicts.size(); ++i) {
    const auto &block = mConflicts[i];
    const int first = mEditor->lineFromPosition(block.start);
    const int last = mEditor->lineFromPosition(block.start + block.length - 1);
    mChanges.append({first, last - first + 1, i});
  }
  // Ordinary spans are individually selectable; combine matching result
  // ranges so Left or Right can be chosen from either comparison.
  for (int side = 0; side < 2; ++side) {
    const auto &spans = mComparisons[side].spans;
    for (int i = 0; i < spans.size(); ++i) {
      const auto &span = spans[i];
      if (span.conflictIndex >= 0) continue;
      Change change{span.resultStart, span.resultCount};
      if (side == 0) change.left = i; else change.right = i;
      mChanges.append(change);
    }
  }
  std::sort(mChanges.begin(), mChanges.end(), [](const Change &a, const Change &b) {
    if (a.line != b.line) return a.line < b.line;
    if (a.count != b.count) return a.count < b.count;
    return a.conflict < b.conflict;
  });
  QVector<Change> grouped;
  grouped.reserve(mChanges.size());
  for (const auto &change : mChanges) {
    if (!grouped.isEmpty() && grouped.last().conflict < 0 && change.conflict < 0 &&
        grouped.last().line == change.line && grouped.last().count == change.count) {
      if (change.left >= 0) grouped.last().left = change.left;
      if (change.right >= 0) grouped.last().right = change.right;
    } else grouped.append(change);
  }
  mChanges = std::move(grouped);
  mComparisonDirty = false;
  mCurrentChange = -1;
  if (mActive >= 0)
    for (int i = 0; i < mChanges.size(); ++i)
      if (mChanges[i].conflict == mActive) { mCurrentChange = i; break; }
  markChanges();
  updateNavigation();
  updateGutters();
  scheduleLayoutSync();
}

TextEditor *ConflictSolverDialog::editor(int side) const {
  return side == 3 ? mEditor : mAlternatives[side];
}

void ConflictSolverDialog::updateLayout() {
  QScopedValueRollback guard(mSyncing, true);
  for (int side : {0, 1, 3}) {
    mGrid->removeWidget(mLabels[side]); mLabels[side]->hide();
    mGrid->removeWidget(editor(side)); editor(side)->hide();
  }
  for (auto gutter : mConnections) { mGrid->removeWidget(gutter); gutter->hide(); }
  for (int col = 0; col < 5; ++col) mGrid->setColumnStretch(col, 0);
  for (int row = 0; row < 4; ++row) mGrid->setRowStretch(row, 0);
  auto add = [this](int side, int row, int col, int width = 1) {
    mGrid->addWidget(mLabels[side], row, col, 1, width);
    mGrid->addWidget(editor(side), row + 1, col, 1, width);
    mLabels[side]->show(); editor(side)->show();
    // Stretch each logical editor equally; the gutters remain fixed width.
    for (int column = col; column < col + width; ++column) mGrid->setColumnStretch(column, 1);
    mGrid->setRowStretch(row + 1, 1);
  };
  auto gutter = [this](int side, int column) {
    mGrid->addWidget(mConnections[side], 1, column); mConnections[side]->show();
  };
  switch (mLayoutMode->currentIndex()) {
  case 1: add(0, 0, 0); gutter(0, 1); add(3, 0, 2); break;
  case 2: add(3, 0, 0); gutter(1, 1); add(1, 0, 2); break;
  case 3: add(0, 0, 0); add(1, 0, 1); add(3, 2, 0, 2); break;
  default: add(0, 0, 0); gutter(0, 1); add(3, 0, 2); gutter(1, 3); add(1, 0, 4); break;
  }
  mGrid->activate();
  scheduleLayoutSync();
}

void ConflictSolverDialog::markChanges() {
  QScopedValueRollback guard(mApplying, true);
  for (int side = 0; side < 4; ++side) {
    auto text = editor(side);
    for (auto kind : {DiffConnections::Replacement, DiffConnections::Addition,
                      DiffConnections::Deletion, DiffConnections::Conflict}) {
      const auto color = DiffConnections::fillColor(palette(), kind);
      const int id = marker(kind);
      text->markerDeleteAll(id); text->markerDefine(id, SC_MARK_BACKGROUND);
      text->markerSetBack(id, color.red() | (color.green() << 8) | (color.blue() << 16));
    }
  }
  if (!mComparisonDirty) {
    for (int side = 0; side < 3; ++side)
      for (const auto &span : mComparisons[side].spans) {
        mark(editor(side), span.sourceStart, span.sourceCount, span.kind);
        if (side != 2 && span.conflictIndex < 0)
          mark(mEditor, span.resultStart, span.resultCount, span.kind);
      }
  }
  for (const auto &block : mConflicts) {
    const int first = mEditor->lineFromPosition(block.start);
    const int last = mEditor->lineFromPosition(block.start + block.length - 1);
    mark(mEditor, first, last - first + 1, DiffConnections::Conflict);
  }
}

qreal ConflictSolverDialog::boundaryY(int side, int line, const DiffConnections *gutter) const {
  const auto text = editor(side);
  const int first = text->docLineFromVisible(text->firstVisibleLine());
  const qreal offset = text->viewport()->mapTo(mWorkspace, QPoint()).y() - gutter->y();
  // Wrapping is disabled: the native document has exactly one visible row per
  // source line. Use the viewport boundary directly even for off-screen spans.
  return offset + qreal(line - first) * text->textHeightF(0);
}

void ConflictSolverDialog::paintConnections(int side, QPainter &painter, const QRect &rect) {
  if (!mReady || mComparisonDirty || !mComparable[side]) return;
  const auto gutter = mConnections[side];
  for (const auto &span : mComparisons[side].spans) {
    const qreal sourceTop = boundaryY(side, span.sourceStart, gutter);
    const qreal sourceBottom = boundaryY(side, span.sourceStart + span.sourceCount, gutter);
    const qreal resultTop = boundaryY(3, span.resultStart, gutter);
    const qreal resultBottom = boundaryY(3, span.resultStart + span.resultCount, gutter);
    if (side == 0) DiffConnections::paintSpan(painter, palette(), rect, sourceTop, sourceBottom, resultTop, resultBottom, span.kind);
    else DiffConnections::paintSpan(painter, palette(), rect, resultTop, resultBottom, sourceTop, sourceBottom, span.kind);
  }
}

void ConflictSolverDialog::updateGutters() {
  if (!mConnections[0]) return;
  for (int side = 0; side < 2; ++side) {
    auto gutter = mConnections[side];
    auto &buttons = mGutterButtons[side];
    int used = 0;
    if (mReady && !mComparisonDirty && mComparable[side] && gutter->isVisible()) {
      const auto &spans = mComparisons[side].spans;
      for (int i = 0; i < spans.size(); ++i) {
        const auto &span = spans[i];
        // Put the clickable arrow next to the corresponding Source span. If
        // a long span crosses the viewport, keep the button within its visible portion.
        const qreal top = boundaryY(side, span.sourceStart, gutter);
        const qreal bottom = boundaryY(side, span.sourceStart + span.sourceCount, gutter);
        const int height = qMin(26, qMax(18, int(editor(side)->textHeightF(0))));
        if (qMax(top + height, bottom) <= 0 || top >= gutter->height() || gutter->height() < height) continue;
        const int y = qBound(0, int((qMax(0., top) + qMin(qreal(gutter->height()), qMax(top + height, bottom)) - height) / 2), gutter->height() - height);
        if (used == buttons.size()) {
          auto button = new QPushButton(gutter);
          button->setFlat(true); button->setAutoDefault(false);
          button->setCursor(Qt::PointingHandCursor);
          button->setIcon(Icons::get(side == 0 ? "chevron-right" : "chevron-left"));
          connect(button, &QPushButton::clicked, this, [this, side, button] {
            if (mComparisonDirty) return;
            const int index = button->property("spanIndex").toInt();
            takeSpan(side, index);
          });
          buttons.append(button);
        }
        auto button = buttons[used++];
        const auto prefix = side == 0 ? QStringLiteral("ConflictAcceptLeft") : QStringLiteral("ConflictAcceptRight");
        button->setObjectName(span.conflictIndex >= 0 ? prefix + "_" + QString::number(span.conflictIndex)
                                                     : prefix + "Change_" + QString::number(i));
        button->setProperty("spanIndex", i);
        button->setToolTip(span.conflictIndex >= 0
            ? (side == 0 ? tr("Resolve this conflict with Left") : tr("Resolve this conflict with Right"))
            : (side == 0 ? tr("Replace this Result change with Left") : tr("Replace this Result change with Right")));
        const QRect geometry(side == 0 ? 1 : gutter->width() - height - 1, y, height, height);
        if (button->geometry() != geometry) button->setGeometry(geometry);
        button->show();
      }
    }
    for (int i = used; i < buttons.size(); ++i) {
      buttons[i]->hide(); buttons[i]->setObjectName(QString());
    }
    gutter->update();
  }
}

void ConflictSolverDialog::observeScroll(int side) {
  if (!mEditor || !mConnections[0]) return;
  const int top = editor(side)->firstVisibleLine();
  if (top == mObservedTop[side]) return;
  mObservedTop[side] = top;
  if (!mApplying && !mSyncing && editor(side)->isVisible()) {
    // A native scroll can arrive before the pending layout callback. Remember
    // that newer anchor instead of restoring the old Result position when
    // the timer fires. Geometry-induced changes are guarded at their source.
    mScrollAnchor = side;
    if (!mRelayoutPending) synchronizeScroll(side);
  }
}

void ConflictSolverDialog::synchronizeScroll(int side) {
  if (!mReady || mComparisonDirty || mApplying || mSyncing || mRelayoutPending) return;
  if (mLinkScroll->isChecked() && (side == 3 || mComparable[side])) {
    QScopedValueRollback guard(mSyncing, true);
    const int from = editor(side)->docLineFromVisible(editor(side)->firstVisibleLine());
    const int result = side == 3 ? from : conflict::mapLine(mComparisons[side], false, from);
    for (int target = 0; target < 4; ++target) {
      if (target == side || (target < 3 && !mComparable[target]) || !editor(target)->isVisible()) continue;
      auto text = editor(target);
      const int line = qBound(0, target == 3 ? result : conflict::mapLine(mComparisons[target], true, result),
                              qMax(0, int(text->lineCount()) - 1));
      // Do not set all native scrollbar values to the same number: an
      // insertion/deletion changes the document correspondence.
      text->setFirstVisibleLine(text->visibleFromDocLine(line));
    }
  }
  for (int target = 0; target < 4; ++target) mObservedTop[target] = editor(target)->firstVisibleLine();
  updateGutters();
}

void ConflictSolverDialog::scheduleLayoutSync() {
  if (mRelayoutPending || !mEditor || !mConnections[0]) return;
  mRelayoutPending = true;
  QTimer::singleShot(0, this, [this] {
    if (!mRelayoutPending) return;
    mRelayoutPending = false;
    if (mReady) synchronizeScroll(editor(mScrollAnchor)->isVisible() ? mScrollAnchor : 3);
    updateGutters();
  });
}
void ConflictSolverDialog::resizeEvent(QResizeEvent *event) {
  QScopedValueRollback guard(mSyncing, true);
  QDialog::resizeEvent(event); scheduleLayoutSync();
}
void ConflictSolverDialog::showEvent(QShowEvent *event) {
  QScopedValueRollback guard(mSyncing, true);
  QDialog::showEvent(event); scheduleLayoutSync(); updateGutters();
}

void ConflictSolverDialog::updateNavigation() {
  const bool active = mReady && mEditable && mActive >= 0 && mActive < mConflicts.size();
  const bool ordinary = mReady && mEditable && !mComparisonDirty && !active &&
      mCurrentChange >= 0 && mCurrentChange < mChanges.size();
  mTake[0]->setEnabled(active || (ordinary && mChanges[mCurrentChange].left >= 0));
  mTake[1]->setEnabled(active || (ordinary && mChanges[mCurrentChange].right >= 0));
  mTake[2]->setEnabled(active); mTake[3]->setEnabled(active);
  mPrevious->setEnabled(mReady && !mConflicts.isEmpty());
  mNext->setEnabled(mReady && !mConflicts.isEmpty());
  // Navigation refreshes the comparison synchronously if there is a pending
  // debounced update, so a quick key press never acts on old byte positions.
  const bool canNavigate = mReady && mEditable && (mComparisonDirty || !mChanges.isEmpty());
  mPreviousChange->setEnabled(canNavigate); mNextChange->setEnabled(canNavigate);
  mChangeStatus->setText(mComparisonDirty && mReady ? tr("Updating changes…") :
      tr("Change %1 / %2").arg(mCurrentChange + 1).arg(mChanges.size()));
}

void ConflictSolverDialog::navigateTo(int start, int length) {
  {
    QScopedValueRollback guard(mSyncing, true);
    mEditor->setSel(start, start + length);
    const int line = mEditor->lineFromPosition(start);
    mEditor->ensureVisible(line);
    mEditor->setFirstVisibleLine(qMax(0, line - 3));
    mScrollAnchor = 3;
    for (int side = 0; side < 4; ++side) mObservedTop[side] = editor(side)->firstVisibleLine();
  }
  // Navigation is explicit, not a delayed layout restore. Finish its
  // correspondence update now when the dialog is already shown, so a
  // subsequent native scroll cannot be lost behind a queued relayout.
  if (isVisible() && !mApplying) mRelayoutPending = false;
  synchronizeScroll(3);
  updateGutters();
}

void ConflictSolverDialog::selectBlock(int index, bool navigate) {
  const bool active = index >= 0 && index < mConflicts.size();
  mActive = active ? index : -1;
  { const QSignalBlocker blocker(mBlocks); mBlocks->setCurrentIndex(mActive); }
  mCurrentChange = -1;
  if (active && !mComparisonDirty)
    for (int i = 0; i < mChanges.size(); ++i)
      if (mChanges[i].conflict == index) { mCurrentChange = i; break; }
  updateNavigation();
  if (active && navigate) {
    const auto block = mConflicts[index];
    navigateTo(block.start, block.length);
  }
}

void ConflictSolverDialog::navigateConflict(bool previous) {
  if (mConflicts.isEmpty()) return;
  const int count = mConflicts.size();
  if (mActive >= 0) { selectBlock((mActive + (previous ? -1 : 1) + count) % count); return; }
  const int position = mEditor->currentPos();
  if (previous) {
    for (int i = count - 1; i >= 0; --i)
      if (mConflicts[i].start < position) { selectBlock(i); return; }
    selectBlock(count - 1);
  } else {
    for (int i = 0; i < count; ++i)
      if (mConflicts[i].start > position) { selectBlock(i); return; }
    selectBlock(0);
  }
}

void ConflictSolverDialog::navigateChange(bool previous) {
  if (mComparisonDirty) rebuildComparisons();
  if (mChanges.isEmpty()) return;
  const int count = mChanges.size();
  const int next = mCurrentChange < 0 ? (previous ? count - 1 : 0) :
      (mCurrentChange + (previous ? -1 : 1) + count) % count;
  selectChange(next);
}
void ConflictSolverDialog::selectChange(int index) {
  if (mComparisonDirty || index < 0 || index >= mChanges.size()) return;
  const auto change = mChanges[index];
  if (change.conflict >= 0) { selectBlock(change.conflict); return; }
  mActive = -1; mCurrentChange = index;
  { const QSignalBlocker blocker(mBlocks); mBlocks->setCurrentIndex(-1); }
  const int start = lineBoundary(mEditor, change.line);
  const int end = lineBoundary(mEditor, change.line + change.count);
  navigateTo(start, end - start);
  updateNavigation();
}

void ConflictSolverDialog::replaceRange(int start, int length, const QByteArray &bytes) {
  QScopedValueRollback guard(mApplying, true);
  mEditor->beginUndoAction();
  mEditor->setTargetRange(start, start + length);
  mEditor->replaceTarget(bytes.size(), bytes.constData());
  mEditor->endUndoAction();
}

void ConflictSolverDialog::takeSpan(int side, int index) {
  // Gutter callbacks carry the span index from the current rendered model.
  // Never reinterpret an index from a stale render after a manual edit.
  if (!mReady || !mEditable || mComparisonDirty || !mComparable[side] ||
      index < 0 || index >= mComparisons[side].spans.size()) return;
  const auto span = mComparisons[side].spans[index];
  if (span.conflictIndex >= 0) {
    selectBlock(span.conflictIndex, false); takeBlock(side); return;
  }
  auto source = editor(side);
  const int sourceStart = lineBoundary(source, span.sourceStart);
  const int sourceEnd = lineBoundary(source, span.sourceStart + span.sourceCount);
  const int start = lineBoundary(mEditor, span.resultStart);
  const int end = lineBoundary(mEditor, span.resultStart + span.resultCount);
  // Read the exact native source bytes, not a reconstructed newline or
  // display-normalized diff. An ordinary span cannot cross a marker conflict.
  const auto bytes = source->get_text_range(sourceStart, sourceEnd);
  replaceRange(start, end - start, bytes);
  // Do not leave an unrelated conflict selected while showing this ordinary
  // change. The next conflict action navigates from the displayed Result.
  mActive = -1;
  rebuildBlocks();
  navigateTo(start, bytes.size());
}

void ConflictSolverDialog::takeBlock(int side) {
  if (!mReady || !mEditable) return;
  if (mActive < 0 || mActive >= mConflicts.size()) {
    if (side < 2 && !mComparisonDirty && mCurrentChange >= 0 && mCurrentChange < mChanges.size())
      takeSpan(side, side == 0 ? mChanges[mCurrentChange].left : mChanges[mCurrentChange].right);
    return;
  }
  const auto block = mConflicts[mActive];
  const bool reverse = side == 3;
  auto bytes = (side == 1 || reverse) ? block.theirs : block.ours;
  const auto second = side == 2 ? block.theirs : reverse ? block.ours : QByteArray();
  if (!second.isEmpty()) {
    if (!bytes.isEmpty() && !bytes.endsWith('\n') && !bytes.endsWith('\r')) {
      // Keep the real boundary between the two variants, including CRLF.
      // The second variant's EOF bytes are preserved as-is.
      const auto &source = reverse ? mSnapshot.theirs.bytes : mSnapshot.ours.bytes;
      const int newline = source.indexOf('\n');
      bytes += newline > 0 && source[newline - 1] == '\r' ? "\r\n"
          : newline < 0 && source.contains('\r') ? "\r" : "\n";
    }
    bytes += second;
  }
  replaceRange(block.start, block.length, bytes);
  rebuildBlocks();
  if (!mConflicts.isEmpty()) selectBlock(mActive);
  else navigateTo(block.start, bytes.size());
}
void ConflictSolverDialog::save() {
  if (!mReady) return;
  if (mEditable) {
    mResult.bytes = draftBytes();
    if (git::ConflictSolverState::hasConflictMarkers(mResult.bytes, mSnapshot.markerSize)) { mStatus->setText(tr("Conflict markers remain in Result. Remove them before saving.")); return; }
  }
  const auto error = git::ConflictSolverState::resolve(mSnapshot, mResult);
  if (!error.isEmpty()) { mStatus->setText(error); MainWindow::showOperationError(this, tr("Save and Mark Resolved"), error, mRepo.workdir().path()); return; }
  const bool reloaded = mRepo.index().reload(); emit resolved();
  if (!reloaded) {
    mReady = false; mSave->setEnabled(false); mSaveWorking->setEnabled(false); mStatus->setText(tr("The result was saved and staged, but refreshing the application's index failed. Close this window and refresh or reopen the repository. Do not save again."));
    MainWindow::showOperationError(this, tr("Refresh Index after Conflict Resolution"), mStatus->text(), mRepo.workdir().path()); return;
  }
  accept();
}

bool ConflictSolverDialog::saveWorking() {
  if (!mReady) return false;
  if (!dirty()) return true;
  if (mEditable) mResult.bytes = draftBytes();
  const auto error = git::ConflictSolverState::saveWorking(mSnapshot, mResult);
  if (!error.isEmpty()) {
    mStatus->setText(error);
    MainWindow::showOperationError(this, tr("Save Working Conflict Draft"), error, mRepo.workdir().path());
    return false;
  }
  mResult = mSnapshot.working;
  rebuildBlocks();
  emit mRepo.notifier()->workdirChanged();
  emit workingSaved();
  return true;
}
