//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "CloneDialog.h"
#include "git/Remote.h"
#include "git/Repository.h"
#include "git/Result.h"
#include "log/LogEntry.h"
#include "log/LogView.h"
#include "ui/ExpandButton.h"
#include "ui/MainWindow.h"
#include "ui/RemoteCallbacks.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QUrl>
#include <QtConcurrent>
#include <climits>

namespace {

const QString kPathKey = "repo/path";

class RemotePage : public QWizardPage {
  Q_OBJECT

public:
  RemotePage(Repository *repo, QWidget *parent = nullptr)
      : QWizardPage(parent) {
    setTitle(tr("Remote Repository URL"));
    setSubTitle(
        repo
            ? tr("Choose protocol to authenticate with the remote.")
            : tr("Enter the URL of the remote repository or browse for a local "
                 "directory"));

    if (repo) {
      mProtocol = new QComboBox(this);
      mProtocol->addItem("HTTPS", Repository::Https);
      mProtocol->addItem("SSH", Repository::Ssh);

      // Reset URL when the protocol changes.
      using Signal = void (QComboBox::*)(int);
      auto signal = static_cast<Signal>(&QComboBox::activated);
      connect(mProtocol, signal, [this, repo] {
        int protocol = mProtocol->currentData().toInt();
        mUrl->setText(repo->url(static_cast<Repository::Protocol>(protocol)));
      });
    }

    QFrame *url = new QFrame(this);
    mUrl = new QLineEdit(url);
    mUrl->setMinimumWidth(mUrl->sizeHint().width() * 2);
    connect(mUrl, &QLineEdit::textChanged, this, &RemotePage::completeChanged);

    QPushButton *browse = nullptr;
    if (repo) {
      mUrl->setReadOnly(true);
      mUrl->setText(repo->url(Repository::Https));
    } else {
      browse = new QPushButton(tr("..."), url);
      connect(browse, &QPushButton::clicked, [this]() {
        QString title = tr("Choose Directory");
        QFileDialog *dialog =
            new QFileDialog(this, title, mUrl->text(), QString());
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::Directory);
        dialog->setOption(QFileDialog::ShowDirsOnly);
        connect(dialog, &QFileDialog::fileSelected,
                [this](const QString &file) { mUrl->setText(file); });

        dialog->open();
      });
    }

    QHBoxLayout *urlLayout = new QHBoxLayout(url);
    urlLayout->setContentsMargins(0, 0, 0, 0);
    urlLayout->addWidget(mUrl);
    if (browse)
      urlLayout->addWidget(browse);

    QLabel *label = nullptr;
    if (!repo) {
      label = new QLabel(
          tr("Examples of valid URLs include:<table cellspacing='8'>"
             "<tr><td align='right'><b>HTTPS</b></td>"
             "<td>https://hostname/path/to/repo.git</td></tr>"
             "<tr><td align='right'><b>SSH</b></td>"
             "<td>git@hostname:path/to/repo.git</td></tr>"
             "<tr><td align='right'><b>Git</b></td>"
             "<td>git://hostname/path/to/repo.git</td></tr>"
             "<tr><td align='right'><b>Local</b></td>"
             "<td>/path/to/repo, C:\\path\\to\\repo</td></tr></table>"),
          this);
    }

    QFormLayout *form = new QFormLayout(this);
    if (mProtocol)
      form->addRow(tr("Protocol:"), mProtocol);
    form->addRow(tr("URL:"), url);
    if (label)
      form->addRow(label);

    // Register field.
    registerField("url", mUrl);
  }

  bool isComplete() const override { return !mUrl->text().isEmpty(); }

private:
  QLineEdit *mUrl;
  QComboBox *mProtocol = nullptr;
};

class LocationPage : public QWizardPage {
  Q_OBJECT

public:
  LocationPage(bool init, QWidget *parent = nullptr)
      : QWizardPage(parent), mInit(init) {
    setTitle(tr("Repository Location"));
    setSubTitle(tr("Choose the name and location of the new repository. A new "
                   "directory will be created if it doesn't already exist."));
    setButtonText(init ? QWizard::FinishButton : QWizard::NextButton,
                  init ? tr("Initialize") : tr("Clone"));

    mName = new QLineEdit(this);
    mName->setMinimumWidth(mName->sizeHint().width() * 2);
    connect(mName, &QLineEdit::textChanged, this, &LocationPage::updateLabel);

    QFrame *path = new QFrame(this);
    mPath = new QLineEdit(path);
    mPath->setMinimumWidth(mPath->sizeHint().width() * 2);
    connect(mPath, &QLineEdit::textChanged, this, &LocationPage::updateLabel);

    QPushButton *browse = new QPushButton(tr("..."), path);
    connect(browse, &QPushButton::clicked, [this]() {
      QString title = tr("Choose Directory");
      QFileDialog *dialog =
          new QFileDialog(this, title, mPath->text(), QString());
      dialog->setAttribute(Qt::WA_DeleteOnClose);
      dialog->setFileMode(QFileDialog::Directory);
      dialog->setOption(QFileDialog::ShowDirsOnly);
      connect(dialog, &QFileDialog::fileSelected,
              [this](const QString &file) { mPath->setText(file); });

      dialog->open();
    });

    QHBoxLayout *pathLayout = new QHBoxLayout(path);
    pathLayout->setContentsMargins(0, 0, 0, 0);
    pathLayout->addWidget(mPath);
    pathLayout->addWidget(browse);

    QFormLayout *form = new QFormLayout;
    form->setFormAlignment(Qt::AlignLeft);
    form->addRow(tr("Name:"), mName);
    form->addRow(tr("Directory:"), path);

    QCheckBox *bare = new QCheckBox(tr("Create a bare repository"));
    form->addRow(bare);

    if (!init) {
      auto shallow = new QCheckBox(tr("Limit history to"), this);
      shallow->setObjectName("CloneShallow");
      shallow->setEnabled(git::Remote::supportsFetchDepth());
      auto depth = new QSpinBox(this);
      depth->setObjectName("CloneHistoryDepth");
      depth->setRange(1, INT_MAX - 1);
      depth->setValue(100);
      depth->setEnabled(false);
      depth->setSuffix(tr(" commits per branch"));
      auto depthRow = new QHBoxLayout;
      depthRow->addWidget(shallow);
      depthRow->addWidget(depth);
      depthRow->addStretch();
      form->addRow(tr("History:"), depthRow);
      auto help = new QLabel(tr("Leave unchecked for complete history. Shallow history can be extended later with Fetch More."), this);
      help->setWordWrap(true);
      form->addRow(QString(), help);
      if (!shallow->isEnabled()) shallow->setToolTip(tr("The installed libgit2 does not support shallow clone."));
      connect(shallow, &QCheckBox::toggled, depth, &QSpinBox::setEnabled);
      registerField("shallow", shallow);
      registerField("depth", depth);
    }

    mLabel = new QLabel(this);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(mLabel);

    // Register fields.
    registerField("name", mName);
    registerField("path", mPath);
    registerField("bare", bare);
  }

  bool isComplete() const override {
    QString path = mPath->text();
    return (!mName->text().isEmpty() && !path.isEmpty() && QDir(path).exists());
  }

  int nextId() const override { return mInit ? -1 : QWizardPage::nextId(); }

  void initializePage() override {
    QUrl url(field("url").toString());
    QString name = QFileInfo(url.path()).fileName();
    mName->setText(name.endsWith(".git") ? name.chopped(4) : name);
    mPath->setText(QSettings().value(kPathKey, QDir::homePath()).toString());
  }

private:
  void updateLabel() {
    QString fmt = tr("The new repository will be created at:"
                     "<p style='text-indent: 12px'><b>%1</b></p>");

    QString name = mName->text();
    QString path = mPath->text();
    mLabel->setText(fmt.arg(QDir(path).filePath(name)));
    mLabel->setVisible(!path.isEmpty() && !name.isEmpty());

    emit completeChanged();
  }

  bool mInit;
  QLineEdit *mName;
  QLineEdit *mPath;
  QLabel *mLabel;
};

class ClonePage : public QWizardPage {
  Q_OBJECT

public:
  ClonePage(QWidget *parent = nullptr) : QWizardPage(parent) {
    setTitle(tr("Clone Progress"));
    setSubTitle(tr("The new repository will open after the clone finishes."));

    mLogRoot = new LogEntry(this);
    mLogView = new LogView(mLogRoot, this);
    const QPointer<LogView> output = mLogView;
    MainWindow::observeOperationLog(mLogRoot, QString(), window(), [output] {
      if (!output) return;
      output->window()->show(); output->window()->raise(); output->window()->activateWindow();
      output->setFocus(Qt::ShortcutFocusReason);
    });
    connect(mLogView, &LogView::operationCanceled, this, &ClonePage::cancel);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(mLogView);
  }

  ~ClonePage() override { cancel(); }

  bool isComplete() const override {
    return mSucceeded;
  }

  void reportFailure(const QString &action, const QString &path, const QString &detail) {
    mLogRoot->setProperty("repositoryPath", path);
    error(mLogRoot->addEntry(path, action), action, path, detail);
  }

  void initializePage() override {
    mSucceeded = false;
    QString url = field("url").toString().trimmed();
    QString name = field("name").toString().trimmed();
    QString path = QDir(field("path").toString().trimmed()).filePath(name);
    mLogRoot->setProperty("repositoryPath", path);
    bool bare = field("bare").toBool();
    int depth = field("shallow").toBool() ? field("depth").toInt() : 0;
    LogEntry *entry = mLogRoot->addEntry(url, tr("Clone"));

    mWatcher = new QFutureWatcher<git::Result>(this);
    connect(mWatcher, &QFutureWatcher<git::Result>::finished, mWatcher,
            [this, path, entry] {
              entry->setBusy(false);

              git::Result result = mWatcher->result();
              if (mCallbacks->isCanceled()) {
                entry->addEntry(LogEntry::Entry, tr("Clone canceled."));
              } else if (!result) {
                error(entry, tr("clone"), path, result.errorString());
              } else {
                mCallbacks->storeDeferredCredentials();
                mSucceeded = true;
                emit completeChanged();
              }

              mWatcher->deleteLater();

              mWatcher = nullptr;
              mCallbacks = nullptr;
            });

    mCallbacks = new RemoteCallbacks(RemoteCallbacks::Receive, entry, url,
                                     "origin", mWatcher);

    entry->setBusy(true);
    mWatcher->setFuture(
        QtConcurrent::run(&git::Remote::clone, mCallbacks, url, path, bare, depth));
  }

  void cleanupPage() override { cancel(); }

private:
  void cancel() {
    // Signal the asynchronous transfer to cancel itself.
    // Wait for it to finish before leaving this page.
    if (mWatcher && mWatcher->isRunning()) {
      mCallbacks->setCanceled(true);
      mWatcher->waitForFinished();
    }
  }

  void error(LogEntry *entry, const QString &action, const QString &name,
             const QString &detail) {
    QString text = tr("Failed to %1 into '%2' - %3");
    entry->addEntry(LogEntry::Error, text.arg(action, name, detail));
  }

  LogEntry *mLogRoot;
  LogView *mLogView;

  RemoteCallbacks *mCallbacks = nullptr;
  QFutureWatcher<git::Result> *mWatcher = nullptr;
  bool mSucceeded = false;
};

} // namespace

CloneDialog::CloneDialog(Kind kind, QWidget *parent, Repository *repo)
    : QWizard(parent), mKind(kind) {
  bool init = (kind == Init);
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(init ? tr("Initialize Repository") : tr("Clone Repository"));
  setOptions(QWizard::NoBackButtonOnStartPage | QWizard::CancelButtonOnLeft);
  setWizardStyle(QWizard::ModernStyle);

  addPage(new RemotePage(repo, this));
  int location = addPage(new LocationPage(init, this));
  int clone = addPage(new ClonePage(this));

  connect(page(clone), &ClonePage::completeChanged, [this, clone] {
    if (page(clone)->isComplete())
      accept();
  });

  if (init)
    setStartId(location);
}

void CloneDialog::accept() {
  if (mKind == Clone) {
    auto progress = qobject_cast<ClonePage *>(currentPage());
    if (!progress || !progress->isComplete()) return;
  }
  QString path = this->path();
  bool bare = field("bare").toBool();
  if (git::Repository::open(path).isValid() ||
      (mKind == Init && git::Repository::init(path, bare).isValid())) {
    QSettings().setValue(kPathKey, field("path"));
    QDialog::accept();
    return;
  }

  if (auto progress = findChild<ClonePage *>())
    progress->reportFailure(mKind == Init ? tr("initialize repository") : tr("open cloned repository"),
        path, git::Repository::lastError(tr("The repository could not be opened.")));
}

QString CloneDialog::path() const {
  return QDir(field("path").toString()).filePath(field("name").toString());
}

QString CloneDialog::message() const {
  QString url = field("url").toString();
  return url.isEmpty()
             ? tr("Initialized empty repository into '%1'").arg(path())
             : tr("Cloned repository from '%1' into '%2'").arg(url, path());
}

QString CloneDialog::messageTitle() const {
  QString url = field("url").toString();
  return url.isEmpty() ? tr("Initialize") : tr("Clone");
}

#include "CloneDialog.moc"
