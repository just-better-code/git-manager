// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "BisectDialog.h"
#include "CommitGraphPicker.h"
#include "git/Repository.h"
#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>

BisectDialog::BisectDialog(const git::Repository &repo, QWidget *parent)
    : QDialog(parent), mWorkdir(repo.workdir().path()) {
  setAttribute(Qt::WA_DeleteOnClose);
  setObjectName("BisectDialog"); setWindowTitle(tr("Bisect"));
  setWindowModality(Qt::WindowModal); resize(920, 720);
  auto layout = new QVBoxLayout(this);
  auto help = new QLabel(tr("Find the commit that introduced a problem. Choose known Good and Bad commits, "
      "then test each checked-out candidate and mark its result. Skip commits you cannot test. "
      "Close keeps the native session; Reset returns to the original branch or commit."), this);
  help->setWordWrap(true); layout->addWidget(help);
  mPicker = new CommitGraphPicker(repo, this); layout->addWidget(mPicker, 2);
  const auto head = repo.head();
  if (head.isValid()) { mBad = head.target().id().toString(); mPicker->setCommit(head.target()); }
  auto bounds = new QHBoxLayout;
  mChooseGood = new QPushButton(tr("Use Selected as Good"), this);
  mChooseGood->setObjectName("BisectChooseGood");
  mChooseBad = new QPushButton(tr("Use Selected as Bad"), this);
  mChooseBad->setObjectName("BisectChooseBad");
  mBounds = new QLabel(this); mBounds->setObjectName("BisectBounds"); mBounds->setWordWrap(true);
  bounds->addWidget(mChooseGood); bounds->addWidget(mChooseBad); bounds->addWidget(mBounds, 1);
  layout->addLayout(bounds);
  mState = new QLabel(this); mState->setObjectName("BisectState");
  mState->setTextFormat(Qt::PlainText); mState->setWordWrap(true);
  mState->setTextInteractionFlags(Qt::TextSelectableByMouse); layout->addWidget(mState);
  mError = new QLabel(this); mError->setObjectName("BisectError");
  mError->setTextFormat(Qt::PlainText); mError->setWordWrap(true); layout->addWidget(mError);
  mLog = new QPlainTextEdit(this); mLog->setObjectName("BisectLog");
  mLog->setReadOnly(true); layout->addWidget(mLog, 1);
  auto actions = new QHBoxLayout;
  auto button = [&](const QString &text, const char *name) {
    auto value = new QPushButton(text, this); value->setObjectName(name);
    value->setAutoDefault(false); actions->addWidget(value); return value;
  };
  mStart = button(tr("Start Bisect…"), "StartBisect");
  mGoodButton = button(tr("Mark Good"), "BisectMarkGood");
  mBadButton = button(tr("Mark Bad"), "BisectMarkBad");
  mSkip = button(tr("Skip"), "BisectSkip");
  mRetry = button(tr("Retry Checkout"), "BisectRetryCheckout");
  layout->addLayout(actions);
  auto buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  mReset = buttons->addButton(tr("Reset / Return to Original…"), QDialogButtonBox::ActionRole);
  mReset->setObjectName("BisectReset"); mReset->setAutoDefault(false);
  mReload = buttons->addButton(tr("Reload"), QDialogButtonBox::ActionRole);
  mReload->setObjectName("BisectReload"); layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::rejected, this, &BisectDialog::reject);
  connect(mChooseGood, &QPushButton::clicked, this, [this] { choose(true); });
  connect(mChooseBad, &QPushButton::clicked, this, [this] { choose(false); });
  connect(mPicker, &CommitGraphPicker::targetChanged, this, &BisectDialog::update);
  connect(mStart, &QPushButton::clicked, this, &BisectDialog::start);
  connect(mGoodButton, &QPushButton::clicked, this, [this] { act(git::BisectWorkflow::Good); });
  connect(mBadButton, &QPushButton::clicked, this, [this] { act(git::BisectWorkflow::Bad); });
  connect(mSkip, &QPushButton::clicked, this, [this] { act(git::BisectWorkflow::Skip); });
  connect(mRetry, &QPushButton::clicked, this, [this] { act(git::BisectWorkflow::RetryCheckout); });
  connect(mReload, &QPushButton::clicked, this, &BisectDialog::reload);
  connect(mReset, &QPushButton::clicked, this, [this] {
    auto confirm = new QMessageBox(QMessageBox::Question, tr("Leave Bisect?"),
        tr("Return to %1 and end the native bisect session?").arg(mSnapshot.original), QMessageBox::Cancel, this);
    confirm->setObjectName("BisectResetConfirmation"); confirm->setAttribute(Qt::WA_DeleteOnClose);
    confirm->setDefaultButton(QMessageBox::Cancel);
    auto reset = confirm->addButton(tr("Return to Original"), QMessageBox::AcceptRole);
    reset->setObjectName("ConfirmBisectReset");
    mBusy = true; update();
    connect(confirm, &QMessageBox::finished, this, [this, confirm, reset] {
      mBusy = false;
      if (confirm->clickedButton() == reset) act(git::BisectWorkflow::Reset);
      else update();
    });
    confirm->open();
  });
  reload();
}
BisectDialog::~BisectDialog() {
  for (auto child : findChildren<QObject *>()) disconnect(child, nullptr, this, nullptr);
}
void BisectDialog::update() {
  const bool active = mSnapshot.active;
  mPicker->setVisible(!active); mChooseGood->setVisible(!active); mChooseBad->setVisible(!active);
  mBounds->setVisible(!active);
  mBounds->setText(tr("Good: %1\nBad: %2").arg(mGood.isEmpty() ? tr("choose a commit") : mGood.left(12), mBad.left(12)));
  const bool writable = !mBusy && mSnapshot.blockReason.isEmpty() && !mSnapshot.fingerprint.isEmpty();
  mPicker->setEnabled(!mBusy);
  mChooseGood->setEnabled(!mBusy && mPicker->target().isValid());
  mChooseBad->setEnabled(mChooseGood->isEnabled());
  mStart->setVisible(!active); mStart->setEnabled(writable && !mGood.isEmpty() && !mBad.isEmpty() && mGood != mBad);
  const bool candidate = writable && active && !mSnapshot.found && !mSnapshot.ambiguous && !mSnapshot.checkoutNeeded;
  mGoodButton->setText(tr("Mark %1").arg(mSnapshot.goodTerm));
  mBadButton->setText(tr("Mark %1").arg(mSnapshot.badTerm));
  for (auto button : {mGoodButton, mBadButton, mSkip}) { button->setVisible(active); button->setEnabled(candidate); }
  mRetry->setVisible(active && mSnapshot.checkoutNeeded); mRetry->setEnabled(writable && mSnapshot.checkoutNeeded);
  mReset->setEnabled(writable && active && mSnapshot.resetReason.isEmpty());
  mReset->setToolTip(mSnapshot.resetReason);
  mReload->setEnabled(!mBusy);
  if (mBusy) return;
  QString text;
  if (!active) text = tr("No native bisect session is active. Start requires clean tracked files and staging.");
  else if (mSnapshot.found) text = tr("First %1 commit: %2").arg(mSnapshot.badTerm, mSnapshot.firstBad);
  else if (mSnapshot.ambiguous) text = tr("Skipped commits prevent a unique result. Possible first %1 commits:\n%2")
      .arg(mSnapshot.badTerm, mSnapshot.possibleBad.join('\n'));
  else text = tr("Test native candidate: %1\nOriginal: %2\nMarked %3: %4; skipped: %5")
      .arg(mSnapshot.candidate, mSnapshot.original, mSnapshot.goodTerm).arg(mSnapshot.good.size()).arg(mSnapshot.skipped.size());
  if (active && mSnapshot.checkoutNeeded)
    text += '\n' + tr("Actual HEAD is %1. Retry Checkout before testing or marking the candidate.").arg(mSnapshot.head);
  if (!mSnapshot.blockReason.isEmpty()) text += '\n' + mSnapshot.blockReason;
  if (active && !mSnapshot.resetReason.isEmpty()) text += '\n' + mSnapshot.resetReason;
  mState->setText(text);
}
void BisectDialog::choose(bool good) {
  const auto selected = mPicker->target();
  if (!selected.isValid()) return;
  (good ? mGood : mBad) = selected.id().toString(); update();
}
void BisectDialog::apply(const git::BisectResult &result) {
  mBusy = false;
  if (!result.snapshot.workdir.isEmpty()) mSnapshot = result.snapshot;
  mError->setText(result.error + (result.attempted && !result.ok()
      ? '\n' + tr("The command may have changed the native session. The displayed state has been reloaded; use Reload if Git is still running.") : QString()));
  mLog->setPlainText(result.output.isEmpty() ? mSnapshot.log : result.output + "\n\n" + mSnapshot.log);
  update();
  if (result.attempted) emit repositoryChanged();
}
void BisectDialog::reload() {
  mBusy = true; update(); mState->setText(tr("Reading native bisect state…"));
  const auto workdir = mWorkdir;
  auto worker = new QFutureWatcher<git::BisectResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker] { const auto result = worker->result(); worker->deleteLater(); apply(result); });
  worker->setFuture(QtConcurrent::run([workdir] { return git::BisectWorkflow::inspect(workdir); }));
}
void BisectDialog::start() {
  if (!mStart->isEnabled()) return;
  const auto snapshot = mSnapshot; const auto good = mGood, bad = mBad;
  auto confirm = new QMessageBox(QMessageBox::Question, tr("Start Bisect?"),
      tr("Search between Good %1 and Bad %2?\nGit will check out candidates for testing; the original branch is retained.").arg(good.left(12), bad.left(12)),
      QMessageBox::Cancel, this);
  confirm->setObjectName("BisectStartConfirmation"); confirm->setAttribute(Qt::WA_DeleteOnClose); confirm->setDefaultButton(QMessageBox::Cancel);
  auto start = confirm->addButton(tr("Start Bisect"), QMessageBox::AcceptRole); start->setObjectName("ConfirmStartBisect");
  mBusy = true; update();
  connect(confirm, &QMessageBox::finished, this, [this, confirm, start, snapshot, good, bad] {
    if (confirm->clickedButton() != start) { mBusy = false; update(); return; }
    auto worker = new QFutureWatcher<git::BisectResult>(this);
    connect(worker, &QFutureWatcherBase::finished, this, [this, worker] { const auto result = worker->result(); worker->deleteLater(); apply(result); });
    worker->setFuture(QtConcurrent::run([snapshot, good, bad] { return git::BisectWorkflow::start(snapshot, good, bad); }));
  });
  confirm->open();
}
void BisectDialog::act(git::BisectWorkflow::Action action) {
  if (mBusy) return;
  const auto snapshot = mSnapshot;
  mBusy = true; update(); mState->setText(tr("Running native bisect…"));
  auto worker = new QFutureWatcher<git::BisectResult>(this);
  connect(worker, &QFutureWatcherBase::finished, this, [this, worker] { const auto result = worker->result(); worker->deleteLater(); apply(result); });
  worker->setFuture(QtConcurrent::run([snapshot, action] { return git::BisectWorkflow::act(snapshot, action); }));
}
void BisectDialog::reject() { if (!mBusy) QDialog::reject(); }
void BisectDialog::closeEvent(QCloseEvent *event) { if (mBusy) event->ignore(); else QDialog::closeEvent(event); }
