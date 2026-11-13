//
//          Copyright (c) 2020
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Martin Marmsoler
//

#ifndef DOUBLETREEWIDGET_H
#define DOUBLETREEWIDGET_H

#include "DiffTreeModel.h"
#include "DetailView.h"
#include "git/Index.h"
#include "git/Patch.h"
#include "git/IndexEditorState.h"
#include <QModelIndexList>
#include <QPointer>
#include <QFutureWatcher>
#include <atomic>
#include <memory>
#include "conf/Settings.h"

class QTreeView;
class TreeView;
class BlameEditor;
class StatePushButton;
class DiffView;
class QLabel;
class SideBySideDiff;
class QLineEdit;
class QMenu;
class QAction;
class QPlainTextEdit;

// button in treeview:
// https://stackoverflow.com/questions/40716138/how-to-add-a-button-to-a-qtreeview-row

/*!
 * \brief The DoubleTreeWidget class
 * TreeView like in GitKraken
 */
class DoubleTreeWidget : public ContentWidget {
  Q_OBJECT

public:
  DoubleTreeWidget(const git::Repository &repo, QWidget *parent = nullptr);
  ~DoubleTreeWidget() override;
  QModelIndex selectedIndex() const override;
  QList<QModelIndex> selectedIndices() const;
  QString selectedFile() const override;
  QStringList selectedFiles() const;

  void setDiff(const git::Diff &diff, const QString &file = QString(),
               const QString &pathspec = QString()) override;
  void setLoading() override;

  void cancelBackgroundTasks() override;

  void find() override;
  void findNext() override;
  void findPrevious() override;

  uint32_t setDiffCounter() { return mSetDiffCounter; }
  QWidget *filePanel() const { return mFilePanel; }
  void navigateChange(bool previous = false);
  void stageSelection(bool staged);
  void refreshFileFilters(bool rememberSelection = true);
  static QList<QAction *> createFileFilterActions(QObject *parent, bool shortcuts = false);
  bool confirmCloseWorkingDraft();

private slots:
  void collapseCountChanged(int count);
  static void showFileContextMenu(const QPoint &pos, RepoView *view,
                                  QTreeView *tree, bool staged);

private:
  enum View {
    Blame,
    Diff,
  };

  void treeModelStateChanged(const QModelIndex &index, int checkState);
  void storeSelection();
  void loadSelection();
  void filesSelected(const QModelIndexList &indexes);
  void loadEditorContent(const QModelIndexList &indexes);
  void toggleCollapseStagedFiles();
  void toggleCollapseUnstagedFiles();
  QAction *setupAppearanceAction(const char *name, Setting::Id id,
                                 bool defaultValue = false);
  void resetBlockTransfer();
  void prepareBlockTransfer(const git::Patch &display, bool stage);
  void transferBlock(int block);
  void updateBlockTransferAvailability();
  void editWorkingFile();
  void saveWorkingDraft();
  void cancelWorkingDraft();
  void updateWorkingEditActions();
  void cancelForcedComparison();
  void forceComparison(const git::Patch &patch, const git::Id &oldId,
                       const QString &name, bool working);

  DiffTreeModel *mDiffTreeModel{nullptr};
  TreeView *stagedFiles{nullptr};
  TreeView *unstagedFiles{nullptr};
  StatePushButton *collapseButtonStagedFiles{nullptr};
  StatePushButton *collapseButtonUnstagedFiles{nullptr};
  QLabel *mUnstagedCommitedFiles{nullptr};

  struct SelectedFile {
    QString filename;
    bool stagedModel;
  };

  // Determines which file is selected.
  // Is used to restore the selection after a new diff is set
  struct SelectedFile mSelectedFile {
    "", false
  };
  /*!
   * needed to set the visibility. When the diff is a commit, no need for
   * a second TreeView. So the staged one gets hidden.
   */
  QWidget *mStagedWidget{nullptr};
  /*!
   * Shows file content
   */
  BlameEditor *mEditor{nullptr};
  /*!
   * Shows the diff of a file
   */
  DiffView *mDiffView{nullptr};

  /*!
   * Shows BlameEditor or DiffView
   */
  QStackedWidget *mFileView{nullptr};
  QWidget *mFilePanel{nullptr};
  SideBySideDiff *mSideBySide{nullptr};
  QAction *mEditWorking{nullptr}, *mSaveWorking{nullptr}, *mCancelWorking{nullptr};
  QAction *mPreviousChange{nullptr}, *mNextChange{nullptr};
  bool mWorkingEditing = false, mWorkingBusy = false, mWorkingLoading = false;
  QString mWorkingPath;
  git::IndexEditorSnapshot mWorkingBaseline;
  QFutureWatcher<git::IndexEditorResult> mWorkingWatcher;
  QAction *mComparisonMode{nullptr};
  int mComparison = 0;
  QLineEdit *mDiffSearch{nullptr};
  QMenu *mFindMenu{nullptr};
  QAction *mDiffContext{nullptr};
  int mContextLines = 3;
  QAction *mIgnoreWhitespace{nullptr};
  QAction *mHighlightWords{nullptr};
  QList<QAction *> mViewActions;
  QAction *mDiffNotice{nullptr};
  QLabel *mDiffTitle{nullptr};
  QPointer<QAction> mForceCompare;
  QPlainTextEdit *mLimitedUnified{nullptr};
  QMetaObject::Connection mForceConnection;
  quint64 mCompareGeneration = 0;
  std::shared_ptr<std::atomic_bool> mCompareCancelled;
  git::Patch mWorkdirPatch;
  QByteArray mWorkdirSnapshot;
  git::IndexEditorSnapshot mBlockSnapshot;
  git::IndexEditorState::BlockAction mBlockAction = git::IndexEditorState::StageBlock;
  quint64 mBlockGeneration = 0;
  bool mBlockCandidate = false, mBlockReady = false, mBlockBusy = false;
  QString mBlockDisabledReason;
  QLabel *mInventoryNotice{nullptr};
  quint64 mInventoryGeneration = 0;
  int mRequestedView = 2;
  bool mIgnoreSelectionChange{false};

  git::Diff mDiff;

  int fileCountExpansionThreshold{100};

  uint32_t mSetDiffCounter{0};

  friend class TestTreeView;
};
#endif // DOUBLETREEWIDGET_H
