//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef TOOLBAR_H
#define TOOLBAR_H

#include <QAction>
#include <QToolBar>
#include <QMap>
#include "git/GitFlowContext.h"

class History;
class MainWindow;
class RepoView;
class SearchField;
class QButtonGroup;
class QToolButton;
class QMenu;
class QTimer;

class ToolBar : public QToolBar {
  Q_OBJECT

public:
  ToolBar(MainWindow *parent);
  ~ToolBar() override;

  SearchField *searchField() const { return mSearchField; }
  void updateRepository();
  void configureCommands();
  void applyCommands(const QStringList &ids, bool textBelowIcons);
  QStringList commandIds() const { return mCommandIds; }

private:
  void updateButtons(int ahead, int behind);
  void updateRemote(int ahead, int behind);
  void updateHistory();
  void updateStash();
  void updateView();
  void updateSearch();
  void requestFlowContext();
  void applyFlowContext(const git::GitFlowContext &context);
  void openFlowPrimary();
  void createFlowCommands();
  void updateFlowCommands(const git::GitFlowContext &context);
  void installDropdownContext(QToolButton *button);

  RepoView *currentView() const;

  QToolButton *mPrevButton;
  QToolButton *mNextButton;

  QToolButton *mFetchButton;
  QToolButton *mPullButton;
  QToolButton *mPushButton;

  QToolButton *mCheckoutButton;

  QToolButton *mStashButton;
  QToolButton *mStashPopButton;

  QToolButton *mRefreshButton;

  QToolButton *mRebaseContinueButton;
  QToolButton *mRebaseAbortButton;

  QToolButton *mPullRequestButton = nullptr;

  QToolButton *mTerminalButton;
  QToolButton *mFileManagerButton;
  QToolButton *mLogButton;

  QToolButton *mStarButton;
  SearchField *mSearchField;

  QAction *mRepoConfigAction;
  QAction *mFlowAction;
  QMenu *mFlowMenu = nullptr;
  QTimer *mFlowTimer = nullptr;
  git::GitFlowContext mFlowContext;
  QString mFlowWorkdir;
  quint64 mFlowGeneration = 0;
  bool mFlowReadRunning = false;
  bool mFlowReadPending = false;
  bool mFlowMenuRebuildPending = false;
  QAction *mStageAction;
  QAction *mUnstageAction;
  QAction *mDiscardAction;
  QAction *mCommitAction;
  QAction *mPerspectiveAction;
  QAction *mSearchAction;
  QMap<QString, QAction *> mCommands;
  QMap<QString, QMenu *> mCommandMenus;
  QMap<QString, QAction *> mFlowCommands;
  QStringList mCommandIds;
  QList<QAction *> mGeneratedActions;

  friend class MainWindow;
  friend class RepoView;
};

#endif
