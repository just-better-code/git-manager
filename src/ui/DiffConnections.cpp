// Copyright (c) 2026 Git Manager contributors. MIT License.
#include "DiffConnections.h"
#include <QPainter>
#include <QPainterPath>

DiffConnections::DiffConnections(QWidget *parent, std::function<void(QPainter &, const QRect &)> paint)
    : QWidget(parent), mPaint(std::move(paint)) {
  setObjectName("DiffConnections");
  setFixedWidth(44);
  setCursor(Qt::ArrowCursor);
}

QColor DiffConnections::fillColor(const QPalette &palette, Kind kind) {
  const bool dark = palette.color(QPalette::Base).lightness() < 128;
  return QColor(kind == Conflict ? (dark ? "#77313f" : "#ffd8dc")
      : kind == Addition ? (dark ? "#234d38" : "#eaffea")
      : kind == Deletion ? (dark ? "#63343c" : "#ffebed") : (dark ? "#554a28" : "#fff4d8"));
}

void DiffConnections::paintSpan(QPainter &painter, const QPalette &palette, const QRect &rect,
                               qreal leftTop, qreal leftBottom, qreal rightTop, qreal rightBottom,
                               Kind kind) {
  if (qMax(leftBottom, rightBottom) < rect.top() || qMin(leftTop, rightTop) > rect.bottom()) return;
  QPainterPath path;
  const qreal width = rect.width(), middle = width / 2.;
  path.moveTo(0, leftTop);
  path.cubicTo(middle, leftTop, middle, rightTop, width, rightTop);
  path.lineTo(width, rightBottom);
  path.cubicTo(middle, rightBottom, middle, leftBottom, 0, leftBottom);
  path.closeSubpath();
  const bool dark = palette.color(QPalette::Base).lightness() < 128;
  painter.setPen(QColor(kind == Conflict ? (dark ? "#f08088" : "#d74b55")
      : kind == Addition ? "#70c879" : kind == Deletion ? "#e5959c" : "#d5b668"));
  painter.setBrush(fillColor(palette, kind));
  painter.drawPath(path);
}

void DiffConnections::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.fillRect(rect(), palette().color(QPalette::Window));
  painter.setRenderHint(QPainter::Antialiasing);
  mPaint(painter, rect());
}
