//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//          Copyright (c) 2023, Gittyup Contributors
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "DetailView.h"
#include "Badge.h"
#include "MenuBar.h"
#include "MainWindow.h"
#include "ToolBar.h"
#include "DoubleTreeWidget.h"
#include "CommitEditor.h"
#include "DiffTreeModel.h"
#include "TreeView.h"
#include "TreeProxy.h"
#include <QDialog>
#include <QHeaderView>
#include "conf/Settings.h"
#include "git/Commit.h"
#include "git/Config.h"
#include "git/Diff.h"
#include "git/Repository.h"
#include "git/Signature.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QActionGroup>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPoint>
#include <QPushButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QStyle>
#include <QTextEdit>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <QtConcurrent>
#include <functional>

namespace {

class WorkspaceCommitDialog : public QDialog {
public:
  using QDialog::QDialog;
  void done(int result) override {
    if (!property("commitBusy").toBool()) QDialog::done(result);
  }
};

const int kSize = 64;
const char *kCacheKey = "cache_key";
const QString kRangeFmt = "%1..%2";
const QString kDateRangeFmt = "%1-%2";
const QString kBoldFmt = "<b>%1</b>";
const QString kItalicFmt = "<i>%1</i>";
const QString kLinkFmt = "<a href='%1'>%2</a>";
const QString kAuthorFmt = "<b>%1 &lt;%2&gt;</b>";
const QString kAltFmt = "<span style='color: %1'>%2</span>";
const QString kUrl = "https://www.gravatar.com/avatar/%1?s=%2&d=mm";

const Qt::TextInteractionFlags kTextFlags =
    Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse;

QString brightText(const QString &text) {
  return kAltFmt.arg(QPalette().color(QPalette::BrightText).name(), text);
}

class MessageLabel : public QTextEdit {
public:
  MessageLabel(QWidget *parent = nullptr) : QTextEdit(parent) {
    setObjectName("MessageLabel");
    setFrameShape(QFrame::NoFrame);
    setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    setReadOnly(true);
    document()->setDocumentMargin(0);

    // Notify the layout system when size hint changes.
    connect(document()->documentLayout(),
            &QAbstractTextDocumentLayout::documentSizeChanged, this,
            &MessageLabel::updateGeometry);
  }

protected:
  QSize minimumSizeHint() const override {
    QSize size = QTextEdit::minimumSizeHint();
    return QSize(size.width(), fontMetrics().lineSpacing());
  }

  QSize viewportSizeHint() const override {
    // Choose the smaller of the height of the document or five lines.
    QSize size = QTextEdit::viewportSizeHint();
    int height = document()->documentLayout()->documentSize().height();
    return QSize(size.width(), qMin(height, 5 * fontMetrics().lineSpacing()));
  }
};

class CommitFilesProxy : public TreeProxy {
public:
  CommitFilesProxy(QAbstractItemModel *model, QObject *parent) : TreeProxy(false, model, parent) {}
  QStringList paths;
  std::function<void()> staged;
  void setPaths(const QStringList &value) { paths = value; invalidate(); }
  bool setData(const QModelIndex &index, const QVariant &value, int role) override {
    const auto result = TreeProxy::setData(index, value, role, false);
    if (result && role == Qt::CheckStateRole && staged) staged();
    return result;
  }
protected:
  bool filterAcceptsRow(int row, const QModelIndex &parent) const override {
    const auto index = sourceModel()->index(row, 0, parent);
    return !sourceModel()->hasChildren(index) &&
        (paths.isEmpty() || paths.contains(index.data(Qt::EditRole).toString()));
  }
};

class StackedWidget : public QStackedWidget {
public:
  StackedWidget(QWidget *parent = nullptr) : QStackedWidget(parent) {}

  QSize sizeHint() const override { return currentWidget()->sizeHint(); }

  QSize minimumSizeHint() const override {
    return currentWidget()->minimumSizeHint();
  }
};

// Let Qt account for wrapped identities and long locale dates when a History
// panel is narrowed. Manual label positions clipped the date on some styles.
class AuthorCommitterDate : public QWidget {
public:
  AuthorCommitterDate(QWidget *parent = nullptr) : QWidget(parent) {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    mAuthor = new QLabel(this);
    mAuthor->setObjectName("CommitAuthor");
    mCommitter = new QLabel(this);
    mCommitter->setObjectName("CommitCommitter");
    mDate = new QLabel(this);
    mDate->setObjectName("CommitDate");
    for (auto label : {mAuthor, mCommitter, mDate}) {
      label->setTextInteractionFlags(kTextFlags);
      label->setWordWrap(true);
      label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
      layout->addWidget(label);
    }
    mCommitter->hide();
  }

  void setAuthorCommitter(const QString &author, const QString &committer) {
    const bool same = author == committer;
    mAuthor->setText((same ? tr("Author/Committer: %1") : tr("Author: %1")).arg(author));
    mCommitter->setText(tr("Committer: %1").arg(committer));
    mCommitter->setVisible(!same);
  }

  void setDate(const QString &date) { mDate->setText(date); }

private:
  QLabel *mAuthor;
  QLabel *mCommitter;
  QLabel *mDate;
};

class CommitDetail : public QFrame {
  Q_OBJECT

public:
  CommitDetail(QWidget *parent = nullptr) : QFrame(parent) {
    mAuthorCommitterDate = new AuthorCommitterDate(this);

    mHash = new QLabel(this);
    mHash->setTextInteractionFlags(kTextFlags);

    QToolButton *copy = new QToolButton(this);
    copy->setText(tr("Copy"));
    connect(copy, &QToolButton::clicked,
            [this] { QApplication::clipboard()->setText(mId); });

    mRefs = new Badge(QList<Badge::Label>(), this);
    mParents = new QLabel(this);
    mParents->setTextInteractionFlags(kTextFlags);

    QHBoxLayout *line3 = new QHBoxLayout;
    line3->addWidget(mHash);
    line3->addWidget(copy);
    line3->addWidget(mParents);
    line3->addStretch();
    line3->addWidget(mRefs);

    QVBoxLayout *details = new QVBoxLayout;
    details->setSpacing(6);
    details->addWidget(mAuthorCommitterDate); // line 1 + 2
    details->addLayout(line3);

    mPicture = new QLabel(this);

    QHBoxLayout *header = new QHBoxLayout;
    header->addLayout(details);
    header->addWidget(mPicture);

    mSeparator = new QFrame(this);
    mSeparator->setObjectName("separator");
    mSeparator->setFrameShape(QFrame::HLine);

    mMessage = new MessageLabel(this);
    connect(mMessage, &QTextEdit::copyAvailable, MenuBar::instance(this),
            &MenuBar::updateCutCopyPaste);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addLayout(header);
    layout->addWidget(mSeparator);
    layout->addWidget(mMessage);

    connect(&mMgr, &QNetworkAccessManager::finished, this,
            &CommitDetail::setPicture);

    RepoView *view = RepoView::parentView(this);
    connect(mHash, &QLabel::linkActivated, view, &RepoView::visitLink);
    connect(mParents, &QLabel::linkActivated, view, &RepoView::visitLink);

    connect(&mWatcher, &QFutureWatcher<QString>::finished, this, [this] {
      QString result = mWatcher.result();
      if (result.contains('+'))
        mRefs->appendLabel({Badge::Label::Type::Ref, result, false, true});
    });

    // Respond to reference changes.
    auto resetRefs = [this] {
      RepoView *view = RepoView::parentView(this);
      setReferences(view->commits());
    };

    git::RepositoryNotifier *notifier = view->repo().notifier();
    connect(notifier, &git::RepositoryNotifier::referenceAdded, this, resetRefs);
    connect(notifier, &git::RepositoryNotifier::referenceRemoved, this, resetRefs);
    connect(notifier, &git::RepositoryNotifier::referenceUpdated, this, resetRefs);
  }

  void setReferences(const QList<git::Commit> &commits) {
    QList<Badge::Label> refs;
    for (const git::Commit &commit : commits) {
      for (const git::Reference &ref : commit.refs())
        refs.append(
            {Badge::Label::Type::Ref, ref.name(), ref.isHead(), ref.isTag()});
    }

    mRefs->setLabels(refs);

    // Compute description asynchronously.
    if (commits.size() == 1)
      mWatcher.setFuture(
          QtConcurrent::run(&git::Commit::description, commits.first()));
  }

  void setCommits(const QList<git::Commit> &commits) {
    // Clear fields.
    mHash->setText(QString());
    mAuthorCommitterDate->setDate(QString());
    mAuthorCommitterDate->setAuthorCommitter(QString(), QString());
    mParents->setText(QString());
    mMessage->setPlainText(QString());
    mPicture->setPixmap(QPixmap());

    mParents->setVisible(false);
    mSeparator->setVisible(false);
    mMessage->setVisible(false);

    // Reset references.
    setReferences(commits);

    if (commits.isEmpty())
      return;

    // Show range details.
    if (commits.size() > 1) {
      git::Commit last = commits.last();
      git::Commit first = commits.first();

      // Add names.
      QSet<QString> authors, committers;
      for (const git::Commit &commit : commits) {
        authors.insert(kBoldFmt.arg(commit.author().name()));
        committers.insert(kBoldFmt.arg(commit.committer().name()));
      }
      QStringList author = authors.values();
      if (author.size() > 3)
        author = author.mid(0, 3) << kBoldFmt.arg("...");
      QStringList committer = committers.values();
      if (committer.size() > 3)
        committer = committer.mid(0, 3) << kBoldFmt.arg("...");
      mAuthorCommitterDate->setAuthorCommitter(author.join(", "),
                                               committer.join(", "));

      // Set date range.
      QDate lastDate = last.committer().date().toLocalTime().date();
      QDate firstDate = first.committer().date().toLocalTime().date();
      QString lastDateStr = QLocale().toString(lastDate, QLocale::ShortFormat);
      QString firstDateStr =
          QLocale().toString(firstDate, QLocale::ShortFormat);
      QString dateStr = (lastDate == firstDate)
                            ? lastDateStr
                            : kDateRangeFmt.arg(lastDateStr, firstDateStr);
      mAuthorCommitterDate->setDate(brightText(dateStr));

      // Set id range.
      QUrl lastUrl;
      lastUrl.setScheme("id");
      lastUrl.setPath(last.id().toString());
      QString lastId = kLinkFmt.arg(lastUrl.toString(), last.shortId());

      QUrl firstUrl;
      firstUrl.setScheme("id");
      firstUrl.setPath(first.id().toString());
      QString firstId = kLinkFmt.arg(firstUrl.toString(), first.shortId());

      QString range = kRangeFmt.arg(lastId, firstId);
      mHash->setText(brightText(tr("Range:")) + " " + range);

      // Remember the range.
      mId = kRangeFmt.arg(last.id().toString(), first.id().toString());

      return;
    }

    // Show commit details.
    mParents->setVisible(true);
    mSeparator->setVisible(true);
    mMessage->setVisible(true);

    // Populate details.
    git::Commit commit = commits.first();
    git::Signature author = commit.author();
    git::Signature committer = commit.committer();
    QDateTime date = commit.committer().date().toLocalTime();
    mHash->setText(brightText(tr("Id:")) + " " + commit.shortId());
    mAuthorCommitterDate->setDate(
        brightText(QLocale().toString(date, QLocale::LongFormat)));
    mAuthorCommitterDate->setAuthorCommitter(
        kAuthorFmt.arg(author.name().toHtmlEscaped(), author.email().toHtmlEscaped()),
        kAuthorFmt.arg(committer.name().toHtmlEscaped(), committer.email().toHtmlEscaped()));

    QStringList parents;
    for (const git::Commit &parent : commit.parents()) {
      QUrl url;
      url.setScheme("id");
      url.setPath(parent.id().toString());
      parents.append(kLinkFmt.arg(url.toString(), parent.shortId()));
    }

    QString initial = kItalicFmt.arg(tr("initial commit"));
    QString text = parents.isEmpty() ? initial : parents.join(", ");
    mParents->setText(brightText(tr("Parents:")) + " " + text);

    QString msg = commit.message(git::Commit::SubstituteEmoji).trimmed();
    mMessage->setPlainText(msg);

    const bool showAvatars =
        Settings::instance()->value(Setting::Id::ShowAvatars).toBool();
    if (showAvatars) {
      auto w = window();
      auto w_handler = w->windowHandle();

      int size = kSize * w_handler->devicePixelRatio();
      QByteArray email = commit.author().email().trimmed().toLower().toUtf8();
      QByteArray hash =
          QCryptographicHash::hash(email, QCryptographicHash::Md5);

      // Check the cache first.
      QByteArray key = hash.toHex() + '@' + QByteArray::number(size);
      mPicture->setPixmap(mCache.value(key));

      // Request the image from gravatar.
      if (!mCache.contains(key)) {
        QUrl url(
            kUrl.arg(QString::fromUtf8(hash.toHex()), QString::number(size)));
        QNetworkReply *reply = mMgr.get(QNetworkRequest(url));
        reply->setProperty(kCacheKey, key);
      }
    }

    // Remember the id.
    mId = commit.id().toString();
  }

  void setPicture(QNetworkReply *reply) {
    // Load source.
    QPixmap source;
    source.loadFromData(reply->readAll());

    // Render clipped to circle.
    QPixmap pixmap(source.size());
    pixmap.fill(Qt::transparent);

    // Clip to path. The region overload doesn't antialias.
    QPainterPath path;
    path.addEllipse(pixmap.rect());

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setClipPath(path);
    painter.drawPixmap(0, 0, source);

    // Cache the transformed pixmap.
    pixmap.setDevicePixelRatio(window()->windowHandle()->devicePixelRatio());
    mCache.insert(reply->property(kCacheKey).toByteArray(), pixmap);
    mPicture->setPixmap(pixmap);
    reply->deleteLater();
  }

  void cancelBackgroundTasks() {
    // Just wait.
    mWatcher.waitForFinished();
  }

private:
  Badge *mRefs;
  QLabel *mHash;
  QLabel *mParents;
  QLabel *mPicture;
  QFrame *mSeparator;
  QTextEdit *mMessage;
  AuthorCommitterDate *mAuthorCommitterDate;

  QString mId;
  QNetworkAccessManager mMgr;
  QMap<QByteArray, QPixmap> mCache;
  QFutureWatcher<QString> mWatcher;
};

} // namespace

ContentWidget::ContentWidget(QWidget *parent) : QWidget(parent) {}

ContentWidget::~ContentWidget() {}

DetailView::DetailView(const git::Repository &repo, QWidget *parent)
    : QWidget(parent) {
  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  mDetail = new StackedWidget(this);
  mDetail->setObjectName("HistoricalCommitDetails");
  mDetail->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  mDetail->setVisible(false);
  layout->addWidget(mDetail);

  // Shown when a commit is selected
  mDetail->addWidget(new CommitDetail(this));

  // Working-tree messages are composed in a dialog, leaving the workspace
  // available for files, changes, and the journal.
  mDetail->addWidget(new QWidget(this));
  mCommitDialog = new WorkspaceCommitDialog(this);
  mCommitDialog->setObjectName("WorkspaceCommitDialog");
  mCommitDialog->setWindowTitle(tr("Commit"));
  mCommitDialog->setWindowModality(Qt::WindowModal);
  mCommitDialog->resize(760, 650);
  auto dialogLayout = new QVBoxLayout(mCommitDialog);
  auto title = new QLabel(tr("Commit local or staged changes"), mCommitDialog);
  auto titleFont = title->font();
  titleFont.setPointSize(titleFont.pointSize() + 3);
  title->setFont(titleFont);
  dialogLayout->addWidget(title);
  auto hint = new QLabel(tr("Select staged content below and provide a commit message. Click a file's status icon to stage or unstage it."), mCommitDialog);
  hint->setWordWrap(true);
  dialogLayout->addWidget(hint);
  mCommitFiles = new DiffTreeModel(repo, mCommitDialog);
  mCommitFiles->enableListView(true);
  auto files = new TreeView(mCommitDialog, "CommitFiles");
  auto proxy = new CommitFilesProxy(mCommitFiles, files);
  proxy->setRecursiveFilteringEnabled(true);
  proxy->enableFilter(false);
  files->setModel(proxy);
  files->updateView();
  files->setRootIsDecorated(false);
  files->setSelectionBehavior(QAbstractItemView::SelectRows);
  files->header()->setSectionResizeMode(QHeaderView::Interactive);
  files->header()->setStretchLastSection(true);
  dialogLayout->addWidget(files, 2);
  mAuthorLabel = new QLabel(mCommitDialog);
  mAuthorLabel->setTextFormat(Qt::TextFormat::RichText);
  connect(mAuthorLabel, &QLabel::linkActivated, this, &DetailView::authorLinkActivated);
  updateAuthor();
  dialogLayout->addWidget(mAuthorLabel);
  mCommitEditor = new CommitEditor(repo, mCommitDialog);
  proxy->staged = [this] { mCommitEditor->refreshCommitReview(); };
  connect(mCommitEditor, &CommitEditor::amendChanged, this, &DetailView::updateAuthor);
  dialogLayout->addWidget(mCommitEditor, 1);
  connect(RepoView::parentView(this), &RepoView::commitCreated, this, [this] {
    mCommitEditor->resetAfterCommit();
    mCommitDialog->accept();
  });

  mContent = new DoubleTreeWidget(repo, this);
  layout->addWidget(mContent, 1);
  connect(RepoView::parentView(this), &RepoView::workspaceLayoutChanged,
          this, &DetailView::updateCommitDetailsVisibility);
}

DetailView::~DetailView() {}

void DetailView::focusCommitEditor() {
  updateCommitDialog();
  mCommitDialog->show();
  mCommitDialog->raise();
  mCommitDialog->activateWindow();
  if (auto message = mCommitEditor->findChild<QTextEdit *>("MessageEditor"))
    message->setFocus(Qt::ShortcutFocusReason);
}

void DetailView::commit(bool force) {
  Q_UNUSED(force)
  focusCommitEditor();
}

void DetailView::beginAmend() { mCommitEditor->beginAmend(); updateCommitDialog(); }

bool DetailView::beginSelectedCommit(const QStringList &paths) {
  if (!mCommitEditor->beginSelectedCommit(paths)) return false;
  updateCommitDialog();
  return true;
}

bool DetailView::isCommitEnabled() const {
  return RepoView::parentView(this)->repo().isValid();
}

bool DetailView::isRebaseContinueVisible() const {
  return (mDetail->currentIndex() == EditorIndex &&
          mCommitEditor->isRebaseContinueVisible());
}

bool DetailView::isRebaseAbortVisible() const {
  return (mDetail->currentIndex() == EditorIndex &&
          mCommitEditor->isRebaseAbortVisible());
}

void DetailView::stage() {
  if (mContent->isLoadingDiff()) { mContent->stageSelection(true); return; }
  Q_ASSERT(isStageEnabled());
  mCommitEditor->stage();
}

bool DetailView::isStageEnabled() const {
  return (!mContent->isLoadingDiff() && mDetail->currentIndex() == EditorIndex &&
          mCommitEditor->isStageEnabled());
}

void DetailView::unstage() {
  if (mContent->isLoadingDiff()) { mContent->stageSelection(false); return; }
  Q_ASSERT(isUnstageEnabled());
  mCommitEditor->unstage();
}

bool DetailView::isUnstageEnabled() const {
  return (!mContent->isLoadingDiff() && mDetail->currentIndex() == EditorIndex &&
          mCommitEditor->isUnstageEnabled());
}

QString DetailView::file() const {
  return mContent->selectedFile();
}

void DetailView::setCommitMessage(const QString &message) {
  mCommitEditor->setMessage(message);
}

QString DetailView::commitMessage() const { return mCommitEditor->message(); }

void DetailView::updateCommitDetailsVisibility() {
  const auto view = RepoView::parentView(this);
  mDetail->setVisible(view->workspaceLayout() == RepoView::HistoryLayout &&
                      !view->commits().isEmpty());
}

void DetailView::setDiff(const git::Diff &diff, const QString &file,
                         const QString &pathspec) {
  RepoView *view = RepoView::parentView(this);
  QList<git::Commit> commits = view->commits();

  mDetail->setCurrentIndex(commits.isEmpty() ? EditorIndex : CommitIndex);
  updateCommitDetailsVisibility();

  updateCommitDialog();
  if (!commits.isEmpty()) {
    static_cast<CommitDetail *>(mDetail->currentWidget())->setCommits(commits);
  }

  mContent->setDiff(diff, file, pathspec);
  mCommitEditor->setIndexLoading(false);
  mCommitFiles->setWritesEnabled(true);
  if (auto main = qobject_cast<MainWindow *>(view->window())) main->toolBar()->updateRepository();

  // Update menu actions.
  MenuBar::instance(this)->updateRepository();
}

void DetailView::updateCommitDialog() {
  // The composer always edits the index, including when a clean repository
  // has no Working Tree row and the graph remains on a historical commit.
  const auto status = RepoView::parentView(this)->workingTreeDiff();
  // The status worker owns a separate Index wrapper. Native selected staging
  // must refresh that exact wrapper before rendering its cached stage states.
  if (status.isValid() && status.index().isValid() && !status.index().reload()) {
    mCommitEditor->setDiff(git::Diff());
    mCommitFiles->setDiff(git::Diff());
    return;
  }
  mCommitEditor->setDiff(status);
  mCommitFiles->setDiff(status);
  mCommitEditor->setIndexLoading(mContent->isLoadingDiff());
  mCommitFiles->setWritesEnabled(!mContent->isLoadingDiff());
  if (auto files = mCommitDialog->findChild<TreeView *>("CommitFiles")) {
    static_cast<CommitFilesProxy *>(files->model())->setPaths(mCommitEditor->commitPaths());
    files->updateView();
    files->expandAll();
  }
}

void DetailView::setLoading() {
  // Commit metadata (author, date, message, parents, refs, ...) comes from
  // the selected commit(s), not the diff, so this can easily be shown
  // immediatly.
  RepoView *view = RepoView::parentView(this);
  QList<git::Commit> commits = view->commits();
  updateCommitDetailsVisibility();
  if (!commits.isEmpty()) {
    mDetail->setCurrentIndex(CommitIndex);
    static_cast<CommitDetail *>(mDetail->currentWidget())->setCommits(commits);
  }

  // Incidate data loading while we wait for data to arrive
  mContent->setLoading();
  mCommitFiles->setWritesEnabled(false);
  mCommitEditor->setIndexLoading(true);
  MenuBar::instance(this)->updateRepository();
  if (auto main = qobject_cast<MainWindow *>(view->window())) main->toolBar()->updateRepository();
}

void DetailView::cancelBackgroundTasks() {
  CommitDetail *cd = static_cast<CommitDetail *>(mDetail->widget(CommitIndex));
  cd->cancelBackgroundTasks();

  mContent->cancelBackgroundTasks();
}

void DetailView::find() {
  mContent->find();
}

void DetailView::findNext() {
  mContent->findNext();
}

void DetailView::findPrevious() {
  mContent->findPrevious();
}

QString DetailView::overrideUser() const { return mOverrideUser; }

QString DetailView::overrideEmail() const { return mOverrideEmail; }

void DetailView::updateAuthor() {
  git::Config config = RepoView::parentView(this)->repo().gitConfig();
  const auto amended = mCommitEditor ? mCommitEditor->amendedHead() : git::Reference();
  const auto authorName = amended.isValid() ? amended.target().author().name()
                                           : config.value<QString>("user.name");
  const auto authorEmail = amended.isValid() ? amended.target().author().email()
                                            : config.value<QString>("user.email");

  QString text = "<a href=\"changeAuthor\"><b>" + tr("Author:") + "</b></a> ";

  if (mOverrideUser.isEmpty())
    text += authorName.toHtmlEscaped();
  else
    text += mOverrideUser.toHtmlEscaped();

  if (mOverrideEmail.isEmpty())
    text +=
        " &lt;" + authorEmail.toHtmlEscaped() + "&gt;";
  else
    text += " &lt;" + mOverrideEmail.toHtmlEscaped() + "&gt;";

  if (!mOverrideUser.isEmpty() || !mOverrideEmail.isEmpty())
    text += " (<a href=\"reset\">" + tr("reset") + "</a>)";

  mAuthorLabel->setText(text);
}

void DetailView::authorLinkActivated(const QString &href) {
  if (href == "changeAuthor") {
    QDialog *dialog = new QDialog(this);
    QFormLayout *layout = new QFormLayout(dialog);

    layout->addRow(
        new QLabel(tr("Here you can set the author used for committing\n"
                      "These settings will not be saved permanently")));

    QLineEdit *userEdit = new QLineEdit(mOverrideUser, dialog);
    layout->addRow(tr("Author:"), userEdit);

    QLineEdit *emailEdit = new QLineEdit(mOverrideEmail, dialog);
    layout->addRow(tr("Email:"), emailEdit);

    QDialogButtonBox *buttons = new QDialogButtonBox(dialog);
    buttons->addButton(QDialogButtonBox::Ok);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addRow(buttons);

    connect(dialog, &QDialog::accepted, [this, userEdit, emailEdit]() {
      mOverrideUser = userEdit->text();
      mOverrideEmail = emailEdit->text();
      updateAuthor();
    });

    dialog->setModal(true);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();

  } else if (href == "reset") {
    mOverrideUser = "";
    mOverrideEmail = "";
    updateAuthor();
  }
}

#include "DetailView.moc"
