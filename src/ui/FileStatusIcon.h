// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionViewItem>
#include <QVariant>

namespace FileStatusIcon {
enum class Kind { Clean, Modified, Added, Deleted, Renamed, Copied, Untracked, Conflicted,
                  Ignored, TypeChanged, Unreadable, IndexFlagged };

inline Kind kind(const QString &status) {
  // A directory can aggregate multiple statuses. Conflicts always win.
  if (status.contains('!') || status.contains('U')) return Kind::Conflicted;
  for (const auto code : status) {
    switch (code.toLatin1()) {
      case 'M': return Kind::Modified;
      case 'A': return Kind::Added;
      case 'D': return Kind::Deleted;
      case 'R': return Kind::Renamed;
      case 'C': return Kind::Copied;
      case '?': return Kind::Untracked;
      case 'T': return Kind::TypeChanged;
      case 'X': return Kind::Unreadable;
      default: break;
    }
  }
  if (status.contains('I')) return Kind::Ignored;
  if (status.contains('a') || status.contains('S')) return Kind::IndexFlagged;
  return Kind::Clean;
}

inline void paint(QPainter *painter, const QRect &rect, const QStyleOptionViewItem &option,
                  Kind status, const QVariant &staging = {}) {
  const auto group = !(option.state & QStyle::State_Enabled) ? QPalette::Disabled
      : option.state & QStyle::State_Active ? QPalette::Active : QPalette::Inactive;
  const auto color = option.palette.color(group, option.state & QStyle::State_Selected
      ? QPalette::HighlightedText : QPalette::Text);
  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  const qreal side = qMin(rect.width(), rect.height());
  painter->translate(rect.x() + (rect.width() - side) / 2, rect.y() + (rect.height() - side) / 2);
  painter->scale(side / 24, side / 24);
  painter->setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter->setBrush(Qt::NoBrush);
  // Document outline leaves a distinct bottom-right area for staging only.
  QPainterPath document(QPointF(14, 22));
  document.lineTo(5, 22); document.quadTo(3, 22, 3, 20);
  document.lineTo(3, 4); document.quadTo(3, 2, 5, 2);
  document.lineTo(13, 2); document.lineTo(19, 8); document.lineTo(19, 14);
  document.moveTo(13, 2); document.lineTo(13, 8); document.lineTo(19, 8);
  painter->drawPath(document);
  auto line = [&](qreal x1, qreal y1, qreal x2, qreal y2) {
    painter->drawLine(QPointF(x1, y1), QPointF(x2, y2));
  };
  switch (status) {
    case Kind::Added: line(7, 14, 13, 14); line(10, 11, 10, 17); break;
    case Kind::Deleted: line(7, 12, 13, 18); line(7, 18, 13, 12); break;
    case Kind::Modified:
      line(7, 17, 12, 12); line(12, 12, 14, 14); line(14, 14, 9, 19); line(9, 19, 7, 19); line(7, 19, 7, 17); break;
    case Kind::Renamed:
      line(6, 14, 14, 14); line(11, 11, 14, 14); line(11, 17, 14, 14); break;
    case Kind::Copied:
      painter->drawRect(QRectF(6, 11, 5, 6)); painter->drawRect(QRectF(9, 14, 5, 6)); break;
    case Kind::Untracked: {
      QPainterPath question(QPointF(7, 12)); question.cubicTo(7, 9, 14, 9, 13, 13);
      question.cubicTo(13, 15, 10, 14, 10, 17); painter->drawPath(question);
      line(10, 20, 10, 20); break;
    }
    case Kind::Conflicted:
      line(10, 11, 10, 16); line(10, 19, 10, 19);
      line(5, 20, 6, 20); line(14, 20, 15, 20); break;
    case Kind::Ignored: painter->drawEllipse(QRectF(6, 11, 8, 8)); line(7, 18, 13, 12); break;
    case Kind::TypeChanged: line(6, 12, 14, 12); line(10, 12, 10, 19); break;
    case Kind::Unreadable: painter->drawEllipse(QRectF(6, 11, 8, 8)); line(10, 13, 10, 16); break;
    case Kind::IndexFlagged: line(7, 11, 7, 19); line(12, 11, 12, 19); break;
    case Kind::Clean: line(7, 12, 13, 12); line(7, 16, 13, 16); break;
  }
  // Check / partial belong to the index, independently of the change glyph.
  if (staging.isValid() && staging.toInt() == Qt::Checked) {
    line(16, 19, 18, 21); line(18, 21, 22, 17);
  } else if (staging.isValid() && staging.toInt() == Qt::PartiallyChecked) {
    line(16, 20, 22, 20);
  }
  painter->restore();
}
}
