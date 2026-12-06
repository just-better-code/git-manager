// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "DiffConnections.h"
#include "git/ConflictSolverState.h"
#include "git/IndexEditorState.h"
#include <QVector>

namespace conflict {
struct Span {
  int sourceStart, sourceCount, resultStart, resultCount;
  DiffConnections::Kind kind;
  int conflictIndex = -1;
};

struct Comparison {
  // Ordinary differences only, with IndexEditorState's old/index coordinates
  // referring to Source and new/source coordinates referring to Result.
  // All ranges are zero-based and half-open; neither buffer is modified.
  QList<git::IndexEditorState::Block> blocks;
  QVector<Span> spans;
};

// Side: 0 = ours, 1 = theirs, 2 = base. Compare display lines with normalized
// EOLs while preserving the caller's original source/result byte sequences.
Comparison compare(const QByteArray &source, const QByteArray &result,
                   const QVector<git::ConflictBlock> &conflicts, int side);
int mapLine(const Comparison &comparison, bool fromResult, int line);
}
