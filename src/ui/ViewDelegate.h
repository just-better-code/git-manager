#ifndef VIEWDELEGATE_H
#define VIEWDELEGATE_H

#include <QItemDelegate>

/*!
 * \brief The ViewDelegate class
 * Delegate used by TreeView to display readable file states.
 */
class ViewDelegate : public QItemDelegate {
public:
  ViewDelegate(QObject *parent, bool multiColumn = false, bool documentChecks = false)
      : QItemDelegate(parent), mMultiColumn(multiColumn), mDocumentChecks(documentChecks) {}

  void paint(QPainter *painter, const QStyleOptionViewItem &option,
             const QModelIndex &index) const override;

  QSize sizeHint(const QStyleOptionViewItem &option,
                 const QModelIndex &index) const override;

protected:
  void drawCheck(QPainter *painter, const QStyleOptionViewItem &option,
                 const QRect &rect, Qt::CheckState state) const override;

private:
  bool mMultiColumn = false;
  bool mDocumentChecks = false;
};

#endif // VIEWDELEGATE_H
