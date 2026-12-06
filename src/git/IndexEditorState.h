// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QByteArray>
#include <QString>
#include <QList>

namespace git {
class Patch;
struct IndexEditorSnapshot {
  QString workdir, path, indexPath;
  QByteArray headKey, indexRecord;
  QByteArray head, index, working;
  QByteArray workingClean;
  QString workingCleanError;
  QString mode = "100644";
  QString headMode = "100644";
  bool headExists = false, indexExists = false, workingExists = false;
  bool assumeUnchanged = false, skipWorktree = false;
};
struct IndexEditorResult {
  IndexEditorSnapshot snapshot;
  QString error;
  bool ok() const { return error.isEmpty(); }
};

// Value-only API, usable from QtConcurrent without borrowing a UI widget or
// sharing the GUI thread's native repository/index handle.
class IndexEditorState {
public:
  enum BlockAction { StageBlock, UnstageBlock };
  struct Block { int indexStart, indexCount, sourceStart, sourceCount; };
  static QList<Block> blocks(const QByteArray &index, const QByteArray &source);
  static QByteArray takeBlock(const QByteArray &index, const QByteArray &source, const Block &block);
  static QByteArray takeLines(const QByteArray &index, const QByteArray &source, int first, int count);
  static bool cleanWorking(const QString &workdir, const QString &path, const QByteArray &bytes,
                            QByteArray &cleaned, QString &error);
  static IndexEditorResult load(const QString &workdir, const QString &path);
  static IndexEditorResult saveIndex(const IndexEditorSnapshot &snapshot,
                                     const QByteArray &bytes);
  static IndexEditorResult removeIndex(const IndexEditorSnapshot &snapshot);
  static IndexEditorResult saveWorking(const IndexEditorSnapshot &snapshot,
                                       const QByteArray &bytes);
  static Patch blockPatch(const IndexEditorSnapshot &snapshot, BlockAction action,
                           QString *error = nullptr);
  static IndexEditorResult applyBlock(const IndexEditorSnapshot &snapshot,
                                      BlockAction action, int block);
  static IndexEditorResult saveSelection(const IndexEditorSnapshot &snapshot,
                                         const QByteArray &reviewedSelection,
                                         const QByteArray &selected,
                                         bool stage);

private:
  static IndexEditorResult saveIndexEntry(const IndexEditorSnapshot &snapshot,
                                          const QByteArray &bytes, bool exists,
                                          bool guardWorking);
};
}
