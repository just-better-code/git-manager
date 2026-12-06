// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QWidget>
#include <functional>

class QPainter;

class DiffConnections : public QWidget {
public:
  enum Kind { Replacement, Addition, Deletion, Conflict };
  DiffConnections(QWidget *parent, std::function<void(QPainter &, const QRect &)> paint);
  static QColor fillColor(const QPalette &palette, Kind kind);
  static void paintSpan(QPainter &painter, const QPalette &palette, const QRect &rect,
                        qreal leftTop, qreal leftBottom, qreal rightTop, qreal rightBottom,
                        Kind kind);
protected:
  void paintEvent(QPaintEvent *event) override;
private:
  std::function<void(QPainter &, const QRect &)> mPaint;
};
