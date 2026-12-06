//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#ifndef REFERENCEVIEW_H
#define REFERENCEVIEW_H

#include <QTreeView>
#include <QSet>
#include "git/Commit.h"
#include "git/SubtreeDiscovery.h"
#include "git/Repository.h"

namespace git {
class Reference;
class Repository;
} // namespace git

class QAbstractItemModel;

class ReferenceView : public QTreeView {
  Q_OBJECT

public:
  enum Role { QualifiedNameRole = Qt::UserRole + 1, StashCommitRole, StashIdRole,
              SubtreeRecordRole, SubtreePrefixRole, FilterTextRole, AlertTrackingRole };
  enum Kind {
    InvalidRef = 0x1, // invalid element
    DetachedHead = 0x2,
    LocalBranches = 0x4,
    RemoteBranches = 0x8,
    Tags = 0x10,
    Stash = 0x20,
    ExcludeHead = 0x40,
    AllRefs = DetachedHead | LocalBranches | RemoteBranches | Tags | Stash
  };

  Q_DECLARE_FLAGS(Kinds, Kind);

  ReferenceView(const git::Repository &repo, Kinds kinds = AllRefs,
                bool popup = false, QWidget *parent = nullptr);
  ~ReferenceView() override;

  bool isPopup() const { return mPopup; }
  void resetTabIndex();

  git::Reference currentReference() const;
  QModelIndex firstBranch();
  QModelIndex firstTag();
  QModelIndex firstRemote();

  bool eventFilter(QObject *watched, QEvent *event) override;

  static QString kindString(const git::Reference &ref);

  void setCommit(const git::Commit &commit);
  void setHierarchical(bool enabled);
  void offerMissingUpstreamCleanup(const QString &remote, const QStringList &advertised = {}, bool advertisementKnown = false);

signals:
  void checkedOut();
  void subtreeOperationRequested(git::SubtreeWorkflow::Action action, const git::SubtreeWorkflow::Record &record);
  void subtreeRootsChanged(const QSet<QString> &roots);

protected:
  void showEvent(QShowEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;

  void checkout(git::Reference &ref);

private:
  void showContextMenu(const QModelIndex &index, const QPoint &globalPos, const QString &requestedAction = {});
  void promptToDeleteBranch(const git::Reference &ref);
  void restoreExpansion();
  bool mPopup;
  bool mHierarchical = false;
  bool mRestoringExpansion = false;
  QSet<QString> mCollapsedPaths;
  QAbstractItemModel *mSource;
  git::Repository mRepo;
  QString mRestoreSelectionRef, mRestoreSelectionStash, mRestoreSelectionSubtree;
  QList<QMetaObject::Connection> mDerivedConnections;
  QString mLastCleanupReview;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(ReferenceView::Kinds);

#endif
