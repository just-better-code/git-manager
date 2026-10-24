// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "git/Config.h"

class TextEditor;

namespace DiffChecks {
enum Severity { Note, Warning, Error };
struct Rule {
  bool enabled = false;
  Severity kind = Error;
};
struct Options {
  Rule trailing{true, Error}, tabs, soft{false, Warning}, hard;
  bool indentationOnly = true, ignoreBlank = false;
  int softLimit = 80, hardLimit = 85;
};
Options options(const git::Config &config);
void apply(TextEditor *editor, const Options &options);
}
