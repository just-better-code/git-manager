// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef GIT_MANAGER_SIDEBYSIDEDIFF_H
#define GIT_MANAGER_SIDEBYSIDEDIFF_H
#include "git/Patch.h"
#include <QWidget>
#include <QSet>
#include <QHash>
class DiffEditor;
class QLabel;
class QPainter;

class SideBySideDiff : public QWidget {
  Q_OBJECT
public:
  explicit SideBySideDiff(QWidget *parent = nullptr);
  void setTitleVisible(bool visible);
  void setPatch(const git::Patch &patch);
  void setMessage(const QString &message);
  void setHighlightWords(bool enabled) { mHighlightWords = enabled; }
  void setContextLines(int lines) { mContextLines = lines; }
  void navigateChange(bool previous = false);
  void find(const QString &text, bool previous = false);
  int changeCount() const { return mChanges.size(); }
private:
  struct Row {
    QString oldText, newText;
    int oldNumber = 0, newNumber = 0;
    int oldOffset = -1, newOffset = -1;
    bool changed = false;
  };
  struct Change { int row, oldCount, newCount; };
  void render();
  void toggleFold(int id);
  void paintConnections(QPainter &painter, const QRect &rect);
  QLabel *mTitle;
  DiffEditor *mOld;
  DiffEditor *mNew;
  QWidget *mConnections = nullptr;
  QList<Row> mRows;
  QList<Change> mBlocks;
  QList<int> mVisibleRows;
  QList<QPair<int, int>> mFolds;
  QHash<int, int> mFoldRows;
  QSet<int> mExpanded;
  QString mOldSource, mNewSource, mOldPath, mNewPath;
  QList<int> mChanges;
  int mCurrentChange = -1;
  int mContextLines = -1;
  bool mHighlightWords = true;
};
#endif
