#include "ViewDelegate.h"
#include "TreeModel.h"
#include "FileState.h"

#include <QPainter>
#include <QPainterPath>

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
