//
//          Copyright (c) 2020
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Martin Marmsoler
//

#include "ContextMenuButton.h"
#include "DoubleTreeWidget.h"
#include "ConflictSolverDialog.h"
#include "BlameEditor.h"
#include "DiffTreeModel.h"
#include "FileContextMenu.h"
#include "MainWindow.h"
#include "MenuBar.h"
#include "git/WorkingTreeFiles.h"
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QSignalBlocker>
#include "StatePushButton.h"
#include "TreeProxy.h"
#include "TreeView.h"
#include "SideBySideDiff.h"
#include "DiffWindow.h"
#include "Debug.h"
#include "conf/Settings.h"
#include "DiffView/DiffView.h"
#include "git/Index.h"
#include "git/Config.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QLineEdit>
#include <QToolButton>
#include <QHeaderView>
#include <QScrollBar>
#include <QToolTip>
#include "Icons.h"
#include <QActionGroup>
#include <QToolBar>
#include <QWidgetAction>
#include <QFileInfo>
#include <QFile>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextCursor>
#include <QKeyEvent>
#include <QFrame>
#include <QFontDatabase>
#include <QDateTime>
#include <functional>
#include <git2/blob.h>
#include <git2/oid.h>
#include <git2/repository.h>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#endif
#include <qnamespace.h>
#include <qtreeview.h>

namespace {

class DiffTitleLabel : public QLabel {
public:
  using QLabel::QLabel;
  QSize sizeHint() const override {
    auto hint = QLabel::sizeHint();
    hint.setWidth(qBound(80, hint.width() + 12, 480));
    return hint;
  }
  QSize minimumSizeHint() const override { return {80, QLabel::sizeHint().height()}; }
protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
  }
};

const QString kSplitterKey = QString("diffsplitter");
// Resolve these after the application has installed its language catalog.
QString expandAllText() { return QObject::tr("Expand all"); }
QString collapseAllText() { return QObject::tr("Collapse all"); }
QString stagedFilesText() { return QObject::tr("Staged Files"); }
QString unstagedFilesText() { return QObject::tr("Unstaged Files"); }
QString committedFilesText() { return QObject::tr("Committed Files"); }
QString allFilesText() { return QObject::tr("Workdir Files"); }

QByteArray patchSignature(const git::Patch &patch) {
  QByteArray result;
  for (int h = 0; h < patch.count(); ++h)
    for (int l = 0; l < patch.lineCount(h); ++l) {
      const auto content = patch.lineContent(h, l);
      result += patch.lineOrigin(h, l);
      result += QByteArray::number(patch.lineNumber(h, l, git::Diff::OldFile)) + ':';
      result += QByteArray::number(patch.lineNumber(h, l)) + ':';
      result += QByteArray::number(content.size()) + ':' + content;
    }
  return result;
}

struct BlockPreparation {
  git::IndexEditorResult state;
  QByteArray signature;
};

QString fileStamp(const QString &path) {
#ifdef Q_OS_LINUX
  struct stat info;
  if (::stat(QFile::encodeName(path).constData(), &info) != 0) return QStringLiteral("missing");
  return QStringLiteral("%1:%2:%3:%4:%5:%6:%7")
      .arg(info.st_dev).arg(info.st_ino).arg(info.st_size)
      .arg(info.st_mtim.tv_sec).arg(info.st_mtim.tv_nsec)
      .arg(info.st_ctim.tv_sec).arg(info.st_ctim.tv_nsec);
#else
  const QFileInfo info(path);
  return QString::number(info.exists()) + ':' + QString::number(info.size()) + ':' +
      QString::number(info.lastModified().toMSecsSinceEpoch()) + ':' +
      QString::number(info.metadataChangeTime().toMSecsSinceEpoch());
#endif
}

struct ForcedComparison {
  git::Patch patch;
  QString unified, error;
};

} // namespace

QAction *DoubleTreeWidget::setupAppearanceAction(const char *name,
                                                 Setting::Id id,
                                                 bool defaultValue) {
  QAction *action = new QAction(tr(name));
  action->setCheckable(true);
  action->setChecked(Settings::instance()->value(id, defaultValue).toBool());
  connect(action, &QAction::triggered, this, [this, id](bool checked) {
    Settings::instance()->setValue(id, checked);
    mSelectedFile.filename =
        ""; // When switching view, it is not possible to restore
    RepoView::parentView(this)->refresh();
  });
  return action;
}

DoubleTreeWidget::DoubleTreeWidget(const git::Repository &repo, QWidget *parent)
    : ContentWidget(parent) {
  // first column
  auto settings = Settings::instance();
  for (auto id : {Setting::Id::ShowChangedFilesAsList, Setting::Id::ShowChangedFilesInSingleView}) {
    if (!settings->value(id).isValid()) settings->setValue(id, true);
  }
  auto tools = new QToolBar(this);
  tools->setObjectName("DiffToolBar");
  tools->setMovable(false);
  tools->setFloatable(false);
  tools->setIconSize(QSize(16, 16));
  tools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  tools->setContentsMargins(0, 0, 0, 0);
  tools->setStyleSheet("QToolBar { border: none; spacing: 2px; } "
      "QToolButton { padding: 2px 12px 2px 4px; min-height: 20px; } "
      "QToolButton::menu-indicator { subcontrol-position: right center; right: 2px; }");
  mDiffTitle = new DiffTitleLabel(tr("Changes"), tools);
  mDiffTitle->setObjectName("DiffTitle");
  mDiffTitle->setTextFormat(Qt::PlainText);
  mDiffTitle->setMinimumWidth(80);
  mDiffTitle->setMaximumWidth(480);
  mDiffTitle->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  tools->addWidget(mDiffTitle);

  mComparisonMode = tools->addAction(tr("Auto comparison"));
  auto comparisons = new QMenu(tools);
  mComparisonMode->setMenu(comparisons);
  auto comparisonGroup = new QActionGroup(this);
  const QStringList comparisonNames{tr("Auto comparison"), tr("Index → Working Tree"),
                                    tr("HEAD → Index"), tr("HEAD → Working Tree")};
  for (int i = 0; i < comparisonNames.size(); ++i) {
    auto action = comparisons->addAction(comparisonNames[i]);
    action->setObjectName("comparison." + QString::number(i));
    action->setCheckable(true);
    action->setData(i);
    comparisonGroup->addAction(action);
    action->setChecked(i == 0);
  }
  connect(comparisonGroup, &QActionGroup::triggered, this, [this](QAction *action) {
    mComparison = action->data().toInt();
    mComparisonMode->setText(action->text());
    loadEditorContent(selectedIndices());
  });
  qobject_cast<QToolButton *>(tools->widgetForAction(mComparisonMode))->setPopupMode(QToolButton::InstantPopup);
  tools->addSeparator();
  mRequestedView = qBound(0, QSettings().value("workspace/diffMode", 2).toInt(), 2);
  auto viewGroup = new QActionGroup(this);
  const QStringList modes{tr("Blame"), tr("Unified"), tr("Side by Side")};
  for (int i = 0; i < modes.size(); ++i) {
    auto action = tools->addAction(modes[i]);
    action->setObjectName("diff.mode." + QString::number(i));
    action->setCheckable(true);
    action->setData(i);
    action->setChecked(i == mRequestedView);
    viewGroup->addAction(action);
    mViewActions << action;
  }
  connect(viewGroup, &QActionGroup::triggered, this, [this](QAction *action) {
    mRequestedView = action->data().toInt();
    QSettings().setValue("workspace/diffMode", mRequestedView);
    for (auto tree : {stagedFiles, unstagedFiles})
      tree->setSelectionMode(mRequestedView == Blame ? QAbstractItemView::SingleSelection
                                                    : QAbstractItemView::ExtendedSelection);
    loadEditorContent(selectedIndices());
  });

  tools->addSeparator();
  mContextLines = QSettings().value("workspace/diffContext", 3).toInt();
  if (!QList<int>{0, 3, 10, -1}.contains(mContextLines)) mContextLines = 3;
  mDiffContext = tools->addAction(QString());
  mDiffContext->setToolTip(tr("Visible context around each change"));
  auto contexts = new QMenu(tools);
  mDiffContext->setMenu(contexts);
  auto contextGroup = new QActionGroup(this);
  const QList<QPair<QString, int>> contextNames{{tr("Changes only"), 0},
      {tr("3 lines"), 3}, {tr("10 lines"), 10}, {tr("Whole file"), -1}};
  for (const auto &item : contextNames) {
    auto action = contexts->addAction(item.first);
    action->setObjectName("diff.context." + QString::number(item.second));
    action->setCheckable(true);
    action->setData(item.second);
    contextGroup->addAction(action);
    action->setChecked(item.second == mContextLines);
    if (action->isChecked()) mDiffContext->setText(action->text());
  }
  qobject_cast<QToolButton *>(tools->widgetForAction(mDiffContext))->setPopupMode(QToolButton::InstantPopup);
  mIgnoreWhitespace = tools->addAction(tr("Ignore WS"));
  mIgnoreWhitespace->setObjectName("IgnoreWhitespace");
  mIgnoreWhitespace->setCheckable(true);
  mIgnoreWhitespace->setToolTip(tr("Ignore whitespace in the comparison; staging preserves the original content."));
  mIgnoreWhitespace->setChecked(QSettings().value("workspace/ignoreWhitespace", false).toBool());
  auto previous = tools->addAction(Icons::get("arrow-up"), QString());
  previous->setToolTip(tr("Previous change (Shift+F6)"));
  connect(previous, &QAction::triggered, this, [this] { navigateChange(true); });
  auto next = tools->addAction(Icons::get("arrow-down"), QString());
  next->setToolTip(tr("Next change (F6)"));
  connect(next, &QAction::triggered, this, [this] { navigateChange(); });

  mDiffSearch = new QLineEdit(this);
  mDiffSearch->setObjectName("DiffSearch");
  mDiffSearch->setPlaceholderText(tr("Find in diff"));
  mDiffSearch->setClearButtonEnabled(true);
  connect(mDiffSearch, &QLineEdit::textChanged, this, [this](const QString &text) {
    FindWidget::setText(text);
    if (auto menu = MenuBar::instance(this)) menu->updateFind();
  });
  auto search = tools->addAction(Icons::get("search"), QString());
  search->setToolTip(tr("Find in diff"));
  connect(search, &QAction::triggered, this, &DoubleTreeWidget::find);
  mDiffSearch->installEventFilter(this);

  auto contextMenu = new QMenu(this);
  auto appearance = tools->addAction(Icons::get("settings"), QString());
  appearance->setMenu(contextMenu);
  appearance->setToolTip(tr("View options"));
  qobject_cast<QToolButton *>(tools->widgetForAction(appearance))->setPopupMode(QToolButton::InstantPopup);
  contextMenu->addAction(setupAppearanceAction("Single View", Setting::Id::ShowChangedFilesInSingleView));
  contextMenu->addAction(setupAppearanceAction("List View", Setting::Id::ShowChangedFilesAsList));
  contextMenu->addAction(setupAppearanceAction("Multi Column", Setting::Id::ShowChangedFilesMultiColumn, true));
  contextMenu->addSeparator();
  mHighlightWords = contextMenu->addAction(tr("Highlight words"));
  mHighlightWords->setObjectName("HighlightWords");
  mHighlightWords->setCheckable(true);
  mHighlightWords->setChecked(QSettings().value("workspace/highlightWords", true).toBool());
  contextMenu->addSeparator();
  contextMenu->addActions(createFileFilterActions(contextMenu));
  mDiffNotice = tools->addAction(QString());
  mDiffNotice->setObjectName("DiffNotice");
  mDiffNotice->setEnabled(false);
  mDiffNotice->setVisible(false);
  mForceCompare = tools->addAction(tr("Force Compare"));
  mForceCompare->setObjectName("ForceCompare");
  mForceCompare->setVisible(false);

  auto updateDisplay = [this] {
    QSettings settings;
    settings.setValue("workspace/diffContext", mContextLines);
    settings.setValue("workspace/ignoreWhitespace", mIgnoreWhitespace->isChecked());
    settings.setValue("workspace/highlightWords", mHighlightWords->isChecked());
    loadEditorContent(selectedIndices());
  };
  connect(contextGroup, &QActionGroup::triggered, this, [this, updateDisplay](QAction *action) {
    mContextLines = action->data().toInt();
    mDiffContext->setText(action->text());
    updateDisplay();
  });
  connect(mIgnoreWhitespace, &QAction::toggled, this, updateDisplay);
  connect(mHighlightWords, &QAction::toggled, this, updateDisplay);

  mFileView = new QStackedWidget(this);
  mEditor = new BlameEditor(repo, this);
  mDiffView = new DiffView(repo, this);
  mFileView->addWidget(mEditor);
  mFileView->addWidget(mDiffView);
  mSideBySide = new SideBySideDiff(this);
  mSideBySide->setTitleVisible(false);
  connect(mSideBySide, &SideBySideDiff::transferBlockRequested,
          this, &DoubleTreeWidget::transferBlock);
  connect(mSideBySide, &SideBySideDiff::revertBlockRequested, this, [this](int block) {
    const auto patch = mWorkdirPatch;
    const auto snapshot = mWorkdirSnapshot;
    if (!patch.isValid()) return;
    auto dialog = new QMessageBox(QMessageBox::Warning, tr("Discard change block?"),
        tr("Restore this block in '%1' from the index? Other working-tree changes and staging will be kept.")
            .arg(patch.name()), QMessageBox::Cancel, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto discard = dialog->addButton(tr("Discard block"), QMessageBox::DestructiveRole);
    discard->setObjectName("ConfirmRevertDiffBlock");
    connect(discard, &QPushButton::clicked, this, [this, patch, snapshot, block] {
      auto view = RepoView::parentView(this);
      QString error;
      if (!patch.revertWorkdirBlock(view->repo(), snapshot, block, &error)) {
        auto failure = new QMessageBox(QMessageBox::Warning, tr("Unable to discard block"),
                                      error, QMessageBox::Ok, this);
        failure->setAttribute(Qt::WA_DeleteOnClose);
        failure->open();
        return;
      }
      view->refresh();
    });
    dialog->open();
  });
  mFileView->addWidget(mSideBySide);
  mLimitedUnified = new QPlainTextEdit(mFileView);
  mLimitedUnified->setObjectName("LimitedUnifiedComparison");
  mLimitedUnified->setReadOnly(true);
  mLimitedUnified->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  mFileView->addWidget(mLimitedUnified);
  connect(mDiffView, &DiffView::forceCompareRequested, this,
      [this](const QString &path, bool staged) {
    // Leave FileWidget's click handler before changing its owning selection.
    QTimer::singleShot(0, this, [this, path, staged] {
      auto tree = staged ? stagedFiles : unstagedFiles;
      const auto matches = tree->model()->match(tree->model()->index(0, 0),
          Qt::EditRole, path, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (matches.isEmpty()) return;
      stagedFiles->deselectAll();
      unstagedFiles->deselectAll();
      tree->selectionModel()->setCurrentIndex(matches.first(),
          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      loadEditorContent(selectedIndices());
      if (mForceCompare->isVisible()) mForceCompare->trigger();
    });
  });
  mFileView->setCurrentIndex(mRequestedView);
  mFileView->show();
  auto fileViewLayout = new QVBoxLayout;
  fileViewLayout->setContentsMargins(4, 2, 4, 0);
  fileViewLayout->setSpacing(0);
  fileViewLayout->addWidget(tools);
  fileViewLayout->addWidget(mFileView, 1);
  QWidget *fileView = new QWidget(this);
  mFilePanel = fileView;
  fileView->setObjectName("ChangesPanel");
  fileView->setLayout(fileViewLayout);
  // ChangesPanel is reparented into the visible workspace. The content host
  // itself can be hidden, so it must not own the popup's focus ancestry.
  mFindPopup = new QFrame(fileView, Qt::Popup);
  mFindPopup->setObjectName("DiffSearchPopup");
  mFindPopup->setFrameShape(QFrame::StyledPanel);
  mFindPopup->setMinimumWidth(260);
  auto searchLayout = new QHBoxLayout(mFindPopup);
  searchLayout->setContentsMargins(6, 6, 6, 6);
  searchLayout->addWidget(mDiffSearch);
  mFindPopup->setFocusProxy(mDiffSearch);
  mFindPopup->installEventFilter(this);

  auto *repoView = qobject_cast<RepoView *>(parent->parent());

  // second column
  auto fileFilter = new QLineEdit(this);
  fileFilter->setObjectName("FileFilter");
  fileFilter->setPlaceholderText(tr("Filter files by name or path"));
  fileFilter->setToolTip(fileFilter->placeholderText());
  fileFilter->setMinimumWidth(80);
  fileFilter->setMaximumWidth(260);
  fileFilter->setClearButtonEnabled(true);
  mInventoryNotice = new QLabel(this);
  mInventoryNotice->setObjectName("FileInventoryNotice");
  mInventoryNotice->setWordWrap(true);
  mInventoryNotice->hide();
  // staged files
  QVBoxLayout *vBoxLayout = new QVBoxLayout();
  stagedFiles = new TreeView(this, "Staged");
  stagedFiles->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
  stagedFiles->setSelectionMode(QAbstractItemView::ExtendedSelection);
  stagedFiles->setSelectionBehavior(QAbstractItemView::SelectRows);
  stagedFiles->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(stagedFiles, &QWidget::customContextMenuRequested,
          [this, repoView](const QPoint &pos) {
            showFileContextMenu(pos, repoView, stagedFiles, true);
          });

  mDiffTreeModel = new DiffTreeModel(repo, this);
  mDiffView->setModel(mDiffTreeModel);
  Q_ASSERT(repoView);
  connect(mDiffTreeModel, &DiffTreeModel::updateSubmodules,
          [repoView](const QList<git::Submodule> &submodules, bool recursive,
                     bool init, bool force_checkout) {
            repoView->updateSubmodules(submodules, recursive, init,
                                       force_checkout);
          });

  stagedFiles->setModel(new TreeProxy(true, mDiffTreeModel, this));
  static_cast<TreeProxy *>(stagedFiles->model())->setRecursiveFilteringEnabled(true);
  static_cast<TreeProxy *>(stagedFiles->model())->setFilterCaseSensitivity(Qt::CaseInsensitive);
  static_cast<TreeProxy *>(stagedFiles->model())->setFilterRole(Qt::EditRole);
  if (stagedFiles->model()->columnCount() == 3) stagedFiles->header()->moveSection(2, 1);

  QHBoxLayout *hBoxLayout = new QHBoxLayout();
  QLabel *label = new QLabel(stagedFilesText());
  hBoxLayout->addWidget(label);
  hBoxLayout->addStretch();
  collapseButtonStagedFiles =
      new StatePushButton(collapseAllText(), expandAllText(), this);
  hBoxLayout->addWidget(collapseButtonStagedFiles);

  vBoxLayout->addLayout(hBoxLayout);
  vBoxLayout->addWidget(stagedFiles);
  mStagedWidget = new QWidget();
  mStagedWidget->setLayout(vBoxLayout);

  // unstaged files
  vBoxLayout = new QVBoxLayout();
  unstagedFiles = new TreeView(this, "Unstaged");
  unstagedFiles->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
  unstagedFiles->setSelectionMode(QAbstractItemView::ExtendedSelection);
  unstagedFiles->setSelectionBehavior(QAbstractItemView::SelectRows);
  unstagedFiles->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(unstagedFiles, &QWidget::customContextMenuRequested,
          [this, repoView](const QPoint &pos) {
            showFileContextMenu(pos, repoView, unstagedFiles, false);
          });

  unstagedFiles->setModel(new TreeProxy(false, mDiffTreeModel, this));
  static_cast<TreeProxy *>(unstagedFiles->model())->setRecursiveFilteringEnabled(true);
  static_cast<TreeProxy *>(unstagedFiles->model())->setFilterCaseSensitivity(Qt::CaseInsensitive);
  static_cast<TreeProxy *>(unstagedFiles->model())->setFilterRole(Qt::EditRole);
  if (unstagedFiles->model()->columnCount() == 3) unstagedFiles->header()->moveSection(2, 1);
  connect(fileFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
    const bool nameFilterChanged = text.isEmpty() !=
        static_cast<TreeProxy *>(unstagedFiles->model())->filterRegularExpression().pattern().isEmpty();
    for (auto tree : {stagedFiles, unstagedFiles}) {
      auto proxy = static_cast<TreeProxy *>(tree->model());
      proxy->setFilterFixedString(text);
      if (!text.isEmpty()) tree->expandAll();
    }
    // Scan the supplemental inventory only when entering/leaving name search,
    // not on every keystroke. In-flight results use the latest proxy pattern.
    if (nameFilterChanged) refreshFileFilters();
  });

  hBoxLayout = new QHBoxLayout();
  mUnstagedCommitedFiles = new QLabel(unstagedFilesText());
  mUnstagedCommitedFiles->setObjectName("FileListTitle");
  hBoxLayout->addWidget(mUnstagedCommitedFiles);
  hBoxLayout->addStretch();
  hBoxLayout->addWidget(fileFilter, 1);
  auto filterTools = new QToolBar(this);
  filterTools->setObjectName("FileFilterTools");
  filterTools->setMovable(false);
  filterTools->setContextMenuPolicy(Qt::PreventContextMenu);
  filterTools->setIconSize(QSize(18, 18));
  filterTools->setToolButtonStyle(Qt::ToolButtonIconOnly);
  filterTools->setMinimumWidth(0);
  filterTools->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  filterTools->setStyleSheet("QToolBar { border: 0; padding: 0; spacing: 1px; }");
  filterTools->addActions(createFileFilterActions(this, false));
  hBoxLayout->addWidget(filterTools);
  collapseButtonUnstagedFiles =
      new StatePushButton(collapseAllText(), expandAllText(), this);
  hBoxLayout->addWidget(collapseButtonUnstagedFiles);

  vBoxLayout->addLayout(hBoxLayout);
  vBoxLayout->addWidget(unstagedFiles);
  QWidget *unstagedWidget = new QWidget();
  unstagedWidget->setLayout(vBoxLayout);

  // splitter between the staged and unstaged section
  QSplitter *treeViewSplitter = new QSplitter(Qt::Vertical, this);
  treeViewSplitter->setHandleWidth(10);
  treeViewSplitter->addWidget(mStagedWidget);
  treeViewSplitter->addWidget(unstagedWidget);
  treeViewSplitter->setStretchFactor(0, 0);
  treeViewSplitter->setStretchFactor(1, 1);

  // splitter between editor/diffview and TreeViews
  QSplitter *splitter = new QSplitter(Qt::Horizontal, this);
  splitter->setHandleWidth(0);
  splitter->addWidget(fileView);
  splitter->addWidget(treeViewSplitter);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 1);
  // prevent that diffview will be collapsed
  // The problem is that the diffview is between two splitters
  // and if the diffview is collapsed only the splitter of the
  // commitlist is visible and is is not possible to get the
  // diffview visible again.
  splitter->setCollapsible(0, false);
  connect(splitter, &QSplitter::splitterMoved, this, [splitter] {
    QSettings().setValue(kSplitterKey, splitter->saveState());
  });

  // Restore splitter state.
  splitter->restoreState(QSettings().value(kSplitterKey).toByteArray());

  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(mInventoryNotice);
  layout->addWidget(splitter);

  setLayout(layout);

  connect(mDiffTreeModel, &DiffTreeModel::checkStateChanged, this,
          &DoubleTreeWidget::treeModelStateChanged);

  connect(stagedFiles, &TreeView::filesSelected, this,
          &DoubleTreeWidget::filesSelected);
  connect(stagedFiles, &TreeView::collapseCountChanged, this,
          &DoubleTreeWidget::collapseCountChanged);

  connect(unstagedFiles, &TreeView::filesSelected, this,
          &DoubleTreeWidget::filesSelected);
  connect(unstagedFiles, &TreeView::collapseCountChanged, this,
          &DoubleTreeWidget::collapseCountChanged);

  for (auto tree : {stagedFiles, unstagedFiles}) {
    connect(tree, &QTreeView::doubleClicked, this, [this, tree, repo](const QModelIndex &index) {
      // While the replacement diff loads, the visible rows deliberately keep
      // their previous inventory. Do not open an editor against that stale
      // scope (especially Working Tree rows after selecting a history commit).
      if (mLoadingDiff) return;
      auto proxy = static_cast<TreeProxy *>(tree->model());
      auto source = proxy->mapToSource(index.siblingAtColumn(0));
      auto node = static_cast<Node *>(source.internalPointer());
      if (!node || node->hasChildren() || node->patchIndex() < 0 || !mDiff.isValid()) return;
      auto patch = mDiff.patch(node->patchIndex());
      auto owner = RepoView::parentView(this);
      if (mDiff.isStatusDiff() && patch.isConflicted()) {
        auto dialog = new ConflictSolverDialog(repo, node->path(true), window());
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog, &ConflictSolverDialog::resolved, this, [this] {
          if (auto view = RepoView::parentView(this)) view->refresh();
        });
        connect(dialog, &ConflictSolverDialog::workingSaved, this, [this] {
          if (auto view = RepoView::parentView(this)) view->refresh();
        });
        dialog->open();
        return;
      }
      const auto path = source.data(Qt::EditRole).toString();
      const bool staged = tree == stagedFiles;
      const bool status = mDiff.isStatusDiff();
      auto baselinePath = patch.name(git::Diff::OldFile);
      if (status) {
        auto paths = mDiff.paths(node->patchIndex());
        const auto head = repo.head().isValid() ? repo.head().target() : git::Commit();
        // Working bytes can diverge far enough that the combined status no
        // longer pairs a staged rename. Resolve HEAD's source from the actual
        // HEAD-to-Index comparison before narrowing the working comparison.
        const auto stagedComparison = repo.diffTreeToIndex(
            head.isValid() ? head.tree() : git::Tree(), git::Index(), false);
        const int stagedIndex = stagedComparison.isValid() ? stagedComparison.indexOf(path) : -1;
        if (stagedIndex >= 0 && stagedComparison.status(stagedIndex) == GIT_DELTA_RENAMED) {
          baselinePath = stagedComparison.name(stagedIndex, git::Diff::OldFile);
          paths.append(stagedComparison.paths(stagedIndex));
          paths.removeDuplicates();
        }
        const auto comparison = staged
            ? stagedComparison
            : repo.diffIndexToWorkdir(git::Index(), nullptr, false, paths);
        const int selected = comparison.isValid() ? comparison.indexOf(path) : -1;
        if (selected >= 0) patch = comparison.patch(selected);
      }
      const QString revisions = status ? QString() : mDiff.id(node->patchIndex(), git::Diff::OldFile).toString() + ':' + mDiff.id(node->patchIndex(), git::Diff::NewFile).toString();
      const QString key = QString::number(status) + ':' + QString::number(staged) + ':' + path + ':' + revisions;
      for (auto existing : owner->findChildren<DiffWindow *>()) {
        if (existing->property("comparisonKey").toString() != key) continue;
        existing->showMaximized(); existing->raise(); existing->activateWindow(); return;
      }
      auto dialog = new DiffWindow(repo, path, baselinePath, patch, status, staged, owner);
      dialog->setProperty("comparisonKey", key);
      owner->trackDiffWindow(dialog);
      connect(dialog, &DiffWindow::fileSaved, owner, [owner] { owner->refresh(); });
      dialog->showMaximized();
    });
  }

  connect(collapseButtonStagedFiles, &StatePushButton::clicked, this,
          &DoubleTreeWidget::toggleCollapseStagedFiles);
  connect(collapseButtonUnstagedFiles, &StatePushButton::clicked, this,
          &DoubleTreeWidget::toggleCollapseUnstagedFiles);

  connect(repo.notifier(), &git::RepositoryNotifier::indexChanged, this,
          [this](const QStringList &paths) {
    if (mLoadingDiff) return;
    storeSelection();
    mIgnoreSelectionChange = true;
    mDiffTreeModel->refresh(paths);
    mIgnoreSelectionChange = false;
    loadSelection(false);
    // Index notifications can originate inside a checkbox/hunk callback.
    // Leave that widget's stack before replacing its editor children.
    QTimer::singleShot(0, this, [this] {
      if (!mLoadingDiff) loadEditorContent(selectedIndices());
    });
  });

  RepoView *view = RepoView::parentView(this);
  connect(mEditor, &BlameEditor::linkActivated, view, &RepoView::visitLink);
  connect(view, &RepoView::workspaceLayoutChanged, this,
          [this] { loadEditorContent(selectedIndices()); });
}

DoubleTreeWidget::~DoubleTreeWidget() {
  // The comparison toolbar is reparented into the workspace and may already
  // have been destroyed. Cancel workers without touching its actions here.
  ++mCompareGeneration;
  if (mCompareCancelled) mCompareCancelled->store(true);
  disconnect(mForceConnection);
  ++mBlockGeneration;
  for (auto child : findChildren<QObject *>())
    disconnect(child, nullptr, this, nullptr);
}

QModelIndex DoubleTreeWidget::selectedIndex() const {
  TreeProxy *proxy = static_cast<TreeProxy *>(stagedFiles->model());
  QModelIndexList indexes = stagedFiles->selectionModel()->selectedIndexes();
  if (!indexes.isEmpty()) {
    return proxy->mapToSource(indexes.first());
  }

  indexes = unstagedFiles->selectionModel()->selectedIndexes();
  proxy = static_cast<TreeProxy *>(unstagedFiles->model());
  if (!indexes.isEmpty()) {
    return proxy->mapToSource(indexes.first());
  }
  return QModelIndex();
}

static void addNodeToMenu(const git::Index &index, QStringList &files,
                          const Node *node, bool staged, bool statusDiff) {
  if (!node) return;
  if (node->patchIndex() == -2) {
    if (!staged) files.append(node->path(true));
    return;
  }

  if (node->hasChildren()) {
    for (auto child : node->children()) {
      addNodeToMenu(index, files, child, staged, statusDiff);
    }

  } else {
    auto path = node->path(true);

    auto stageState = index.isStaged(path);

    if ((staged && stageState != git::Index::Unstaged) ||
        (!staged && stageState != git::Index::Staged) || !statusDiff) {
      files.append(path);
    }
  }
}

void DoubleTreeWidget::showFileContextMenu(const QPoint &pos, RepoView *view,
                                           QTreeView *tree, bool staged) {
  auto menu = createFileContextMenu(view, tree, staged);
  if (!menu) return;
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->popup(tree->mapToGlobal(pos));
}

QMenu *DoubleTreeWidget::createFileContextMenu(RepoView *view, QTreeView *tree, bool staged) {
  if (auto files = view->findChild<DoubleTreeWidget *>(); files && files->isLoadingDiff()) {
    auto menu = new QMenu(tree);
    menu->addAction(tr("Refreshing file status. File actions will be available shortly."))->setEnabled(false);
    return menu;
  }
  QStringList files;
  QModelIndexList indexes = tree->selectionModel()->selectedIndexes();
  const auto diff = view->diff();
  const bool statusDiff = tree->objectName() == "CommitFiles" || view->commits().isEmpty();
  for (const QModelIndex &index : indexes) {
    auto node = index.data(Qt::UserRole).value<Node *>();

    addNodeToMenu(view->repo().index(), files, node, staged, statusDiff);
    if (tree->objectName() == "CommitFiles")
      addNodeToMenu(view->repo().index(), files, node, !staged, statusDiff);
  }

  files.removeDuplicates();
  if (files.isEmpty()) return nullptr;

  auto menu = new FileContextMenu(view, files, git::Index(), tree, tree->objectName() == "CommitFiles");
  menu->setProperty("selectedFiles", files);
  return menu;
}

QStringList DoubleTreeWidget::selectedFiles() const {
  QStringList files;
  auto view = RepoView::parentView(this);
  const auto index = view->repo().index();
  const bool status = isWorkingTreeComparison();
  for (auto tree : {stagedFiles, unstagedFiles}) {
    for (const auto &selected : tree->selectionModel()->selectedRows()) {
      const auto node = selected.data(Qt::UserRole).value<Node *>();
      addNodeToMenu(index, files, node, tree == stagedFiles, status);
    }
  }
  files.removeDuplicates();
  return files;
}

QList<QModelIndex> DoubleTreeWidget::selectedIndices() const {
  QList<QModelIndex> list;

  TreeProxy *proxy = static_cast<TreeProxy *>(stagedFiles->model());
  QModelIndexList indexes = stagedFiles->selectionModel()->selectedIndexes();
  for (auto index : indexes)
    if (index.column() == 0) list.append(proxy->mapToSource(index));

  proxy = static_cast<TreeProxy *>(unstagedFiles->model());
  indexes = unstagedFiles->selectionModel()->selectedIndexes();
  for (auto index : indexes)
    if (index.column() == 0) list.append(proxy->mapToSource(index));

  return list;
}

QString DoubleTreeWidget::selectedFile() const {
  QModelIndexList indexes = stagedFiles->selectionModel()->selectedIndexes();
  if (!indexes.isEmpty()) {
    return indexes.first().data(Qt::EditRole).toString();
  }

  indexes = unstagedFiles->selectionModel()->selectedIndexes();
  if (!indexes.isEmpty()) {
    return indexes.first().data(Qt::EditRole).toString();
  }
  return "";
}

void DoubleTreeWidget::setLoading() {
  if (!mLoadingDiff) storeSelection();
  mLoadingDiff = true;
  mDiffTreeModel->setWritesEnabled(false);
  cancelForcedComparison();
  resetBlockTransfer();
  ++mInventoryGeneration;
  mWorkdirPatch = git::Patch();
  mSideBySide->setRevertEnabled(false);
  // Keep the read-only source surface until its replacement arrives. Clearing
  // it here loses cursor/fold/source anchors on every background status refresh.
  // All write controls and their snapshots were invalidated above.
  // Keep the last file inventory too: clearing it on every watcher refresh
  // makes staging membership disappear and loses the multi-selection/viewport.
  mEditor->clear();
  mDiffView->setDiff(git::Diff());

  stagedFiles->setLoading(true);
  unstagedFiles->setLoading(true);
  mDiffView->setLoading(true);
}

/*!
 * \brief DoubleTreeWidget::setDiff
 * \param diff
 * \param file
 * \param pathspec
 */
void DoubleTreeWidget::setDiff(const git::Diff &diff, const QString &file,
                               const QString &pathspec) {
  Q_UNUSED(file)
  Q_UNUSED(pathspec)

  // Diff is being set, so lets not indicate we're loading anything
  stagedFiles->setLoading(false);
  unstagedFiles->setLoading(false);
  mDiffView->setLoading(false);

  mSetDiffCounter++;

  DebugRefresh("time: " << QDateTime::currentDateTime()
                        << "Counter: " << mSetDiffCounter);

  mDiff = diff;
  mComparisonMode->setVisible(diff.isValid() && diff.isStatusDiff());

  // Remember selection.
  storeSelection();
  mLoadingDiff = false;
  mDiffTreeModel->setWritesEnabled(true);

  // Reset model.
  // because of this, the content in the view is shown.
  TreeProxy *proxy = static_cast<TreeProxy *>(unstagedFiles->model());
  DiffTreeModel *model = static_cast<DiffTreeModel *>(proxy->sourceModel());

  // Single tree & list view.
  bool singleTree =
      Settings::instance()
          ->value(Setting::Id::ShowChangedFilesInSingleView, false)
          .toBool();
  bool listView = Settings::instance()
                      ->value(Setting::Id::ShowChangedFilesAsList, false)
                      .toBool();
  const bool multiColumn =
      Settings::instance()
          ->value(Setting::Id::ShowChangedFilesMultiColumn, true)
          .toBool();

  // Widget modifications.
  model->enableListView(listView);
  mIgnoreSelectionChange = true;
  model->setMultiColumn(multiColumn);
  model->setDiff(diff, RepoView::parentView(this)->commits().isEmpty());
  mIgnoreSelectionChange = false;
  stagedFiles->setRootIsDecorated(!listView);
  unstagedFiles->setRootIsDecorated(!listView);
  // mUnstagedCommitedFiles->setVisible(!singleTree);
  collapseButtonStagedFiles->setVisible(!listView);
  collapseButtonUnstagedFiles->setVisible(!listView);

  unstagedFiles->updateView(); // Must be before expandAll/collapseAll is done,
                               // otherwise the collapse counter is wrong
  stagedFiles->updateView();

  // If statusDiff, there exist no staged/unstaged, but only
  // the commited files must be shown
  if (!diff.isValid() || diff.isStatusDiff()) {
    mUnstagedCommitedFiles->setText(singleTree ? allFilesText() : unstagedFilesText());
    if (diff.isValid() && diff.count() < fileCountExpansionThreshold)
      stagedFiles->expandAll();
    else
      stagedFiles->collapseAll();

    proxy->enableFilter(!singleTree);
    mStagedWidget->setVisible(!singleTree);
  } else {
    mUnstagedCommitedFiles->setText(committedFilesText());
    mStagedWidget->setVisible(false);
    proxy->enableFilter(false);
  }

  // do not expand if to many files exist, it takes really long
  // So do it only when there are less than 100
  if (diff.isValid() && diff.count() < fileCountExpansionThreshold)
    unstagedFiles->expandAll();
  else
    unstagedFiles->collapseAll();

  // Clear editor.
  mEditor->clear();

  mDiffView->enable(mRequestedView == Diff);
  mDiffView->setDiff(diff);

  // Restore selection.
  refreshFileFilters(false);

  DebugRefresh("finished, time: " << QDateTime::currentDateTime()
                                  << "Counter: " << mSetDiffCounter);
}

bool DoubleTreeWidget::eventFilter(QObject *watched, QEvent *event) {
  if (mDiffSearch && mFindPopup &&
      (watched == mDiffSearch.data() || watched == mFindPopup.data()) &&
      (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
    auto key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() == Qt::NoModifier &&
        (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter || key->key() == Qt::Key_Escape)) {
      event->accept();
      if (event->type() == QEvent::KeyPress) {
        mFindPopup->hide();
        if (key->key() != Qt::Key_Escape) findNext();
      }
      return true;
    }
  }
  return ContentWidget::eventFilter(watched, event);
}

void DoubleTreeWidget::find() {
  const auto active = mFileView->currentWidget();
  if ((active == mSideBySide || active == mDiffView || active == mLimitedUnified) &&
      mFindPopup && mDiffSearch) {
    mDiffSearch->setText(FindWidget::text());
    mFindPopup->adjustSize();
    mFindPopup->move(mFilePanel->mapToGlobal(QPoint(qMax(0, mFilePanel->width() - mFindPopup->width()), 28)));
    mFindPopup->show();
    mFindPopup->raise();
    // Popup activation is deferred on some window systems. Focus its input
    // after activation, rather than allowing the workspace's previous focus
    // owner to reclaim the keyboard while the menu becomes visible.
    QTimer::singleShot(0, this, [this] {
      if (!mFindPopup || !mDiffSearch || !mFindPopup->isVisible()) return;
      mFindPopup->activateWindow();
      mDiffSearch->setFocus(Qt::PopupFocusReason);
      mDiffSearch->selectAll();
    });
  } else if (active == mEditor) mEditor->find();
}

void DoubleTreeWidget::findNext() {
  findInComparison(false);
}

void DoubleTreeWidget::findPrevious() {
  findInComparison(true);
}

void DoubleTreeWidget::findInComparison(bool previous) {
  const auto active = mFileView->currentWidget();
  if (active == mEditor) {
    if (previous) mEditor->findPrevious(); else mEditor->findNext();
    return;
  }
  const auto text = FindWidget::text();
  if (text.isEmpty()) return;
  if (active == mSideBySide) {
    mSideBySide->find(text, previous);
  } else if (active == mLimitedUnified) {
    const auto flags = previous ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    if (!mLimitedUnified->find(text, flags)) {
      auto cursor = mLimitedUnified->textCursor();
      cursor.movePosition(previous ? QTextCursor::End : QTextCursor::Start);
      mLimitedUnified->setTextCursor(cursor);
      mLimitedUnified->find(text, flags);
    }
    mLimitedUnified->ensureCursorVisible();
  } else if (active == mDiffView) {
    const auto editors = mDiffView->editors();
    if (editors.isEmpty()) return;
    int current = qBound(0, mDiffView->property("searchEditor").toInt(), int(editors.size()) - 1);
    if (mDiffView->property("searchText").toString() != text) {
      current = previous ? editors.size() - 1 : 0;
      editors[current]->setSelection(previous ? editors[current]->length() : 0,
          previous ? editors[current]->length() : 0);
    }
    mDiffView->setProperty("searchText", text);
    for (int attempt = 0; attempt <= editors.size(); ++attempt) {
      auto editor = editors[current];
      const int edge = previous ? editor->selectionStart() : editor->selectionEnd();
      editor->setSelection(edge, edge);
      const int position = editor->find(text, !previous, true);
      if (position >= 0) {
        mDiffView->setProperty("searchEditor", current);
        mDiffView->ensureVisible(editor, position);
        return;
      }
      current = (current + (previous ? -1 : 1) + editors.size()) % editors.size();
      const int start = previous ? editors[current]->length() : 0;
      editors[current]->setSelection(start, start);
    }
  }
}

void DoubleTreeWidget::cancelBackgroundTasks() {
  cancelForcedComparison();
  ++mInventoryGeneration;
  resetBlockTransfer();
  mEditor->cancelBlame();
}

void DoubleTreeWidget::storeSelection() {
  int treeIndex = 0;
  for (auto tree : {stagedFiles, unstagedFiles}) {
    auto &state = mTreeStates[treeIndex++];
    state = {};
    for (const auto &row : tree->selectionModel()->selectedRows())
      state.selected << row.data(Qt::EditRole).toString();
    state.current = tree->currentIndex().data(Qt::EditRole).toString();
    const auto top = tree->indexAt(QPoint(0, 0));
    state.top = top.data(Qt::EditRole).toString();
    state.topOffset = top.isValid() ? tree->visualRect(top).top() : 0;
    state.vertical = tree->verticalScrollBar()->value();
    state.horizontal = tree->horizontalScrollBar()->value();
    std::function<void(const QModelIndex &)> rememberExpanded = [&](const QModelIndex &parent) {
      for (int row = 0; row < tree->model()->rowCount(parent); ++row) {
        const auto index = tree->model()->index(row, 0, parent);
        if (!tree->isExpanded(index)) continue;
        state.expanded << index.data(Qt::EditRole).toString();
        rememberExpanded(index);
      }
    };
    rememberExpanded({});
  }
  mHaveTreeState = stagedFiles->model()->rowCount() || unstagedFiles->model()->rowCount();
  QModelIndexList indexes = stagedFiles->selectionModel()->selectedIndexes();
  if (!indexes.isEmpty()) {
    mSelectedFile.filename = indexes.first().data(Qt::EditRole).toString();
    mSelectedFile.stagedModel = true;
    return;
  }

  indexes = unstagedFiles->selectionModel()->selectedIndexes();
  if (!indexes.isEmpty()) {
    mSelectedFile.filename = indexes.first().data(Qt::EditRole).toString();
    mSelectedFile.stagedModel = false;
    return;
  }
  mSelectedFile.filename = "";
}

void DoubleTreeWidget::loadSelection(bool updateEditor) {
  if (mHaveTreeState) {
    mIgnoreSelectionChange = true;
    bool restored = false;
    int treeIndex = 0;
    for (auto tree : {stagedFiles, unstagedFiles}) {
      const auto &state = mTreeStates[treeIndex++];
      auto proxy = static_cast<TreeProxy *>(tree->model());
      auto mapped = [&](const QString &path) {
        return path.isEmpty() ? QModelIndex() : proxy->mapFromSource(mDiffTreeModel->index(path));
      };
      tree->collapseAll();
      for (const auto &path : state.expanded) tree->setExpanded(mapped(path), true);
      tree->clearSelection();
      tree->selectionModel()->setCurrentIndex(mapped(state.current), QItemSelectionModel::NoUpdate);
      for (const auto &path : state.selected) {
        const auto row = mapped(path);
        if (!row.isValid()) continue;
        tree->selectionModel()->select(row, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        restored = true;
      }
      const auto top = mapped(state.top);
      if (top.isValid()) {
        tree->scrollTo(top, QAbstractItemView::PositionAtTop);
        if (tree->verticalScrollMode() == QAbstractItemView::ScrollPerPixel)
          tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->value() - state.topOffset);
      } else tree->verticalScrollBar()->setValue(state.vertical);
      tree->horizontalScrollBar()->setValue(state.horizontal);
    }
    // Stage/Unstage can move a selected path to the other pane. Preserve its
    // identity there instead of replacing a whole selection with the first row.
    treeIndex = 0;
    for (auto tree : {stagedFiles, unstagedFiles}) {
      const auto &state = mTreeStates[treeIndex++];
      auto own = static_cast<TreeProxy *>(tree->model());
      auto otherTree = tree == stagedFiles ? unstagedFiles : stagedFiles;
      auto other = static_cast<TreeProxy *>(otherTree->model());
      for (const auto &path : state.selected) {
        const auto source = mDiffTreeModel->index(path);
        if (own->mapFromSource(source).isValid()) continue;
        const auto row = other->mapFromSource(source);
        if (!row.isValid() || otherTree->isHidden()) continue;
        otherTree->selectionModel()->select(row, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        if (path == state.current)
          otherTree->selectionModel()->setCurrentIndex(row, QItemSelectionModel::NoUpdate);
        restored = true;
      }
    }
    mIgnoreSelectionChange = false;
    if (restored || (mTreeStates[0].selected.isEmpty() && mTreeStates[1].selected.isEmpty())) {
      if (updateEditor) loadEditorContent(selectedIndices());
      return;
    }
  }
  auto source = mDiffTreeModel->index(mSelectedFile.filename);
  TreeView *tree = mSelectedFile.stagedModel && mStagedWidget->isVisible() ? stagedFiles : unstagedFiles;
  auto proxy = static_cast<TreeProxy *>(tree->model());
  auto selected = proxy->mapFromSource(source);
  if (!selected.isValid()) {
    tree = unstagedFiles;
    selected = tree->model()->index(0, 0);
    if (!selected.isValid() && mStagedWidget->isVisible()) {
      tree = stagedFiles;
      selected = tree->model()->index(0, 0);
    }
  }
  mIgnoreSelectionChange = true;
  for (auto files : {stagedFiles, unstagedFiles}) files->clearSelection();
  tree->selectionModel()->setCurrentIndex(selected, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  mIgnoreSelectionChange = false;
  if (updateEditor) loadEditorContent(selectedIndices());
}

void DoubleTreeWidget::treeModelStateChanged(const QModelIndex &index,
                                             int checkState) {
  Q_UNUSED(index)
  Q_UNUSED(checkState)

  // clear editor and disable diffView when no item is selected
  QModelIndexList stagedSelections =
      stagedFiles->selectionModel()->selectedIndexes();
  if (stagedSelections.count())
    return;

  QModelIndexList unstagedSelections =
      unstagedFiles->selectionModel()->selectedIndexes();
  if (unstagedSelections.count())
    return;

  mDiffView->enable(false);
  mEditor->clear();
}

void DoubleTreeWidget::collapseCountChanged(int count) {
  TreeView *view = static_cast<TreeView *>(QObject::sender());

  if (view == stagedFiles)
    collapseButtonStagedFiles->setState(count == 0);
  else
    collapseButtonUnstagedFiles->setState(count == 0);
}

void DoubleTreeWidget::filesSelected(const QModelIndexList &indexes) {
  if (mIgnoreSelectionChange) return;
  // The retained inventory is selectable during refresh. Choosing a new pane
  // must replace the previous scope before caching it for the incoming model.
  if (!indexes.isEmpty()) {
    auto treeview = qobject_cast<TreeView *>(QObject::sender());
    mIgnoreSelectionChange = true;
    if (treeview == stagedFiles) {
      unstagedFiles->deselectAll();
    } else if (treeview == unstagedFiles) {
      stagedFiles->deselectAll();
    }
    mIgnoreSelectionChange = false;
  }
  if (mLoadingDiff) { storeSelection(); return; }
  if (indexes.isEmpty()) { loadEditorContent(selectedIndices()); return; }
  loadEditorContent(indexes);
}

void DoubleTreeWidget::resetBlockTransfer() {
  ++mBlockGeneration;
  mBlockCandidate = mBlockReady = false;
  mBlockSnapshot = {};
  mBlockDisabledReason.clear();
  mSideBySide->setBlockTransfer(SideBySideDiff::NoTransfer);
}

void DoubleTreeWidget::updateBlockTransferAvailability() {
  const auto mode = !mBlockCandidate ? SideBySideDiff::NoTransfer
      : mBlockAction == git::IndexEditorState::StageBlock ? SideBySideDiff::StageToIndex
                                                       : SideBySideDiff::UnstageFromIndex;
  mSideBySide->setBlockTransfer(mode, mBlockReady && !mBlockBusy,
      mBlockBusy ? tr("Updating Index; wait for this operation to finish.") : mBlockDisabledReason);
}

void DoubleTreeWidget::prepareBlockTransfer(const git::Patch &display, bool stage) {
  mBlockCandidate = true;
  mBlockAction = stage ? git::IndexEditorState::StageBlock : git::IndexEditorState::UnstageBlock;
  if (mIgnoreWhitespace->isChecked()) {
    mBlockDisabledReason = tr("Turn off Ignore WS before staging or unstaging individual blocks.");
    updateBlockTransferAvailability();
    return;
  }
  mBlockDisabledReason = tr("Checking this comparison against HEAD, Index and Working Tree…");
  updateBlockTransferAvailability();
  const auto generation = mBlockGeneration;
  const auto expected = patchSignature(display);
  const auto workdir = RepoView::parentView(this)->repo().workdir().path();
  const auto path = display.name();
  const auto action = mBlockAction;
  auto watcher = new QFutureWatcher<BlockPreparation>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, expected] {
    auto result = watcher->result();
    watcher->deleteLater();
    if (generation != mBlockGeneration) return;
    mBlockReady = result.state.ok() && result.signature == expected;
    if (mBlockReady) {
      mBlockSnapshot = result.state.snapshot;
      mBlockDisabledReason.clear();
    } else {
      mBlockDisabledReason = result.state.ok()
          ? tr("This comparison changed. Refresh before staging or unstaging a block.")
          : result.state.error;
    }
    updateBlockTransferAvailability();
  });
  watcher->setFuture(QtConcurrent::run([workdir, path, action] {
    BlockPreparation result;
    result.state = git::IndexEditorState::load(workdir, path);
    if (result.state.ok()) {
      const auto patch = git::IndexEditorState::blockPatch(result.state.snapshot, action,
                                                         &result.state.error);
      if (result.state.ok()) result.signature = patchSignature(patch);
    }
    return result;
  }));
}

void DoubleTreeWidget::transferBlock(int block) {
  if (!mBlockReady || !mBlockCandidate || mBlockBusy) return;
  const auto generation = mBlockGeneration;
  const auto snapshot = mBlockSnapshot;
  const auto action = mBlockAction;
  QPointer<RepoView> view = RepoView::parentView(this);
  mBlockBusy = true;
  updateBlockTransferAvailability();
  mSideBySide->setRevertEnabled(false);
  auto watcher = new QFutureWatcher<git::IndexEditorResult>(this);
  connect(watcher, &QFutureWatcherBase::finished, this,
      [this, watcher, generation, snapshot, action, view] {
    const auto result = watcher->result();
    watcher->deleteLater();
    mBlockBusy = false;
    if (generation == mBlockGeneration) {
      mBlockReady = false;
      mBlockDisabledReason = tr("Refresh this comparison before another block operation.");
    }
    updateBlockTransferAvailability();
    if (result.ok()) {
      if (view) view->refresh();
    } else {
      mSideBySide->setRevertEnabled(mWorkdirPatch.isValid());
      const auto title = action == git::IndexEditorState::StageBlock
          ? tr("Unable to stage block in '%1'").arg(snapshot.path)
          : tr("Unable to unstage block in '%1'").arg(snapshot.path);
      auto failure = new QMessageBox(QMessageBox::Warning, title, result.error, QMessageBox::Ok, this);
      failure->setObjectName("BlockTransferFailure");
      failure->setAttribute(Qt::WA_DeleteOnClose);
      failure->open();
    }
  });
  watcher->setFuture(QtConcurrent::run([snapshot, action, block] {
    return git::IndexEditorState::applyBlock(snapshot, action, block);
  }));
}

void DoubleTreeWidget::cancelForcedComparison() {
  ++mCompareGeneration;
  if (mCompareCancelled) mCompareCancelled->store(true);
  mCompareCancelled.reset();
  disconnect(mForceConnection);
  if (mForceCompare) {
    mForceCompare->setVisible(false);
    mForceCompare->setText(tr("Force Compare"));
  }
}

void DoubleTreeWidget::forceComparison(const git::Patch &native,
                                      const git::Id &oldId,
                                      const QString &name, bool working) {
  const auto generation = mCompareGeneration;
  if (mCompareCancelled) mCompareCancelled->store(true);
  const auto cancelled = std::make_shared<std::atomic_bool>(false);
  mCompareCancelled = cancelled;
  const auto repo = RepoView::parentView(this)->repo();
  const QString gitdir = repo.dir().path();
  const QString path = repo.workdir().filePath(name);
  const QString indexPath = repo.dir().filePath("index");
  const QString indexStamp = fileStamp(indexPath), workStamp = fileStamp(path);
  const auto head = repo.head().isValid() ? repo.head().target().id() : git::Id();
  const bool ignore = mIgnoreWhitespace->isChecked();
  const bool unified = mRequestedView == Diff;
  mForceCompare->setText(tr("Cancel Comparison"));
  disconnect(mForceConnection);
  mForceConnection = connect(mForceCompare, &QAction::triggered, this, [this] {
    // Invalidate the worker before recreating the bounded placeholder.
    loadEditorContent(selectedIndices());
  });
  if (unified) mLimitedUnified->setPlainText(tr("Comparing %1…").arg(name));
  else mSideBySide->setMessage(tr("Comparing %1…").arg(name));
  auto watcher = new QFutureWatcher<ForcedComparison>(this);
  connect(watcher, &QFutureWatcherBase::finished, this,
      [this, watcher, generation, cancelled, indexPath, indexStamp, path, workStamp,
       head, unified, working] {
    const auto result = watcher->result();
    watcher->deleteLater();
    if (cancelled->load() || generation != mCompareGeneration) return;
    const auto repo = RepoView::parentView(this)->repo();
    const auto currentHead = repo.head().isValid() ? repo.head().target().id() : git::Id();
    if (currentHead != head || fileStamp(indexPath) != indexStamp ||
        (working && fileStamp(path) != workStamp)) {
      loadEditorContent(selectedIndices());
      return;
    }
    disconnect(mForceConnection);
    mForceCompare->setVisible(false);
    mCompareCancelled.reset();
    mDiffNotice->setText(tr("Forced comparison — read-only"));
    mDiffNotice->setVisible(true);
    if (!result.error.isEmpty()) {
      if (unified) mLimitedUnified->setPlainText(result.error);
      else mSideBySide->setMessage(result.error);
      MainWindow::showOperationError(this, tr("Compare file"), result.error, repo.workdir().path());
    } else if (unified) {
      mLimitedUnified->setPlainText(result.unified);
    } else {
      // A forced display never inherits canonical write snapshots from an
      // earlier selection. Normal comparisons prepare those independently.
      mSideBySide->setHighlightWords(mHighlightWords->isChecked());
      mSideBySide->setContextLines(mContextLines);
      mSideBySide->setPatch(result.patch);
    }
  });
  watcher->setFuture(QtConcurrent::run([native, oldId, gitdir, path, ignore, unified, cancelled] {
    ForcedComparison result;
    QByteArray before, after;
    // Open an isolated native handle: repository-backed GUI objects and their
    // caches must not be used by the comparison worker.
    git_repository *raw = nullptr;
    if (!oldId.isNull()) {
      git_blob *blob = nullptr;
      git_oid oid;
      git_oid_fromstr(&oid, oldId.toString().toLatin1().constData());
      const int opened = git_repository_open(&raw, gitdir.toUtf8().constData());
      if (opened < 0 || git_blob_lookup(&blob, raw, &oid) < 0) {
        if (raw) git_repository_free(raw);
        result.error = QObject::tr("Unable to read the original file for comparison.");
        return result;
      }
      before = QByteArray(static_cast<const char *>(git_blob_rawcontent(blob)), git_blob_rawsize(blob));
      git_blob_free(blob);
      git_repository_free(raw);
    }
    if (cancelled->load()) return result;
    if (native.isUntracked()) {
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) { result.error = file.errorString(); return result; }
      while (!file.atEnd() && !cancelled->load()) {
        after += file.read(256 * 1024);
        if (file.error() != QFileDevice::NoError) { result.error = file.errorString(); return result; }
      }
    } else {
      // Reconstruct exactly the selected native HEAD/Index/Working postimage,
      // including clean filters, instead of reading today's worktree for every
      // comparison. This is the same canonical source used by forDisplay().
      auto lines = before.split('\n');
      for (int i = 0; i + 1 < lines.size(); ++i) lines[i].append('\n');
      int position = 0;
      for (int h = 0; h < native.count() && !cancelled->load(); ++h) {
        const auto header = native.header_struct(h);
        const int start = header->old_start - (header->old_lines ? 1 : 0);
        while (position < start && position < lines.size()) after += lines[position++];
        for (int l = 0; l < native.lineCount(h); ++l) {
          const char kind = native.lineOrigin(h, l);
          if (kind == ' ' || kind == '+') after += native.lineContent(h, l);
          if (kind == ' ' || kind == '-') ++position;
        }
      }
      while (position < lines.size() && !cancelled->load()) after += lines[position++];
    }
    if (cancelled->load()) return result;
    result.patch = git::Patch::fromBuffers(before, after, native.name(git::Diff::OldFile),
                                          native.name(), -1, ignore);
    if (!result.patch.isValid()) result.error = QObject::tr("Unable to generate comparison.");
    else if (result.patch.isBinary()) result.error = QObject::tr("Binary content detected. Use Unified/Image view to inspect this file.");
    else if (unified) {
      result.unified = QStringLiteral("--- %1\n+++ %2\n")
          .arg(native.name(git::Diff::OldFile), native.name());
      for (int h = 0; h < result.patch.count() && !cancelled->load(); ++h) {
        result.unified += QString::fromUtf8(result.patch.header(h));
        for (int l = 0; l < result.patch.lineCount(h); ++l) {
          const char origin = result.patch.lineOrigin(h, l);
          if (origin == ' ' || origin == '+' || origin == '-')
            result.unified += QLatin1Char(origin);
          result.unified += QString::fromUtf8(result.patch.lineContent(h, l));
        }
      }
    }
    return result;
  }));
}

void DoubleTreeWidget::loadEditorContent(const QModelIndexList &indexes) {
  cancelForcedComparison();
  resetBlockTransfer();
  mSideBySide->setRevertEnabled(false);
  mWorkdirPatch = git::Patch();
  mWorkdirSnapshot.clear();
  QString name;
  git::Blob blob;
  git::Commit commit;

  QSet<QString> paths;
  for (const auto &index : indexes) paths.insert(index.data(Qt::EditRole).toString());
  if (mRequestedView == Blame && paths.size() == 1) {
    RepoView *view = RepoView::parentView(this);
    name = indexes.first().data(Qt::EditRole).toString();
    QList<git::Commit> commits = view->commits();
    commit = !commits.isEmpty() ? commits.first() : git::Commit();
    int idx = mDiff.isValid() ? mDiff.indexOf(name) : -1;
    blob = idx < 0 ? git::Blob()
                   : view->repo().lookupBlob(mDiff.id(idx, git::Diff::NewFile));
  }

  if (mRequestedView == Blame) mEditor->load(name, blob, std::move(commit));
  else {
    if (!mEditor->path().isEmpty()) mEditor->clear();
    if (paths.size() == 1) name = indexes.first().data(Qt::EditRole).toString();
  }

  const auto selectedRepo = RepoView::parentView(this)->repo();
  const auto selectionHead = selectedRepo.head().isValid()
      ? selectedRepo.head().target().id() : git::Id();
  const auto selectionIndex = fileStamp(selectedRepo.dir().filePath("index"));
  const auto selectionWork = fileStamp(selectedRepo.workdir().filePath(name));
  git::Diff comparison = mDiff;
  bool workingComparison = false;
  bool indexComparison = false;
  if (mRequestedView != Blame && mDiff.isValid() && mDiff.isStatusDiff() && paths.size() == 1) {
    auto repo = RepoView::parentView(this)->repo();
    bool staged = indexes.first().data(Qt::CheckStateRole).toInt() == Qt::Checked;
    auto head = repo.head().isValid() ? repo.head().target() : git::Commit();
    const int selectedPatch = mDiff.indexOf(name);
    const auto comparisonPaths = selectedPatch >= 0 ? mDiff.paths(selectedPatch) : QStringList{name};
    int mode = mComparison;
    if (mode == 0) mode = staged ? 2 : 1;
    workingComparison = mode == 1;
    indexComparison = mode == 2;
    if (mode == 2)
      comparison = repo.diffTreeToIndex(head.isValid() ? head.tree() : git::Tree(),
                                        git::Index(), false, comparisonPaths);
    else if (mode == 1)
      comparison = repo.diffIndexToWorkdir(git::Index(), nullptr, false, comparisonPaths);
  }
  int patchIndex = comparison.isValid() ? comparison.indexOf(name) : -1;
  auto patch = mRequestedView != Blame && patchIndex >= 0 ? comparison.patch(patchIndex) : git::Patch();
  int actualView = mRequestedView;
  QString notice, error;
  const auto stats = patch.isValid() ? patch.lineStats() : git::Patch::LineStats{0, 0};
  const auto size = patch.isValid() && patch.isUntracked()
      ? QFileInfo(RepoView::parentView(this)->repo().workdir().filePath(name)).size() : 0;
  const bool limited = patch.isValid() && !patch.isBinary() && !patch.isConflicted() &&
      paths.size() == 1 && ((patch.isUntracked() && size > 1024 * 1024) ||
                          (!patch.isUntracked() && qint64(stats.additions) + stats.deletions > 10000));
  if (limited) {
    const QString sides = workingComparison ? tr("Index vs. Working Tree")
        : indexComparison ? tr("HEAD vs. Index")
        : mDiff.isStatusDiff() ? tr("HEAD vs. Working Tree") : tr("Selected revisions");
    const QString reason = patch.isUntracked()
        ? tr("File length: %L1 bytes. The automatic comparison limit is 1 MiB.").arg(size)
        : tr("%L1 changed lines. The automatic comparison limit is 10,000 lines.")
              .arg(qint64(stats.additions) + stats.deletions);
    const QString message = tr("%1 — %2\n\n%3\nChoose Force Compare to load this file. The forced comparison is read-only.")
        .arg(name, sides, reason);
    if (actualView == 2) mSideBySide->setMessage(message);
    else { mLimitedUnified->setPlainText(message); mFileView->setCurrentWidget(mLimitedUnified); }
    mForceCompare->setVisible(true);
    const auto oldId = comparison.id(patchIndex, git::Diff::OldFile);
    const bool readsWorking = workingComparison || patch.isUntracked() ||
        (mDiff.isStatusDiff() && mComparison == 3);
    mForceConnection = connect(mForceCompare, &QAction::triggered, this,
        [this, patch, oldId, name, readsWorking, selectionHead, selectionIndex, selectionWork] {
      const auto repo = RepoView::parentView(this)->repo();
      const auto head = repo.head().isValid() ? repo.head().target().id() : git::Id();
      if (head != selectionHead || fileStamp(repo.dir().filePath("index")) != selectionIndex ||
          (readsWorking && fileStamp(repo.workdir().filePath(name)) != selectionWork)) {
        loadEditorContent(selectedIndices());
        return;
      }
      forceComparison(patch, oldId, name, readsWorking);
    });
  }
  if (mRequestedView == 2) {
    auto selectedNode = indexes.isEmpty() ? nullptr : indexes.first().data(Qt::UserRole).value<Node *>();
    if (paths.size() > 1 || (selectedNode && selectedNode->hasChildren())) {
      actualView = Diff;
      notice = tr("Multiple files — Unified view");
    } else if (patch.isValid()) {
      auto repo = RepoView::parentView(this)->repo();
      if (patch.isConflicted()) {
        actualView = Diff;
        notice = tr("Conflict — double-click the file to open Conflict Solver");
      } else if (repo.lookupSubmodule(name).isValid()) {
        actualView = Diff;
        notice = tr("Submodule changes — Unified view");
      } else if (!limited) {
        patch = patch.forDisplay(-1,
                                  mIgnoreWhitespace->isChecked(), &error);
        if (patch.isValid() && patch.isBinary()) {
          actualView = Diff;
          notice = tr("Binary or image content — Unified view");
        }
      }
    }
  }
  if (actualView == 2 && !limited) {
    const bool allowWrites = RepoView::parentView(this)->workspaceLayout() == RepoView::WorkingTreeLayout;
    mSideBySide->setHighlightWords(mHighlightWords->isChecked());
    mSideBySide->setContextLines(mContextLines);
    QStringList identity{selectedRepo.workdir().path(), name,
        workingComparison ? QStringLiteral("index-working") : indexComparison
        ? QStringLiteral("head-index") : (mDiff.isValid() && mDiff.isStatusDiff())
        ? QStringLiteral("head-working") : QStringLiteral("history")};
    if (mDiff.isValid() && !mDiff.isStatusDiff())
      for (const auto &revision : RepoView::parentView(this)->commits())
        identity << revision.id().toString();
    mSideBySide->setPatch(patch, patch.isValid() ? identity.join(QChar::Null) : QString());
    if (allowWrites && (workingComparison || indexComparison) && patch.isValid() &&
        !patch.isBinary() && !patch.isConflicted() && mSideBySide->changeCount() > 0)
      prepareBlockTransfer(patch, workingComparison);
    if (allowWrites && !mBlockBusy && workingComparison && !mIgnoreWhitespace->isChecked() && patch.isValid() &&
        !patch.isBinary() && !patch.isConflicted()) {
      auto repo = RepoView::parentView(this)->repo();
      QFile file(repo.workdir().filePath(name));
      const int nativeIndex = comparison.indexOf(name);
      if (nativeIndex >= 0 && comparison.patch(nativeIndex).status() == GIT_DELTA_MODIFIED &&
          QFileInfo(file).isFile() && !QFileInfo(file).isSymLink() && file.open(QIODevice::ReadOnly)) {
        mWorkdirSnapshot = file.readAll();
        if (file.error() == QFileDevice::NoError) {
          mWorkdirPatch = patch;
          mSideBySide->setRevertEnabled(true);
        }
      }
    }
    if (!patch.isValid() && paths.size() == 1 && !name.isEmpty() && error.isEmpty())
      mSideBySide->setMessage(tr("%1 — No changes in the selected comparison").arg(name));
    if (!error.isEmpty()) {
      const auto reason = tr("Unable to compare %1: %2").arg(name, error);
      mSideBySide->setMessage(reason);
      MainWindow::showOperationError(this, tr("Compare file"), reason,
          RepoView::parentView(this)->repo().workdir().path());
    }
  }
  if (limited && actualView == Diff) mFileView->setCurrentWidget(mLimitedUnified);
  else mFileView->setCurrentIndex(actualView);
  mViewActions.value(actualView)->setChecked(true);
  mDiffContext->setEnabled(actualView == 2);
  mIgnoreWhitespace->setEnabled(actualView == 2);
  mHighlightWords->setEnabled(actualView == 2);
  if (mDiffSearch) mDiffSearch->setEnabled(actualView != Blame);
  mDiffNotice->setText(notice);
  mDiffNotice->setVisible(!notice.isEmpty());
  mDiffTitle->setText(name.isEmpty() ? tr("Changes") : QFileInfo(name).fileName());
  mDiffTitle->setToolTip(name + (notice.isEmpty() ? QString() : " — " + notice));

  mDiffView->enable(actualView == Diff && !limited);
  if (actualView == Diff && !limited) mDiffView->updateFiles();
}

void DoubleTreeWidget::navigateChange(bool previous) {
  const auto active = mFileView->currentWidget();
  if (active == mSideBySide) {
    mSideBySide->navigateChange(previous);
  } else if (active == mLimitedUnified) {
    QList<int> changes;
    bool inHunk = false, inChange = false;
    for (auto block = mLimitedUnified->document()->begin(); block.isValid(); block = block.next()) {
      const auto text = block.text();
      if (text.startsWith("@@")) { inHunk = true; inChange = false; continue; }
      if (!inHunk || text.startsWith('\\')) continue;
      const bool changed = text.startsWith('+') || text.startsWith('-');
      if (changed && !inChange) changes << block.position();
      inChange = changed;
    }
    if (changes.isEmpty()) return;
    const int current = mLimitedUnified->textCursor().selectionStart();
    int target = previous ? changes.last() : changes.first();
    if (previous) {
      for (int index = changes.size() - 1; index >= 0; --index)
        if (changes[index] < current) { target = changes[index]; break; }
    } else {
      for (const auto position : changes)
        if (position > current) { target = position; break; }
    }
    QTextCursor cursor(mLimitedUnified->document());
    cursor.setPosition(target);
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    mLimitedUnified->setTextCursor(cursor);
    mLimitedUnified->ensureCursorVisible();
    mLimitedUnified->setFocus();
  } else if (active == mDiffView) {
    auto editors = mDiffView->editors();
    if (editors.isEmpty()) return;
    QList<QPair<TextEditor *, int>> changes;
    const int mask = (1 << TextEditor::Addition) | (1 << TextEditor::Deletion);
    for (auto editor : editors) {
      bool inChange = false;
      for (int line = 0; line < editor->lineCount(); ++line) {
        const bool changed = editor->markerGet(line) & mask;
        if (changed && !inChange) changes << qMakePair(editor, editor->positionFromLine(line));
        inChange = changed;
      }
    }
    if (changes.isEmpty()) return;
    static const char *key = "currentChange";
    const auto saved = mDiffView->property(key);
    int current = saved.isValid() ? saved.toInt() : (previous ? 0 : -1);
    int next = (current + (previous ? -1 : 1) + changes.size()) % changes.size();
    mDiffView->setProperty(key, next);
    auto editor = changes[next].first;
    const int position = changes[next].second;
    editor->setSelection(position, position);
    mDiffView->ensureVisible(editor, position);
    editor->QWidget::setFocus(Qt::OtherFocusReason);
  }
}

void DoubleTreeWidget::stageSelection(bool staged) {
  if (mLoadingDiff) {
    QToolTip::showText(mapToGlobal(QPoint()), tr("Refreshing file status. Stage and Unstage will be available shortly."), this);
    return;
  }
  if (!mDiff.isValid() || !mDiff.isStatusDiff()) return;
  QStringList files;
  for (const auto &index : selectedIndices()) {
    auto node = index.data(Qt::UserRole).value<Node *>();
    if (node) node->childFiles(files);
  }
  files.removeDuplicates();
  if (!files.isEmpty()) mDiff.index().setStaged(files, staged);
}

void DoubleTreeWidget::toggleCollapseStagedFiles() {
  if (collapseButtonStagedFiles->toggleState())
    stagedFiles->expandAll();
  else
    stagedFiles->collapseAll();
}

void DoubleTreeWidget::toggleCollapseUnstagedFiles() {
  if (collapseButtonUnstagedFiles->toggleState())
    unstagedFiles->expandAll();
  else
    unstagedFiles->collapseAll();
}

namespace {
struct FileFilterOption { const char *key; const char *text; bool initial; int shortcut; const char *icon; };
const FileFilterOption fileFilters[] = {
  {"recursive", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Files from Subdirectories"), true, 0, "folder-tree"},
  {"showUnchanged", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Show Unchanged Files"), false, 1, "file-check"},
  {"showUnversioned", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Show Unversioned Files"), true, 2, "file-plus"},
  {"showIgnored", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Show Ignored Files"), false, 3, "file-x"},
  {"showAssumed", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Show Assume-Unchanged Files"), false, 4, "eye-off"},
  {"showSkipped", QT_TRANSLATE_NOOP("DoubleTreeWidget", "Show Skipped Files"), false, 5, "file-minus"},
};
bool fileFilterValue(const FileFilterOption &option) {
  bool initial = option.initial;
  if (QString(option.key) == "showUnversioned")
    initial = !Settings::instance()->value(Setting::Id::HideUntracked, false).toBool();
  return QSettings().value("files/" + QString(option.key), initial).toBool();
}
}

QList<QAction *> DoubleTreeWidget::createFileFilterActions(QObject *parent, bool shortcuts) {
  QList<QAction *> actions;
  for (auto option : fileFilters) {
    auto action = new QAction(tr(option.text), parent);
    action->setIcon(Icons::get(option.icon));
    action->setToolTip(tr(option.text));
    action->setObjectName("files." + QString(option.key));
    action->setProperty("fileFilterKey", option.key);
    action->setCheckable(true);
    action->setChecked(fileFilterValue(option));
    if (shortcuts) action->setShortcut(QKeySequence(QString("Ctrl+%1").arg(option.shortcut)));
    connect(action, &QAction::triggered, action, [option](bool checked) {
      QSettings().setValue("files/" + QString(option.key), checked);
      for (auto window : MainWindow::windows()) {
        for (auto item : window->findChildren<QAction *>()) {
          if (item->property("fileFilterKey").toString() == option.key) {
            QSignalBlocker blocker(item);
            item->setChecked(checked);
          }
        }
        for (auto widget : window->findChildren<DoubleTreeWidget *>()) widget->refreshFileFilters();
      }
    });
    actions << action;
  }
  return actions;
}

void DoubleTreeWidget::refreshFileFilters(bool rememberSelection) {
  const auto generation = ++mInventoryGeneration;
  if (rememberSelection) storeSelection();
  const bool recursive = fileFilterValue(fileFilters[0]);
  const bool unchanged = fileFilterValue(fileFilters[1]);
  const bool unversioned = fileFilterValue(fileFilters[2]);
  const bool ignored = fileFilterValue(fileFilters[3]);
  const bool assumed = fileFilterValue(fileFilters[4]);
  const bool skipped = fileFilterValue(fileFilters[5]);
  const bool nameFilter = !static_cast<TreeProxy *>(unstagedFiles->model())
      ->filterRegularExpression().pattern().isEmpty();
  mIgnoreSelectionChange = true;
  for (auto tree : {stagedFiles, unstagedFiles})
    static_cast<TreeProxy *>(tree->model())->setFileFilters(unchanged, unversioned, ignored, assumed, skipped, recursive);
  mIgnoreSelectionChange = false;
  mInventoryNotice->hide();
  if (!mDiffTreeModel->isWorkingTree() || !(unchanged || ignored || assumed || skipped || nameFilter)) {
    mIgnoreSelectionChange = true;
    mDiffTreeModel->setInventory({});
    mIgnoreSelectionChange = false;
    loadSelection();
    return;
  }
  // Loading is transient; a new layout row here moves both file panes on
  // every background refresh. Keep the notice for actionable errors only.
  const QString workdir = RepoView::parentView(this)->repo().workdir().path();
  auto watcher = new QFutureWatcher<git::WorkingTreeInventory>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, workdir] {
    const auto result = watcher->result();
    watcher->deleteLater();
    if (generation != mInventoryGeneration) return;
    mInventoryNotice->setText(result.error);
    mInventoryNotice->setVisible(!result.error.isEmpty());
    if (!result.error.isEmpty())
      MainWindow::showOperationError(this, tr("Read working files"), result.error, workdir);
    mIgnoreSelectionChange = true;
    mDiffTreeModel->setInventory(result.files);
    mIgnoreSelectionChange = false;
    if (mDiffTreeModel->rowCount() < fileCountExpansionThreshold) unstagedFiles->expandAll();
    loadSelection();
  });
  watcher->setFuture(QtConcurrent::run([workdir, includeIgnored = ignored || nameFilter] {
    return git::WorkingTreeFiles::scan(workdir, includeIgnored);
  }));
}
