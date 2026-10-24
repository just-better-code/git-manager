//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "ExternalTool.h"

ExternalTool::ExternalTool(const QString &file, QObject *parent)
    : QObject(parent), mFile(file) {}

bool ExternalTool::isValid() const { return !mFile.isEmpty(); }
