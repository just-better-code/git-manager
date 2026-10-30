//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//          Copyright (c) 2022, Gittyup Contributors
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Martin Marmsoler
//

#ifndef REFERENCEMODEL_H
#define REFERENCEMODEL_H

#include <QAbstractItemModel>
#include <QFutureWatcher>
#include <QHash>
#include <atomic>
#include <memory>
#include "ReferenceView.h"
#include "git/Reference.h"
#include "git/BranchCleanup.h"

class ReferenceModel : public QAbstractItemModel {
  Q_OBJECT

public:
  enum ReferenceType {
    COMBOBOX_HEADER = 0,
    Branches = 1,
    Remotes = 2,
    Tags = 3
  };

  struct ReferenceList {
    QString name;
    QList<git::Reference> refs;
    ReferenceType type;
  };

  ReferenceModel(const git::Repository &repo, ReferenceView::Kinds kinds,
                 QObject *parent = nullptr);
  ~ReferenceModel() override;
  int referenceTypeToIndex(ReferenceType t) const;
  int indexToReferenceType(int index) const;
  void setCommit(const git::Commit &commit);
  void setHierarchical(bool enabled);
  void update();
  void setConfirmedMissingUpstreams(const QList<git::MissingUpstreamBranch> &branches);
  QModelIndex firstRemote();
  QModelIndex firstBranch();
  QModelIndex firstTag();
  QModelIndex index(int row, int column,
                    const QModelIndex &parent = QModelIndex()) const override;
  QModelIndex parent(const QModelIndex &index) const override;
  int rowCount(const QModelIndex &parent = QModelIndex()) const override;
  int columnCount(const QModelIndex &parent = QModelIndex()) const override;
  QVariant data(const QModelIndex &index,
                int role = Qt::DisplayRole) const override;
  QVariant headerData(int section, Qt::Orientation orientation,
                      int role = Qt::DisplayRole) const override;
  Qt::ItemFlags flags(const QModelIndex &index) const override;

signals:
  void subtreeRootsChanged(const QSet<QString> &roots);

private:
  struct Node {
    QString text, path, icon, tooltip;
    QString trackingKey, objectId;
    git::Reference ref;
    git::Commit stash;
    git::SubtreeWorkflow::Record subtree;
    bool subtreeNode = false;
    int stashIndex = -1;
    Node *parent = nullptr;
    QList<QSharedPointer<Node>> children;
  };
  struct Tracking {
    QString objectId, upstream, label, state;
    quint64 ahead = 0, behind = 0;
  };
  struct TrackingResult { QHash<QString, Tracking> branches; QString error; };
  static TrackingResult readTracking(const QString &root, const std::shared_ptr<std::atomic_bool> &cancel,
      const QList<git::MissingUpstreamBranch> &confirmedMissing);
  void requestTracking();
  void trackingFinished();
  void requestSubtrees();
  void subtreesFinished();
  git::SubtreeWorkflow::Record subtreeForRef(const git::Reference &ref) const;
  QString trackingText(const Node *node, bool tooltip) const;
  void buildHierarchy();
  QModelIndex nodeIndex(Node *node) const;
  QModelIndex firstHierarchicalReference(ReferenceType type) const;
  bool mHierarchical = false;
  bool mWantHierarchy = false;
  QSharedPointer<Node> mRoot;
  git::Repository mRepo;
  ReferenceView::Kinds mKinds;
  QList<ReferenceList> mRefs;
  git::Commit mCommit;
  QHash<QString, Tracking> mTracking;
  QList<git::MissingUpstreamBranch> mConfirmedMissing;
  QFutureWatcher<TrackingResult> mTrackingWatcher;
  std::shared_ptr<std::atomic_bool> mTrackingCancel;
  quint64 mTrackingGeneration = 0, mRunningTrackingGeneration = 0;
  bool mTrackingLoading = false;
  bool mTrackingTaskActive = false;
  QString mTrackingError;
  git::SubtreeDiscovery::Result mSubtrees;
  QFutureWatcher<git::SubtreeDiscovery::Result> mSubtreeWatcher;
  std::shared_ptr<std::atomic_bool> mSubtreeCancel;
  quint64 mSubtreeGeneration = 0, mRunningSubtreeGeneration = 0;
  bool mSubtreeTaskActive = false, mSubtreeLoading = false;
};

#endif // REFERENCEMODEL_H
