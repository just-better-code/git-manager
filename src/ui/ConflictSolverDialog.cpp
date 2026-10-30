// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "ConflictSolverDialog.h"
#include "MainWindow.h"
#include "editor/TextEditor.h"
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

namespace {
QString decode(const QByteArray &bytes) {
  // A prefix keeps Qt from treating an initial UTF-8 BOM as a stream header.
  // The editor must retain it as U+FEFF so its native byte range roundtrips.
  return QString::fromUtf8(QByteArray(" ") + bytes).mid(1);
}
bool editable(const QByteArray &bytes) {
  return bytes.size() <= 8 * 1024 * 1024 && !bytes.contains('\0') && decode(bytes).toUtf8() == bytes;
}
void display(TextEditor *editor, const QString &path, const git::ConflictVersion &v) {
  editor->setReadOnly(false);
  editor->load(path, !v.exists ? QObject::tr("[File absent — choosing this version deletes the result]")
               : editable(v.bytes) ? decode(v.bytes)
               : QObject::tr("[Binary, non-UTF-8 or large file: %1 bytes. Use this version to preserve its exact bytes.]").arg(v.bytes.size()));
  editor->setReadOnly(true);
}
}

ConflictSolverDialog::ConflictSolverDialog(const git::Repository &repo, const QString &path, QWidget *parent)
    : QDialog(parent), mRepo(repo) {
  setObjectName("ConflictSolverDialog");
  setWindowTitle(tr("Conflict Solver — %1").arg(path));
  setWindowModality(Qt::WindowModal);
  resize(1300, 850);
  auto layout = new QVBoxLayout(this);
  auto hint = new QLabel(tr("Compare Base, Ours (index stage 2) and Theirs (index stage 3), then edit the Result. During rebase, Ours is the rebased target. Save and Mark Resolved writes only this file and stages its result. Cancel leaves Git unchanged."), this);
  hint->setWordWrap(true); layout->addWidget(hint);
  const auto error = git::ConflictSolverState::load(repo.workdir().path(), path, mSnapshot);
  mReady = error.isEmpty();
  auto splitter = new QSplitter(Qt::Vertical, this);
  splitter->setChildrenCollapsible(false);
  layout->addWidget(splitter, 1);
  auto sources = new QSplitter(Qt::Horizontal, splitter);
  const QStringList names{tr("Base"), tr("Ours — stage 2"), tr("Theirs — stage 3")};
  for (int side = 0; side < 3; ++side) {
    auto pane = new QWidget(sources);
    auto column = new QVBoxLayout(pane);
    column->setContentsMargins(0, 0, 0, 0);
    auto label = new QLabel(names[side], pane); column->addWidget(label);
    const auto version = side == 0 ? mSnapshot.base : side == 1 ? mSnapshot.ours : mSnapshot.theirs;
    auto take = new QPushButton(side == 0 ? tr("Use Base") : side == 1 ? tr("Use Ours") : tr("Use Theirs"), pane);
    take->setObjectName(QStringList{"ConflictUseBase", "ConflictUseOurs", "ConflictUseTheirs"}[side]);
    take->setEnabled(mReady);
    column->addWidget(take);
    auto editor = new TextEditor(pane);
    editor->setObjectName(QStringList{"ConflictBase", "ConflictOurs", "ConflictTheirs"}[side]);
    editor->setStatusDiff(false); editor->setMarginWidthN(TextEditor::LineNumber, 42);
    column->addWidget(editor, 1); display(editor, path, version);
    connect(take, &QPushButton::clicked, this, [this, version] { use(version); });
  }
  auto pane = new QWidget(splitter);
  auto column = new QVBoxLayout(pane); column->setContentsMargins(0, 0, 0, 0);
  auto row = new QHBoxLayout;
  row->addWidget(new QLabel(tr("Result — editable draft"), pane));
  row->addStretch();
  auto working = new QPushButton(tr("Use Working File"), pane);
  working->setObjectName("ConflictUseWorking"); working->setEnabled(mReady);
  row->addWidget(working);
  connect(working, &QPushButton::clicked, this, [this] { use(mSnapshot.working); });
  column->addLayout(row);
  mEditor = new TextEditor(pane); mEditor->setObjectName("ConflictResult");
  mEditor->setStatusDiff(false); mEditor->setMarginWidthN(TextEditor::LineNumber, 42);
  column->addWidget(mEditor, 1);
  mStatus = new QLabel(this); mStatus->setObjectName("ConflictStatus");
  mStatus->setWordWrap(true); mStatus->setTextFormat(Qt::PlainText);
  layout->addWidget(mStatus);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
  mSave = buttons->addButton(tr("Save and Mark Resolved"), QDialogButtonBox::AcceptRole);
  mSave->setObjectName("ConflictSaveResolved"); mSave->setEnabled(mReady);
  connect(mSave, &QPushButton::clicked, this, &ConflictSolverDialog::save);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);
  if (mReady) use(mSnapshot.working);
  else { mStatus->setText(error); MainWindow::showOperationError(this, tr("Open Conflict Solver"), error, mRepo.workdir().path()); }
}

void ConflictSolverDialog::use(const git::ConflictVersion &version) {
  mResult = version;
  mEditable = version.exists && editable(version.bytes);
  display(mEditor, mSnapshot.path, version);
  mEditor->setReadOnly(!mEditable);
  mStatus->setText(!version.exists ? tr("Result: delete the file. Save and Mark Resolved confirms this deletion.")
                    : !mEditable ? tr("Result: exact source bytes retained. Binary/non-UTF-8 content is not editable.")
                    : tr("Result is a draft. Remove conflict markers before saving."));
}

void ConflictSolverDialog::save() {
  if (!mReady) return;
  if (mEditable) {
    mResult.bytes = mEditor->get_text_range(0, mEditor->textLength());
    for (const auto &line : mResult.bytes.split('\n')) {
      if (line.startsWith("<<<<<<< ") || line == "=======" || line.startsWith(">>>>>>> ")) {
        mStatus->setText(tr("Conflict markers remain in the result. Resolve them before saving."));
        return;
      }
    }
  }
  const auto error = git::ConflictSolverState::resolve(mSnapshot, mResult);
  if (!error.isEmpty()) { mStatus->setText(error); MainWindow::showOperationError(this, tr("Save and Mark Resolved"), error, mRepo.workdir().path()); return; }
  const bool reloaded = mRepo.index().reload();
  emit resolved();
  if (!reloaded) {
    mReady = false;
    mSave->setEnabled(false);
    mStatus->setText(tr("The result was saved and staged successfully, but refreshing the application's index failed. Close this window and refresh or reopen the repository. Do not save again."));
    MainWindow::showOperationError(this, tr("Refresh Index after Conflict Resolution"), mStatus->text(), mRepo.workdir().path());
    return;
  }
  accept();
}
