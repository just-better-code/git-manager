//
//          Copyright (c) 2018, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef SIDEBAR_H
#define SIDEBAR_H

#include <QWidget>
#include <QHash>
#include <QStringList>

class TabWidget;
class MainWindow;

class SideBar : public QWidget {
  Q_OBJECT

public:
  SideBar(TabWidget *tabs, MainWindow *mainWindow, QWidget *parent = nullptr);
  void recordFetch(const QString &path, const QString &remote, const QString &expectedUrl,
                   const QString &currentUrl, bool success, const QString &reason);
  QStringList unavailableRemotes(const QString &path) const;
  QString failureReason(const QString &path, const QString &remote) const;

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;
signals:
  void availabilityChanged();
private:
  struct Failure { QString url; QString reason; };
  bool mSelectActive = false;
  QHash<QString, QHash<QString, Failure>> mUnavailable;
};

#endif
