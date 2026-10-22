// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "GitFlow.h"

namespace git {
struct GitFlowContext {
  enum Action { Configure, Start, Integrate, Finish, Recover };
  Action primary = Configure;
  GitFlow::Configuration configuration;
  GitFlow::Recovery recovery;
  QString workdir, branch, topic, name, parent, error;
  int parentAhead = 0;
  bool available = false;
  bool remoteAvailable = false;
  bool canIntegrate = false;
  bool canFinish = false;

  static GitFlowContext read(const QString &workdir);
};
}
