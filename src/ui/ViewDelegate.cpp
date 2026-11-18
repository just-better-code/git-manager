#include "ViewDelegate.h"
#include "TreeModel.h"
#include "FileState.h"

#include <QPainter>
#include <QPainterPath>

void ViewDelegate::drawCheck(QPainter *painter, const QStyleOptionViewItem &option,
                             const QRect &rect, Qt::CheckState state) const {
  if (!mDocumentChecks) {
    QItemDelegate::drawCheck(painter, option, rect, state);
    return;
  }

  QColor color = state == Qt::Checked ? option.palette.color(QPalette::Text)
                                      : QColor(218, 157, 0);
  if (option.state & QStyle::State_Selected)
    color = option.palette.color(QPalette::HighlightedText);
  if (!(option.state & QStyle::State_Enabled))
    color = option.palette.color(QPalette::Disabled, QPalette::Text);

  painter->save();
  painter->setRenderHint(QPainter::Antialiasing);
  const qreal side = qMin(rect.width(), rect.height());
  painter->translate(rect.center().x() - side / 2, rect.center().y() - side / 2);
  painter->scale(side / 24, side / 24);
  painter->setPen(QPen(color, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter->setBrush(Qt::NoBrush);
  QPainterPath document;
  document.moveTo(6, 22);
  document.cubicTo(4.9, 22, 4, 21.1, 4, 20);
  document.lineTo(4, 4);
  document.cubicTo(4, 2.9, 4.9, 2, 6, 2);
  document.lineTo(14, 2);
  document.cubicTo(14.64, 2, 15.25, 2.25, 15.7, 2.7);
  document.lineTo(19.3, 6.3);
  document.cubicTo(19.75, 6.75, 20, 7.36, 20, 8);
  document.lineTo(20, 20);
  document.cubicTo(20, 21.1, 19.1, 22, 18, 22);
  document.closeSubpath();
  painter->drawPath(document);
  QPainterPath fold(QPointF(14, 2));
  fold.lineTo(14, 7);
  fold.cubicTo(14, 7.55, 14.45, 8, 15, 8);
  fold.lineTo(20, 8);
  painter->drawPath(fold);
  if (state == Qt::Checked) {
    QPainterPath check(QPointF(9, 15));
    check.lineTo(11, 17);
    check.lineTo(15, 13);
    painter->drawPath(check);
  } else if (state == Qt::PartiallyChecked) {
    painter->drawLine(QPointF(9, 15), QPointF(15, 15));
  }
  painter->restore();
}

void ViewDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                         const QModelIndex &index) const {
  QStyleOptionViewItem opt = option;
  drawBackground(painter, opt, index);

  const auto status = mMultiColumn ? QString() : fileStateText(index);
  const int width = status.isEmpty() ? 0 : qMin(option.fontMetrics.horizontalAdvance(status) + 12,
                                               qMax(0, option.rect.width() / 2));
  opt.rect.adjust(0, 0, -width, 0);
  QItemDelegate::paint(painter, opt, index);
  if (width) {
    auto state = option;
    state.displayAlignment = Qt::AlignRight | Qt::AlignVCenter;
    drawDisplay(painter, state, QRect(option.rect.right() - width + 1, option.rect.top(), width - 4, option.rect.height()), status);
  }
}

QSize ViewDelegate::sizeHint(const QStyleOptionViewItem &option,
                             const QModelIndex &index) const {
  // Increase spacing.
  QSize size = QItemDelegate::sizeHint(option, index);
  size.setHeight(qMax(size.height(), option.fontMetrics.height() + 4));
  if (!mMultiColumn) {
    const auto status = fileStateText(index);
    if (!status.isEmpty()) size.rwidth() += option.fontMetrics.horizontalAdvance(status) + 12;
  }
  return size;
}
