// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiffWindow.h"
#include "SideBySideDiff.h"
#include "MainWindow.h"
#include "git/Submodule.h"
#include "editor/TextEditor.h"
#include <QtConcurrent>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileInfo>
#include <QDir>
#include <QProcess>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStringConverter>
#include <QVBoxLayout>

DiffWindow::DiffWindow(const git::Repository &repo, const QString &path,
                       const QString &baselinePath, const git::Patch &patch,
                       bool status, bool staged, QWidget *parent)
    : QDialog(parent, Qt::Window), mRepo(repo), mPath(path), mBaselinePath(baselinePath) {
  setObjectName("DiffWindow");
  setWindowTitle(tr("Diff — %1").arg(path));
  setAttribute(Qt::WA_DeleteOnClose);
  resize(1400, 900);
  auto layout = new QVBoxLayout(this);
  auto commands = new QHBoxLayout;
  auto filename = new QLabel(path, this);
  filename->setTextFormat(Qt::PlainText);
  filename->setTextInteractionFlags(Qt::TextSelectableByMouse);
  commands->addWidget(filename, 1);
  mComparison = new QComboBox(this);
  mComparison->setObjectName("DiffWindowComparison");
  mComparison->addItems({tr("HEAD → Index — read only"), tr("Index → Working Tree"), tr("HEAD → Working Tree")});
  mMode = staged ? HeadWorking : IndexWorking;
  mComparison->setCurrentIndex(mMode);
  commands->addWidget(mComparison);
  mReload = new QPushButton(tr("Reload"), this);
  mReload->setObjectName("ReloadDiffWindow"); commands->addWidget(mReload);
  mSave = new QPushButton(tr("Save Working Tree"), this);
  mSave->setObjectName("SaveDiffWindow"); commands->addWidget(mSave);
  auto close = new QPushButton(tr("Close"), this);
  close->setObjectName("CloseDiffWindow"); commands->addWidget(close);
  layout->addLayout(commands);
  mSurface = new QStackedWidget(this);
  auto editable = new QWidget(mSurface);
  auto panes = new QHBoxLayout(editable);
  panes->setContentsMargins(0, 0, 0, 0);
  for (int side = 0; side < 2; ++side) {
    auto pane = new QVBoxLayout;
    mLabels[side] = new QLabel(editable);
    mLabels[side]->setObjectName(side ? "DiffWindowAfterLabel" : "DiffWindowBeforeLabel");
    pane->addWidget(mLabels[side]);
    auto editor = mEditors[side] = new TextEditor(editable);
    editor->setObjectName(side ? "DiffWindowWorking" : "DiffWindowBaseline");
    editor->setStatusDiff(false);
    editor->setReadOnly(true);
    editor->setMarginWidthN(TextEditor::LineNumber, 48);
    pane->addWidget(editor, 1);
    panes->addLayout(pane, 1);
    connect(editor, &TextEditor::verticalScrolled, this, [this, side](int) { synchronizeScroll(side); });
  }
  mSurface->addWidget(editable);
  mReadOnly = new SideBySideDiff(mSurface);
  mReadOnly->setContextLines(-1);
  mSurface->addWidget(mReadOnly);
  layout->addWidget(mSurface, 1);
  auto navigation = new QHBoxLayout;
  mPrevious = new QPushButton(tr("Previous change"), this);
  mPrevious->setObjectName("DiffWindowPrevious"); navigation->addWidget(mPrevious);
  mNext = new QPushButton(tr("Next change"), this);
  mNext->setObjectName("DiffWindowNext"); navigation->addWidget(mNext);
  mPosition = new QLabel(this); mPosition->setObjectName("DiffWindowPosition"); navigation->addWidget(mPosition);
  mLink = new QCheckBox(tr("Link scrolling"), this); mLink->setChecked(true); navigation->addWidget(mLink);
  navigation->addStretch(); layout->addLayout(navigation);
  mStatus = new QLabel(this); mStatus->setObjectName("DiffWindowStatus");
  mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText); layout->addWidget(mStatus);
  mDiffTimer.setSingleShot(true); mDiffTimer.setInterval(100);
  connect(&mDiffTimer, &QTimer::timeout, this, &DiffWindow::rebuildDiff);
  connect(mEditors[1], &TextEditor::notifyChange, this, [this] {
    if (mApplying || !mReady) return;
    updateControls(); mDiffTimer.start();
  });
  connect(mSave, &QPushButton::clicked, this, &DiffWindow::save);
  connect(mReload, &QPushButton::clicked, this, &DiffWindow::reload);
  connect(close, &QPushButton::clicked, this, &QWidget::close);
  connect(mPrevious, &QPushButton::clicked, this, [this] { navigate(true); });
  connect(mNext, &QPushButton::clicked, this, [this] { navigate(false); });
  connect(new QShortcut(QKeySequence::Save, this), &QShortcut::activated, this, &DiffWindow::save);
  connect(new QShortcut(QKeySequence(Qt::Key_F6), this), &QShortcut::activated, this, [this] { navigate(false); });
  connect(new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F6), this), &QShortcut::activated, this, [this] { navigate(true); });
  connect(mComparison, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int mode) {
    if (!allowDiscard()) { QSignalBlocker guard(mComparison); mComparison->setCurrentIndex(mMode); return; }
    mMode = mode; present();
  });
  connect(&mLoadWatcher, &QFutureWatcherBase::finished, this, [this] {
    const auto result = mLoadWatcher.result(); mBusy = false;
    if (!result.state.ok()) {
      mStatus->setText(result.state.error); updateControls();
      MainWindow::showOperationError(this, tr("Open diff"), result.state.error, mRepo.workdir().path());
      return;
    }
    mSnapshot = result.state.snapshot; mHead = result.head; mIndex = result.index;
    mReady = true; present();
  });
  connect(&mSaveWatcher, &QFutureWatcherBase::finished, this, [this] {
    const auto result = mSaveWatcher.result(); mBusy = false;
    if (!result.ok()) {
      mStatus->setText(result.error); updateControls();
      MainWindow::showOperationError(this, tr("Save Working Tree"), result.error, mRepo.workdir().path());
      return;
    }
    mSnapshot = result.snapshot;
    mEditors[1]->setSavePoint();
    mStatus->setText(tr("Working Tree saved. Index was kept."));
    rebuildDiff(); updateControls(); emit fileSaved();
  });
  const auto workingInfo = QFileInfo(repo.workdir().filePath(path));
  const auto statistics = patch.lineStats();
  const bool limited = (status && workingInfo.size() > 1024 * 1024) ||
      patch.fileSize(git::Diff::OldFile) > 1024 * 1024 ||
      patch.fileSize(git::Diff::NewFile) > 1024 * 1024 ||
      qint64(statistics.additions) + statistics.deletions > 10000;
  const bool special = status && (workingInfo.isSymLink() || repo.lookupSubmodule(path).isValid());
  if (status && !patch.isBinary() && !patch.isConflicted() && !limited && !special) reload();
  else {
    mComparison->hide(); mReload->hide(); mSave->hide(); mLink->hide();
    mSurface->setCurrentWidget(mReadOnly);
    const auto stats = patch.lineStats();
    if (special) mReadOnly->setMessage(tr("%1 — Symbolic links and submodules are read only. Use the main diff to inspect this entry.").arg(path));
    else if (patch.isBinary()) mReadOnly->setMessage(tr("%1 — Binary or image comparison is read only. Use the main diff to inspect its contents.").arg(path));
    else if (limited || qint64(stats.additions) + stats.deletions > 10000)
      mReadOnly->setMessage(tr("%1 — This comparison exceeds the automatic size limit. Use Force Compare in the main diff.").arg(path));
    else {
      QString error;
      const auto full = patch.forDisplay(-1, false, &error);
      if (!error.isEmpty()) mReadOnly->setMessage(error);
      else mReadOnly->setPatch(full);
    }
    mStatus->setText(tr("Selected revisions — read only"));
    updateControls();
  }
}

DiffWindow::~DiffWindow() {
  mLoadWatcher.waitForFinished(); mSaveWatcher.waitForFinished();
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
}

bool DiffWindow::dirty() const { return mReady && mMode != HeadIndex && mEditors[1]->modify(); }

bool DiffWindow::allowDiscard() {
  if (mBusy) { mStatus->setText(tr("Wait for loading or saving to finish before closing or reloading.")); return false; }
  return !dirty() || QMessageBox::warning(this, tr("Discard Working Tree draft?"),
      tr("Discard unsaved edits to '%1'? The file on disk will be kept.").arg(mPath),
      QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Discard;
}

void DiffWindow::closeEvent(QCloseEvent *event) {
  if (!allowDiscard()) { event->ignore(); return; }
  QDialog::reject();
  event->accept();
}
void DiffWindow::reject() { close(); }

bool DiffWindow::decode(const QByteArray &bytes, QString &text) const {
  QStringDecoder decoder(mRepo.encoding(), QStringConverter::Flag::ConvertInitialBom);
  text = decoder(bytes);
  QStringEncoder encoder(mRepo.encoding());
  return !decoder.hasError() && !text.contains(QChar::Null) && encoder(text) == bytes;
}

void DiffWindow::reload() {
  if (!allowDiscard()) return;
  mBusy = true; updateControls(); mStatus->setText(tr("Loading comparison…"));
  const auto root = mRepo.workdir().path(), path = mPath, baseline = mBaselinePath;
  mLoadWatcher.setFuture(QtConcurrent::run([root, path, baseline] {
    Loaded loaded;
    if (QFileInfo(QDir(root).filePath(path)).size() > 1024 * 1024) {
      loaded.state.error = QObject::tr("This file exceeds the automatic size limit. Use Force Compare in the main diff.");
      return loaded;
    }
    for (const auto &entry : QStringList{":" + path, ":" + baseline, "HEAD:" + path, "HEAD:" + baseline}) {
      QProcess size;
      size.start("git", {"-C", root, "cat-file", "-s", entry});
      if (size.waitForFinished(10000) && size.exitCode() == 0 &&
          size.readAllStandardOutput().trimmed().toLongLong() > 1024 * 1024) {
        loaded.state.error = QObject::tr("A comparison source exceeds the automatic size limit. Use Force Compare in the main diff.");
        return loaded;
      }
    }
    loaded.state = git::IndexEditorState::load(root, path);
    if (!loaded.state.ok()) return loaded;
    auto source = loaded.state;
    if (!baseline.isEmpty() && baseline != path) source = git::IndexEditorState::load(root, baseline);
    if (!source.ok()) { loaded.state.error = source.error; return loaded; }
    loaded.head = source.snapshot.head;
    // A staged rename has its Index entry at the destination. An unstaged
    // rename still has its Index entry at the original path.
    loaded.index = loaded.state.snapshot.indexExists ? loaded.state.snapshot.index : source.snapshot.index;
    return loaded;
  }));
}

void DiffWindow::present() {
  if (!mReady) return;
  const auto before = mMode == IndexWorking ? mIndex : mHead;
  const auto after = mMode == HeadIndex ? mIndex : mSnapshot.working;
  QString texts[2];
  if (before.size() > 2 * 1024 * 1024 || after.size() > 2 * 1024 * 1024 ||
      !decode(before, texts[0]) || !decode(after, texts[1])) {
    mSurface->setCurrentWidget(mReadOnly);
    mReadOnly->setMessage(tr("%1 — Binary, unsupported encoding or file larger than 2 MiB. This comparison is read only.").arg(mPath));
    updateControls(); return;
  }
  QScopedValueRollback guard(mApplying, true);
  for (int side = 0; side < 2; ++side) {
    auto editor = mEditors[side];
    editor->setReadOnly(false); editor->load(mPath, texts[side]); editor->setReadOnly(true);
    int newline = 0;
    while (newline < texts[side].size() && texts[side][newline] != QLatin1Char('\r') && texts[side][newline] != QLatin1Char('\n')) ++newline;
    editor->setEOLMode(newline < texts[side].size() && texts[side][newline] == QLatin1Char('\r')
        ? (texts[side].mid(newline, 2) == QStringLiteral("\r\n") ? SC_EOL_CRLF : SC_EOL_CR) : SC_EOL_LF);
  }
  mLabels[0]->setText(mMode == IndexWorking ? tr("Index — read only") : tr("HEAD — read only"));
  mLabels[1]->setText(mMode == HeadIndex ? tr("Index — read only") : tr("Working Tree — editable"));
  mSurface->setCurrentIndex(0);
  mStatus->setText(mMode == HeadIndex ? tr("Index comparison is read only. Select a Working Tree comparison to edit.")
      : tr("Edit the Working Tree on the right. Save or Ctrl+S writes only this file; staging is kept."));
  mCurrent = -1; rebuildDiff(); updateControls();
  if (mMode != HeadIndex) mEditors[1]->QWidget::setFocus();
}

void DiffWindow::updateControls() {
  const bool source = mReady && mSurface->currentIndex() == 0;
  mSave->setEnabled(source && !mBusy && dirty());
  mReload->setEnabled(!mBusy); mComparison->setEnabled(!mBusy);
  mEditors[0]->setReadOnly(true);
  mEditors[1]->setReadOnly(!source || mBusy || mMode == HeadIndex);
  mPrevious->setEnabled(!mBusy && (source ? !mBlocks.isEmpty() : mReadOnly->changeCount() > 0));
  mNext->setEnabled(mPrevious->isEnabled());
  mPosition->setText(tr("%1 / %2").arg(mCurrent + 1).arg(source ? mBlocks.size() : mReadOnly->changeCount()));
}

void DiffWindow::save() {
  if (!mSave->isEnabled()) return;
  const auto raw = mEditors[1]->get_text_range(0, mEditors[1]->textLength());
  QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::ConvertInitialBom);
  const QString text = decoder(raw);
  QStringEncoder encoder(mRepo.encoding());
  const QByteArray bytes = encoder(text);
  if (decoder.hasError() || encoder.hasError() || text.contains(QChar::Null)) {
    MainWindow::showOperationError(this, tr("Save Working Tree"), tr("This draft cannot be saved losslessly with the repository's text encoding."), mRepo.workdir().path()); return;
  }
  mBusy = true; updateControls();
  const auto snapshot = mSnapshot;
  mSaveWatcher.setFuture(QtConcurrent::run([snapshot, bytes] { return git::IndexEditorState::saveWorking(snapshot, bytes); }));
}

void DiffWindow::rebuildDiff() {
  if (!mReady || mSurface->currentIndex() != 0) return;
  auto bytes = [this](int side) { return mEditors[side]->get_text_range(0, mEditors[side]->textLength()).replace("\r\n", "\n").replace('\r', '\n'); };
  mBlocks = git::IndexEditorState::blocks(bytes(0), bytes(1));
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  for (int side = 0; side < 2; ++side) {
    auto editor = mEditors[side];
    editor->markerDeleteAll(20); editor->markerDefine(20, SC_MARK_BACKGROUND);
    const QColor color(side ? (dark ? "#234d38" : "#eaffea") : (dark ? "#63343c" : "#ffebed"));
    editor->markerSetBack(20, color.red() | (color.green() << 8) | (color.blue() << 16));
    for (const auto &block : mBlocks) {
      const int start = side ? block.sourceStart : block.indexStart;
      const int count = side ? block.sourceCount : block.indexCount;
      for (int line = start; line < start + count; ++line) editor->markerAdd(line, 20);
    }
  }
  mCurrent = qMin(mCurrent, int(mBlocks.size()) - 1); updateControls();
}

void DiffWindow::navigate(bool previous) {
  if (mSurface->currentIndex() != 0) {
    const int count = mReadOnly->changeCount();
    if (!count) return;
    mCurrent = mCurrent < 0 ? (previous ? count - 1 : 0) : (mCurrent + (previous ? -1 : 1) + count) % count;
    mReadOnly->navigateChange(previous); updateControls(); return;
  }
  if (mDiffTimer.isActive()) { mDiffTimer.stop(); rebuildDiff(); }
  if (mBlocks.isEmpty()) return;
  mCurrent = mCurrent < 0 ? (previous ? int(mBlocks.size()) - 1 : 0)
      : (mCurrent + (previous ? -1 : 1) + mBlocks.size()) % mBlocks.size();
  QScopedValueRollback guard(mSyncing, true);
  mEditors[0]->gotoLine(mBlocks[mCurrent].indexStart);
  mEditors[1]->gotoLine(mBlocks[mCurrent].sourceStart);
  updateControls();
}

void DiffWindow::synchronizeScroll(int side) {
  if (mSyncing || !mReady || mApplying || !mLink->isChecked() || mDiffTimer.isActive()) return;
  QScopedValueRollback guard(mSyncing, true);
  const auto from = mEditors[side], to = mEditors[1 - side];
  const int line = from->docLineFromVisible(from->firstVisibleLine());
  int target = line, offset = 0;
  for (const auto &block : mBlocks) {
    const int start = side ? block.sourceStart : block.indexStart;
    const int count = side ? block.sourceCount : block.indexCount;
    const int next = side ? block.indexStart : block.sourceStart;
    const int nextCount = side ? block.indexCount : block.sourceCount;
    if (line < start) break;
    if (count && line < start + count) { target = next + qMin(line - start, nextCount); offset = 0; break; }
    offset = next + nextCount - start - count;
  }
  target = qBound(0, target + offset, int(to->lineCount()) - 1);
  to->setFirstVisibleLine(to->visibleFromDocLine(target));
}
