// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictSolverDialog.h"
#include "MainWindow.h"
#include "editor/TextEditor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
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
  editor->setReadOnly(true);
}
void mark(TextEditor *editor, int first, int last, const QColor &color) {
  editor->markerDeleteAll(20);
  editor->markerDefine(20, SC_MARK_BACKGROUND);
  editor->markerSetBack(20, color.red() | (color.green() << 8) | (color.blue() << 16));
  for (int row = first; row <= last; ++row) editor->markerAdd(row, 20);
}
}

ConflictSolverDialog::ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent)
    : QDialog(parent), mRepo(repo) {
  setObjectName("ConflictSolverDialog");
  setWindowTitle(tr("Resolve Conflicts — %1").arg(path));
  setWindowModality(Qt::WindowModal);
  resize(1400, 900);
  const auto error = git::ConflictSolverState::load(repo.workdir().path(), path, mSnapshot);
  mReady = error.isEmpty();
  auto layout = new QVBoxLayout(this);
  auto hint = new QLabel(tr("%1 · %2\nChoose Left, Right or Both for each conflict below. Clean context and automatically merged changes stay in Result. Save Working (Ctrl+S) saves your progress, including unresolved markers. Save and Mark Resolved stages the finished result; then use Continue in the operation window (or Commit for a merge).").arg(mSnapshot.operationLabel, path), this);
  hint->setObjectName("ConflictExplanation");
  hint->setTextFormat(Qt::PlainText); hint->setWordWrap(true); layout->addWidget(hint);
  if (mSnapshot.operationLabel.contains("rebase", Qt::CaseInsensitive)) {
    auto inversion = new QLabel(tr("Rebase: Left is the target history already rebased onto; Right is your commit being replayed. Git's ‘ours’ / ‘theirs’ names are reversed from the original branch viewpoint."), this);
    inversion->setObjectName("ConflictRebaseExplanation"); inversion->setWordWrap(true); layout->addWidget(inversion);
  }
  auto navigation = new QHBoxLayout;
  mPrevious = new QPushButton(tr("Previous Conflict"), this); mPrevious->setObjectName("ConflictPrevious");
  mNext = new QPushButton(tr("Next Conflict"), this); mNext->setObjectName("ConflictNext");
  mBlocks = new QComboBox(this); mBlocks->setObjectName("ConflictBlocks");
  mBlocks->setMinimumContentsLength(24);
  navigation->addWidget(mPrevious); navigation->addWidget(mBlocks, 1); navigation->addWidget(mNext);
  auto baseToggle = new QCheckBox(tr("Show Base"), this); baseToggle->setObjectName("ConflictShowBase"); navigation->addWidget(baseToggle);
  auto whole = new QToolButton(this); whole->setText(tr("Replace Entire File…")); whole->setPopupMode(QToolButton::InstantPopup);
  whole->setObjectName("ConflictWholeFileMenu");
  auto menu = new QMenu(whole); whole->setMenu(menu);
  const QStringList wholeNames{tr("Replace entire file with Base"), tr("Replace entire file with Left"), tr("Replace entire file with Right"), tr("Restore original Working draft")};
  const QStringList ids{"ConflictUseBase", "ConflictUseOurs", "ConflictUseTheirs", "ConflictUseWorking"};
  const git::ConflictVersion versions[]{mSnapshot.base, mSnapshot.ours, mSnapshot.theirs, mSnapshot.working};
  // Keep actions as real buttons inside the menu for keyboard access and UI tests.
  for (int side = 0; side < 4; ++side) {
    auto action = new QWidgetAction(menu);
    auto button = new QPushButton(wholeNames[side], menu);
    button->setObjectName(ids[side]); button->setEnabled(mReady);
    action->setDefaultWidget(button); menu->addAction(action);
    connect(button, &QPushButton::clicked, this, [this, menu, version = versions[side]] { menu->hide(); use(version); });
  }
  navigation->addWidget(whole); layout->addLayout(navigation);
  auto splitter = new QSplitter(Qt::Vertical, this); splitter->setChildrenCollapsible(false); layout->addWidget(splitter, 1);
  auto sources = new QSplitter(Qt::Horizontal, splitter); sources->setChildrenCollapsible(false);
  const QStringList labels{tr("Left — %1").arg(mSnapshot.oursLabel), tr("Right — %1").arg(mSnapshot.theirsLabel), tr("Base — %1").arg(mSnapshot.baseLabel)};
  QWidget *basePane = nullptr;
  for (int side = 0; side < 3; ++side) {
    auto pane = new QWidget(sources); if (side == 2) basePane = pane;
    auto column = new QVBoxLayout(pane); column->setContentsMargins(0, 0, 0, 0);
    auto label = new QLabel(labels[side], pane); label->setObjectName(QStringList{"ConflictLeftLabel", "ConflictRightLabel", "ConflictBaseLabel"}[side]);
    label->setTextFormat(Qt::PlainText); label->setWordWrap(true); label->setTextInteractionFlags(Qt::TextSelectableByMouse); column->addWidget(label);
    if (side == 2) {
      auto note = new QLabel(tr("Common ancestor. Full file is shown when the conflict has no base section."), pane);
      note->setWordWrap(true); column->addWidget(note);
    }
    auto editor = new TextEditor(pane); mAlternatives[side] = editor;
    editor->setObjectName(QStringList{"ConflictOurs", "ConflictTheirs", "ConflictBase"}[side]);
    editor->setStatusDiff(false); editor->setMarginWidthN(TextEditor::LineNumber, 42); editor->setReadOnly(true);
    column->addWidget(editor, 1);
  }
  basePane->hide(); connect(baseToggle, &QCheckBox::toggled, basePane, &QWidget::setVisible);
  auto pane = new QWidget(splitter); auto column = new QVBoxLayout(pane); column->setContentsMargins(0, 0, 0, 0);
  auto choices = new QHBoxLayout;
  choices->addWidget(new QLabel(tr("Result — editable merged file"), pane)); choices->addStretch();
  auto undo = new QPushButton(tr("Undo"), pane); undo->setObjectName("ConflictUndo"); choices->addWidget(undo);
  auto redo = new QPushButton(tr("Redo"), pane); redo->setObjectName("ConflictRedo"); choices->addWidget(redo);
  const QStringList takeNames{tr("Use Left Block"), tr("Use Right Block"), tr("Use Both (Left, then Right)")};
  for (int side = 0; side < 3; ++side) {
    mTake[side] = new QPushButton(takeNames[side], pane);
    mTake[side]->setObjectName(QStringList{"ConflictTakeLeft", "ConflictTakeRight", "ConflictTakeBoth"}[side]); choices->addWidget(mTake[side]);
    connect(mTake[side], &QPushButton::clicked, this, [this, side] { takeBlock(side); });
  }
  column->addLayout(choices);
  mEditor = new TextEditor(pane); mEditor->setObjectName("ConflictResult"); mEditor->setStatusDiff(false); mEditor->setMarginWidthN(TextEditor::LineNumber, 42); column->addWidget(mEditor, 1);
  connect(undo, &QPushButton::clicked, mEditor, [this] { if (mEditable) mEditor->undo(); });
  connect(redo, &QPushButton::clicked, mEditor, [this] { if (mEditable) mEditor->redo(); });
  splitter->setSizes({300, 460});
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
  connect(mPrevious, &QPushButton::clicked, this, [this] { selectBlock((mActive + mConflicts.size() - 1) % mConflicts.size()); });
  connect(mNext, &QPushButton::clicked, this, [this] { selectBlock((mActive + 1) % mConflicts.size()); });
  connect(mEditor, &TextEditor::notify, this, [this](Scintilla::NotificationData *notification) {
    if (mApplying || notification->nmhdr.code != Scintilla::Notification::Modified) return;
    if (int(notification->modificationType) & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)) rebuildBlocks();
  });
  if (mReady) {
    QScopedValueRollback guard(mApplying, true);
    mResult = mSnapshot.working; mEditable = mResult.exists && editable(mResult.bytes);
    display(mEditor, path, mResult); mEditor->setReadOnly(!mEditable);
    rebuildBlocks(); selectBlock(mConflicts.isEmpty() ? -1 : 0);
  } else { mSave->setEnabled(false); mSaveWorking->setEnabled(false); mStatus->setText(error); MainWindow::showOperationError(this, tr("Open Conflict Solver"), error, mRepo.workdir().path()); }
}

ConflictSolverDialog::~ConflictSolverDialog() {
  // Child teardown must not rebuild blocks after the draft members disappear.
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
void ConflictSolverDialog::rebuildBlocks() {
  if (!mReady) return;
  // Scintilla emits notifyChange for marker updates too. Rebuilding the visual
  // state must not recursively treat those notifications as draft edits.
  QScopedValueRollback guard(mApplying, true);
  const int previous = mActive;
  const auto bytes = draftBytes();
  mConflicts = mEditable ? git::ConflictSolverState::conflictBlocks(bytes, mSnapshot) : QVector<git::ConflictBlock>{};
  const bool markersRemain = mEditable && git::ConflictSolverState::hasConflictMarkers(bytes, mSnapshot.markerSize);
  { const QSignalBlocker blocker(mBlocks); mBlocks->clear();
    for (int i = 0; i < mConflicts.size(); ++i) mBlocks->addItem(tr("Conflict %1 · Result line %2").arg(i + 1).arg(mEditor->lineFromPosition(mConflicts[i].start) + 1));
  }
  selectBlock(mConflicts.isEmpty() ? -1 : qBound(0, previous, int(mConflicts.size()) - 1), false);
  mSave->setEnabled(mReady && !markersRemain);
  mSaveWorking->setEnabled(mReady && dirty());
  mStatus->setText(!mResult.exists ? tr("Result deletes this file. Save and Mark Resolved confirms the deletion.")
      : !mEditable ? tr("Exact source bytes retained. Save Working saves only the file; Save and Mark Resolved also stages it.")
      : mConflicts.isEmpty() && markersRemain ? tr("Incomplete conflict markers remain. You can Save Working and finish later. Remove the markers before Save and Mark Resolved.")
      : mConflicts.isEmpty() ? tr("0 unresolved conflicts. Review the Result, then Save and Mark Resolved. Save Working leaves the Index unresolved.")
      : tr("%1 unresolved conflict(s). Colored alternatives show only the active conflict; Result contains the complete merged file.").arg(mConflicts.size()));
  mStatus->setText(mStatus->text() + " " + (dirty() ? tr("Unsaved changes.") : tr("Working contains this draft; the Index is still unresolved.")));
}
void ConflictSolverDialog::selectBlock(int index, bool navigate) {
  QScopedValueRollback guard(mApplying, true);
  mActive = index;
  { const QSignalBlocker blocker(mBlocks); mBlocks->setCurrentIndex(index); }
  const bool active = index >= 0 && index < mConflicts.size();
  for (auto button : mTake) button->setEnabled(active);
  mPrevious->setEnabled(active); mNext->setEnabled(active);
  mEditor->markerDeleteAll(20);
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (int side = 0; side < 3; ++side) {
    if (!active) {
      display(mAlternatives[side], mSnapshot.path, side == 0 ? mSnapshot.ours : side == 1 ? mSnapshot.theirs : mSnapshot.base);
      continue;
    }
    if (side == 2 && !mConflicts[index].hasBase) { display(mAlternatives[side], mSnapshot.path, mSnapshot.base); continue; }
    const auto bytes = side == 0 ? mConflicts[index].ours : side == 1 ? mConflicts[index].theirs : mConflicts[index].base;
    display(mAlternatives[side], mSnapshot.path, {bytes, "100644", true});
    if (!active) continue;
    const QColor color(side == 0 ? (dark ? "#264d40" : "#e2f4e8") : side == 1 ? (dark ? "#364765" : "#e6eeff") : (dark ? "#544a2d" : "#fff2d4"));
    mark(mAlternatives[side], 0, qMax(0, int(mAlternatives[side]->lineCount()) - 1), color);
  }
  if (!active) return;
  const auto &block = mConflicts[index];
  const int first = mEditor->lineFromPosition(block.start), last = mEditor->lineFromPosition(block.start + block.length - 1);
  mark(mEditor, first, last, QColor(dark ? "#5b432a" : "#fff0d2"));
  if (navigate) { mEditor->setSel(block.start, block.start + block.length); mEditor->ensureVisible(first); mEditor->scrollCaret(); }
}
void ConflictSolverDialog::takeBlock(int side) {
  if (mActive < 0 || mActive >= mConflicts.size()) return;
  const auto block = mConflicts[mActive];
  auto bytes = side == 0 ? block.ours : side == 1 ? block.theirs : block.ours;
  if (side == 2 && !block.theirs.isEmpty()) {
    if (!bytes.isEmpty() && !bytes.endsWith('\n')) {
      // Git's marker layout may add a separator after an unterminated source.
      // Both needs that boundary between variants, but retains the Right EOF.
      const auto &source = mSnapshot.ours.bytes;
      const int newline = source.indexOf('\n');
      bytes += newline > 0 && source[newline - 1] == '\r' ? "\r\n" : "\n";
    }
    bytes += block.theirs;
  }
  { QScopedValueRollback guard(mApplying, true);
    mEditor->beginUndoAction(); mEditor->setTargetRange(block.start, block.start + block.length); mEditor->replaceTarget(bytes.size(), bytes.constData()); mEditor->endUndoAction();
  }
  rebuildBlocks();
  if (!mConflicts.isEmpty()) selectBlock(mActive);
  else { mEditor->setSel(block.start, block.start + bytes.size()); mEditor->scrollCaret(); }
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
