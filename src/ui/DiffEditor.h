// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QPlainTextEdit>

class DiffSyntaxHighlighter;
class QScrollBar;

// A read-only comparison surface. Line numbers and fold controls never become
// part of copied source text. Syntax comes from the application's native lexer.
class DiffEditor : public QPlainTextEdit {
  Q_OBJECT
public:
  struct Line {
    int number = 0;
    int sourceOffset = -1;
    int fold = -1;
  };
  explicit DiffEditor(QWidget *parent = nullptr);
  ~DiffEditor() override;
  void setOuterEdge(Qt::Edge edge);
  void setContent(const QString &path, const QString &source,
                   const QStringList &text, const QList<Line> &lines);
  // Qt can bound distant offscreen geometry: query each span endpoint separately.
  qreal rowY(int row) const;
  qreal rowHeight() const;
  int firstVisibleRow() const;
  struct Border { int first, count; QColor color; };
  void setChangeBorders(const QList<Border> &borders);
  void paintNumbers(QPaintEvent *event);
signals:
  void foldActivated(int id);
protected:
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
private:
  int gutterWidth() const;
  void positionGutter();
  Qt::Edge mOuterEdge = Qt::LeftEdge;
  int mNumberWidth = 24;
  QWidget *mGutter;
  QScrollBar *mOuterScroll;
  DiffSyntaxHighlighter *mSyntax;
  QList<Line> mLines;
  QList<Border> mBorders;
};
