#ifndef VIEWDELEGATE_H
#define VIEWDELEGATE_H

#include <QItemDelegate>

/*!
 * \brief The ViewDelegate class
 * Delegate used by TreeView to display readable file states.
 */
class ViewDelegate : public QItemDelegate {
public:
  ViewDelegate(QObject *parent, bool multiColumn = false)
      : QItemDelegate(parent), mMultiColumn(multiColumn) {}

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override;

  QSize sizeHint(const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;

private:
  bool mMultiColumn = false;
};

#endif // VIEWDELEGATE_H
