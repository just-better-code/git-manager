// Copyright (c) 2026 Git Manager contributors. MIT License.
#ifndef GIT_MANAGER_SIDEBYSIDEDIFF_H
#define GIT_MANAGER_SIDEBYSIDEDIFF_H
#include "git/Patch.h"
#include <QWidget>
class QPlainTextEdit;
class QLabel;

class SideBySideDiff : public QWidget {
  Q_OBJECT
public:
  explicit SideBySideDiff(QWidget *parent = nullptr);
  void setTitleVisible(bool visible);
  void setPatch(const git::Patch &patch);
  void setMessage(const QString &message);
  void setHighlightWords(bool enabled) { mHighlightWords = enabled; }
  void navigateChange(bool previous = false);
  void find(const QString &text, bool previous = false);
  int changeCount() const { return mChanges.size(); }
private:
  QLabel *mTitle;
  QPlainTextEdit *mOld;
  QPlainTextEdit *mNew;
  QList<int> mChanges;
  int mCurrentChange = -1;
  bool mHighlightWords = true;
};
#endif
