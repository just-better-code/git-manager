#include "ViewDelegate.h"
#include "TreeModel.h"
#include "FileState.h"
#include "FileStatusIcon.h"

#include <QPainter>
#include <QPainterPath>

void ViewDelegate::drawCheck(QPainter *painter, const QStyleOptionViewItem &option,
                             const QRect &rect, Qt::CheckState state) const {
  if (!mDocumentChecks) {
    QItemDelegate::drawCheck(painter, option, rect, state);
    return;
  }

  FileStatusIcon::paint(painter, rect, option,
      FileStatusIcon::kind(option.index.data(TreeModel::StatusRole).toString()), int(state));
}

void ViewDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                         const QModelIndex &index) const {
  QStyleOptionViewItem opt = option;
  opt.index = index;
  drawBackground(painter, opt, index);

  const auto status = mMultiColumn ? QString() : fileStateText(index);
  const int width = status.isEmpty() ? 0 : qMin(option.fontMetrics.horizontalAdvance(status) + 12,
                                               qMax(0, option.rect.width() / 2));
  opt.rect.adjust(0, 0, -width, 0);
  const auto rawStatus = index.data(TreeModel::StatusRole).toString();
  if (mDocumentChecks && index.column() == 0 && !rawStatus.isEmpty() &&
      !index.data(Qt::CheckStateRole).isValid()) {
    const int side = qMin(16, option.rect.height());
    const QRect iconRect(option.rect.left() + 2, option.rect.center().y() - side / 2, side, side);
    FileStatusIcon::paint(painter, iconRect, option, FileStatusIcon::kind(rawStatus));
    opt.rect.adjust(side + 6, 0, 0, 0);
  }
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
  if (mDocumentChecks && index.column() == 0 &&
      !index.data(TreeModel::StatusRole).toString().isEmpty() &&
      !index.data(Qt::CheckStateRole).isValid()) size.rwidth() += 22;
  if (!mMultiColumn) {
    const auto status = fileStateText(index);
    if (!status.isEmpty()) size.rwidth() += option.fontMetrics.horizontalAdvance(status) + 12;
  }
  return size;
}
