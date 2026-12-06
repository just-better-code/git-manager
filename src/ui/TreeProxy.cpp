//
//          Copyright (c) 2016, Scientific Toolworks, Inc.
//
// This software is licensed under the MIT License. The LICENSE.md file
// describes the conditions under which this software may be distributed.
//
// Author: Jason Haslam
//

#include "TreeProxy.h"
#include "DiffTreeModel.h"
#include "conf/Settings.h"
#include "git/Blob.h"
#include "git/Diff.h"
#include "git/RevWalk.h"
#include "git/Submodule.h"
#include <QStringBuilder>
#include <QUrl>

namespace {

const QString kLinkFmt = "<a href='%1'>%2</a>";

} // namespace

TreeProxy::TreeProxy(bool staged, QAbstractItemModel *model, QObject *parent)
    : QSortFilterProxyModel(parent), mStaged(staged) {
  setSourceModel(model);
}

TreeProxy::~TreeProxy() {}

bool TreeProxy::setData(const QModelIndex &index, const QVariant &value,
                        int role, bool ignoreIndexChanges) {
  if (!sourceModel()) return false;
  QModelIndex sourceIndex = mapToSource(index);
  if (index.isValid() && !sourceIndex.isValid())
    return false;

  return static_cast<DiffTreeModel *>(sourceModel())
      ->setData(sourceIndex, value, role, ignoreIndexChanges);
}

void TreeProxy::setFileFilters(bool unchanged, bool unversioned, bool ignored,
                                bool assumed, bool skipped, bool recursive) {
  mUnchanged = unchanged; mUnversioned = unversioned; mIgnored = ignored;
  mAssumed = assumed; mSkipped = skipped; mRecursive = recursive;
  invalidate();
}

bool TreeProxy::filterAcceptsRow(int source_row,
                                 const QModelIndex &source_parent) const {
  if (!sourceModel()) return false;
  QModelIndex index = sourceModel()->index(source_row, 0, source_parent);
  if (!index.isValid())
    return false;

  if (!QSortFilterProxyModel::filterAcceptsRow(source_row, source_parent)) {
    // EditRole stays the destination path for file actions. A rename's
    // displayed old → new identity additionally makes its source searchable.
    const auto patchIndex = index.data(DiffTreeModel::PatchIndexRole).toInt();
    const auto status = index.data(DiffTreeModel::StatusRole).toString();
    if (patchIndex < 0 || !status.contains('R') ||
        !filterRegularExpression().match(index.data(Qt::DisplayRole).toString()).hasMatch())
      return false;
  }

  auto model = static_cast<DiffTreeModel *>(sourceModel());
  if (model->hasChildren(index)) return false; // ancestors are accepted recursively
  if (model->isWorkingTree()) {
    const auto path = index.data(Qt::EditRole).toString();
    if (!mRecursive && path.contains('/')) return false;
    // A name lookup can reach any known matching file without changing the
    // user's state toggles. Directory scope and index membership stay intact.
    if (filterRegularExpression().pattern().isEmpty()) {
      const int category = index.data(DiffTreeModel::CategoryRole).toInt();
      if (category == DiffTreeModel::Unversioned && !mUnversioned) return false;
      if (category == DiffTreeModel::Unchanged && !mUnchanged) return false;
      if (category == DiffTreeModel::Ignored && !mIgnored) return false;
      if (category == DiffTreeModel::IndexFlagged &&
          !(mAssumed && index.data(DiffTreeModel::AssumeUnchangedRole).toBool()) &&
          !(mSkipped && index.data(DiffTreeModel::SkipWorktreeRole).toBool())) return false;
    }
  }

  if (!mFilter)
    return true;

  // This is anymore needed, because only the diff tree is checked and so every
  // file is modified or was added
  //    QString status = sourceModel()->data(index,
  //    DiffTreeModel::StatusRole).toString();
  //	QRegExp regexp(".*[AM?].*");
  //	if (!status.contains(regexp))
  //		return false; // if the file/folder was not modified/added ...
  // don't show it in the tree view

  Qt::CheckState state = static_cast<Qt::CheckState>(
      sourceModel()->data(index, Qt::CheckStateRole).toInt());
  if (mStaged && state == Qt::CheckState::Unchecked)
    return false;
  else if (!mStaged && state == Qt::CheckState::Checked)
    return false;

  return true;
}
