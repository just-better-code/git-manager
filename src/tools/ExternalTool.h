//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef EXTERNALTOOL_H
#define EXTERNALTOOL_H

#include <QObject>
#include <QString>

class ExternalTool : public QObject {
  Q_OBJECT

public:
  enum Kind { Show, Edit };

  ExternalTool(const QString &file, QObject *parent = nullptr);

  virtual bool isValid() const;

  virtual Kind kind() const = 0;
  virtual QString name() const = 0;

  virtual bool start() = 0;

protected:
  QString mFile;
};

#endif
