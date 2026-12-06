//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "git/Repository.h"
#include <QMainWindow>
#include <QPointer>
#include <functional>

class RepoView;
class TabWidget;
class ToolBar;
class MenuBar;
class QStackedWidget;
class QSplitter;
class QLabel;
class LogEntry;
class QMessageBox;

namespace git {
class Submodule;
}

class MainWindow : public QMainWindow {
  Q_OBJECT

public:
  MainWindow(const git::Repository &repo, QWidget *parent = nullptr,
             Qt::WindowFlags flags = Qt::WindowFlags());
  ~MainWindow() override;

  ToolBar *toolBar() const { return mToolBar; }

  bool isSideBarVisible() const;
  void setSideBarVisible(bool visible);
  void focusRepositories();
  void revealPanel(QWidget *panel);
  bool canHideView() const;
  void hideView();
  void showOutputWindow();
  void attachOutput();
  void focusOutput();
  void observeOperationLog(LogEntry *root, const git::Repository &repo,
                           QWidget *owner);
  static void observeOperationLog(LogEntry *root, const QString &repository,
                                  QWidget *presenter, std::function<void()> showOutput);
  static void showOperationError(QWidget *presenter, const QString &operation,
                                 const QString &reason, const QString &repository = {});
  static QString summarizeOperationError(const QString &reason);
  bool isOutputDetached() const;
  void setPanelMaximized(bool maximized);
  bool isPanelMaximized() const { return !mMaximizedPanel.isNull(); }
  void resetPerspective();

  TabWidget *tabWidget() const;
  RepoView *addTab(const QString &path);
  RepoView *addTab(const git::Repository &repo);

  int count() const;
  RepoView *currentView() const;
  RepoView *view(int index) const;

  // Get the "active" main window.
  static MainWindow *activeWindow();
  static QList<MainWindow *> windows();

  // Restore previous open window state.
  // Returns true if any windows were opened.
  static bool restoreWindows();

  // Open a new window.
  static MainWindow *open(const QString &path, bool warnOnInvalid = true);
  static MainWindow *open(const git::Repository &repo = git::Repository());

  // Save window settings on close.
  static void setSaveWindowSettings(bool enabled);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void closeEvent(QCloseEvent *event) override;
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dropEvent(QDropEvent *event) override;

private:
  void updateTabNames();
  void updateInterface();
  void updateBisectStatus();
  void updateWindowTitle(int ahead = -1, int behind = -1);
  QWidget *focusedPanel() const;
  void saveNavigationState(int layout) const;
  void restoreNavigationState(int layout);
  void restoreHiddenPanels(int layout);
  void syncHiddenPanelContainers();
  QString panelId(QWidget *panel) const;

  static void warnInvalidRepo(const QString &path);

  QStringList paths() const;
  QString windowGroup() const;

  ToolBar *mToolBar;
  MenuBar *mMenuBar;
  QLabel *mBisectStatus;
  QStackedWidget *mNavigationStack;
  QPointer<RepoView> mNavigationOwner;
  QPointer<QWidget> mLastFocusedPanel;
  QPointer<QWidget> mMaximizedPanel;
  QPointer<QWidget> mRestoreFocus;
  QList<QPointer<QWidget>> mHiddenPanels;
  QList<QPair<QPointer<QSplitter>, QByteArray>> mPanelSplitterStates;
  struct OutputWindow {
    QPointer<RepoView> owner;
    QPointer<QWidget> window;
    QPointer<QWidget> view;
  };
  QList<OutputWindow> mOutputWindows;
  int mNavigationWidth = 260;

  bool mFullPath = false;
  bool mIsSideBarVisible = true;

  bool mShown = false;
  bool mClosing = false;

  static bool sSaveWindowSettings;
};

#endif
