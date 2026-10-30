//
//          Copyright (c) 2017, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "ReferenceWidget.h"
#include "ExpandButton.h"
#include "ConfigKeys.h"
#include "git/Config.h"
#include "git/Reference.h"
#include "git/Repository.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QVBoxLayout>

namespace {

const QString kBoldFmt = "<b>%1</b>";
const QString kNameFmt = "<span style='color: %1'>%2:</span> %3";
const QString kLinkFmt =
    "<a href='ref' style='color: %1; text-decoration: none'>%2</a>";

QModelIndex findReference(QAbstractItemModel *model,
                          const git::Reference &ref) {
  // Match by name.
  QModelIndexList indexes = model->match(
      model->index(0, 0), ReferenceView::QualifiedNameRole, ref.qualifiedName(), 1,
      Qt::MatchFixedString | Qt::MatchCaseSensitive | Qt::MatchRecursive);
  return !indexes.isEmpty() ? indexes.first() : QModelIndex();
}

class Label : public QLabel {
public:
  Label(QAbstractButton *button, QWidget *parent = nullptr)
      : QLabel(parent), mButton(button) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  }

protected:
  void mouseMoveEvent(QMouseEvent *event) override {
    QLabel::mouseMoveEvent(event);

    if (!(event->buttons() & Qt::LeftButton) ||
        cursor().shape() == Qt::PointingHandCursor)
      return;

    bool down = mButton->isDown();
    if (rect().contains(event->pos()) != down)
      mButton->setDown(!down);
  }

  void mousePressEvent(QMouseEvent *event) override {
    QLabel::mousePressEvent(event);

    if (event->button() != Qt::LeftButton ||
        cursor().shape() == Qt::PointingHandCursor)
      return;

    mButton->setDown(true);
  }

  void mouseReleaseEvent(QMouseEvent *event) override {
    QLabel::mouseReleaseEvent(event);

    if (event->button() != Qt::LeftButton ||
        cursor().shape() == Qt::PointingHandCursor)
      return;

    if (mButton->isDown())
      mButton->click();
    mButton->setDown(false);
  }

private:
  QAbstractButton *mButton;
};

class SelectionModel : public QItemSelectionModel {
public:
  SelectionModel(QAbstractItemModel *model, const git::Repository &repo)
      : QItemSelectionModel(model), mRepo(repo) {}

  void setPersistent(bool persistent) { mPersistent = persistent; }

  void setCurrentIndex(const QModelIndex &index,
                       QItemSelectionModel::SelectionFlags command) override {
    QModelIndex current = index;
    git::Reference head = mRepo.head();
    bool all = mRepo.appConfig().value<bool>(ConfigKeys::kRefsKey, true);
    git::Reference ref = index.data(Qt::UserRole).value<git::Reference>();
    if (!mPersistent && all && ref && !ref.isHead() && !ref.isStash() && head.isValid() && !index.data(ReferenceView::SubtreeRecordRole).isValid())
      current = findReference(model(), head);

    QItemSelectionModel::setCurrentIndex(current, command);
  }

private:
  git::Repository mRepo;
  bool mPersistent = false;
};

} // namespace

void ReferenceWidget::offerMissingUpstreamCleanup(const QString &remote, const QStringList &advertised, bool advertisementKnown) {
  if (mPersistent) mView->offerMissingUpstreamCleanup(remote, advertised, advertisementKnown);
}

void ReferenceWidget::setPersistent(bool persistent) {
  mPersistent = persistent;
  static_cast<SelectionModel *>(mView->selectionModel())->setPersistent(persistent);
  mView->setHierarchical(persistent);
  mView->setMaximumHeight(persistent ? QWIDGETSIZE_MAX : 200);
  mView->setSizePolicy(QSizePolicy::Preferred,
                       persistent ? QSizePolicy::Expanding : QSizePolicy::Fixed);
  if (auto button = findChild<ExpandButton *>()) {
    button->setChecked(persistent);
    button->setVisible(!persistent);
    button->setEnabled(!persistent);
  }
  mView->setVisible(persistent);
}

ReferenceWidget::ReferenceWidget(const git::Repository &repo,
                                 ReferenceView::Kinds kinds, QWidget *parent)
    : QFrame(parent), mRepo(repo) {
  setStyleSheet("ReferenceWidget {"
                "  border: 1px solid palette(shadow)"
                "}"
                "ReferenceWidget QToolButton {"
                "  border: none;"
                "  border-left: 1px solid palette(shadow)"
                "}"
                "ReferenceWidget QLabel {"
                "  padding-left: 4px;"
                "  background: palette(base)"
                "}"
                "ReferenceWidget QTreeView {"
                "  border: none"
                "}");

  ExpandButton *button = new ExpandButton(this);
  mLabel = new Label(button, this);
  connect(mLabel, &QLabel::linkActivated,
          [this] { emit referenceSelected(currentReference()); });

  QHBoxLayout *header = new QHBoxLayout;
  header->addWidget(mLabel);
  header->addWidget(button);

  mView = new ReferenceView(repo, kinds, false, this);
  mView->setSelectionModel(new SelectionModel(mView->model(), repo));
  connect(mView, &ReferenceView::subtreeOperationRequested, this, &ReferenceWidget::subtreeOperationRequested);
  connect(mView, &ReferenceView::subtreeRootsChanged, this, &ReferenceWidget::subtreeRootsChanged);

  // Close the drop-down list of branches if it has just been checked out.
  connect(mView, &ReferenceView::checkedOut, this, [this, button] {
    if (!mPersistent && mView->isVisible()) button->click();
  });

  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addLayout(header);
  layout->addWidget(mView);

  // Start hidden.
  mView->setVisible(false);
  connect(button, &ExpandButton::toggled, mView, &ReferenceView::setVisible);

  // Handle selection change.
  QItemSelectionModel *selection = mView->selectionModel();
  connect(selection, &QItemSelectionModel::currentChanged, this, [this] {
    if (!mSpontaneous)
      return;

    if (auto stash = currentStash(); stash.isValid()) {
      mLabel->setText(mView->currentIndex().data().toString().toHtmlEscaped());
      emit stashSelected(stash);
      if (mView->isVisible()) mView->setFocus();
      return;
    }
    if (const auto subtree = currentSubtree(); !subtree.prefix.isEmpty()) {
      mLabel->setText(mView->currentIndex().data().toString().toHtmlEscaped());
      if (!mView->currentReference().isValid()) { emit subtreeSelected(subtree); return; }
    }
    emit referenceChanged(currentReference());
    if (mView->isVisible())
      mView->setFocus();
  });

  connect(mView, &ReferenceView::clicked, this, [this](const QModelIndex &index) {
    if (auto stash = index.data(ReferenceView::StashCommitRole).value<git::Commit>(); stash.isValid()) {
      emit stashSelected(stash);
      if (mView->isVisible()) mView->setFocus();
      return;
    }
    if (const auto subtree = index.data(ReferenceView::SubtreeRecordRole).value<git::SubtreeWorkflow::Record>(); !subtree.prefix.isEmpty()) {
      if (!index.data(Qt::UserRole).isValid()) { emit subtreeSelected(subtree); return; }
    }
    const auto ref = index.data(Qt::UserRole).value<git::Reference>();
    if (ref.isValid()) emit referenceSelected(ref);
  });

  // Handle model reset.
  QAbstractItemModel *model = mView->model();
  connect(model, &QAbstractItemModel::modelAboutToBeReset,
          this, [this] {
            mStoredRef = mView->currentReference();
            mStoredStashId = mView->currentIndex().data(ReferenceView::StashIdRole).toString();
            mStoredSubtreePrefix = mView->currentIndex().data(ReferenceView::SubtreePrefixRole).toString();
            mSpontaneous = false;
          });

  connect(model, &QAbstractItemModel::modelReset, this, [this] {
    // Try to restore the previous selection.
    if (!mStoredStashId.isEmpty()) {
      const auto indexes = mView->model()->match(mView->model()->index(0, 0),
          ReferenceView::StashIdRole, mStoredStashId, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (!indexes.isEmpty()) {
        mSpontaneous = false;
        mView->setCurrentIndex(indexes.first());
        mSpontaneous = true;
        mLabel->setText(indexes.first().data().toString().toHtmlEscaped());
        return;
      }
      mStoredRef = mRepo.head();
    }
    if (mStoredRef.isValid()) {
      // Restoring navigation metadata is not a new repository selection.
      select(mStoredRef, true);
    }

    if (!mStoredSubtreePrefix.isEmpty() && !mView->currentIndex().isValid()) {
      const auto indexes = mView->model()->match(mView->model()->index(0, 0),
          ReferenceView::SubtreePrefixRole, mStoredSubtreePrefix, 1, Qt::MatchFixedString | Qt::MatchRecursive);
      if (!indexes.isEmpty()) {
        mView->setCurrentIndex(indexes.first()); mSpontaneous = true;
        mLabel->setText(indexes.first().data().toString().toHtmlEscaped());
        return;
      }
    }

    if (!mView->currentIndex().isValid())
      select(mRepo.head(), true);
    mSpontaneous = true;
    if (!mStoredStashId.isEmpty()) emit referenceChanged(currentReference());
  });
}

/*!
 * \brief ReferenceWidget::updateReference
 * Update Label
 * \param ref
 */
void ReferenceWidget::updateLabel(const git::Reference &ref) {
  if (!ref.isValid()) {
    mLabel->setText(QString());
    return;
  }

  QPalette palette = this->palette();
  QString enabled = palette.color(QPalette::Text).name();
  QString disabled = palette.color(QPalette::BrightText).name();

  QString kind = ReferenceView::kindString(ref);
  QString link = kLinkFmt.arg(enabled, ref.name());
  QString name = ref.isHead() ? kBoldFmt.arg(link) : link;
  mLabel->setText(kind.isEmpty() ? name : kNameFmt.arg(disabled, kind, name));
}

git::Reference ReferenceWidget::currentReference() const {
  git::Reference ref = mView->currentReference();
  bool all = mRepo.appConfig().value<bool>(ConfigKeys::kRefsKey, true);
  return (!all || (ref.isValid() && ref.isStash())) ? ref : mRepo.head();
}

git::Commit ReferenceWidget::currentStash() const {
  return mView->currentIndex().data(ReferenceView::StashCommitRole).value<git::Commit>();
}

git::SubtreeWorkflow::Record ReferenceWidget::currentSubtree() const {
  return mView->currentIndex().data(ReferenceView::SubtreeRecordRole).value<git::SubtreeWorkflow::Record>();
}

/*!
 * \brief ReferenceWidget::select
 * \param ref
 * \param suppress
 */
void ReferenceWidget::select(const git::Reference &ref, bool suppress) {
  if (!ref.isValid()) {
    updateLabel(ref);
    if (!suppress)
      emit referenceChanged(git::Reference());
    return;
  }

  QModelIndex index = findReference(mView->model(), ref);
  if (!index.isValid())
    return;

  if (index == mView->currentIndex()) {
    updateLabel(ref);
    if (!suppress)
      emit referenceChanged(ref);
    return;
  }

  if (!mPersistent) mView->setRootIndex(index.parent());
  else if (mView->rootIndex().isValid()) mView->setRootIndex(QModelIndex());
  if (mPersistent)
    for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
      mView->expand(parent);
  mView->setCurrentIndex(index);
  mView->resetTabIndex();
}
