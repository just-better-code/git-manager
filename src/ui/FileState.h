// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include "TreeModel.h"
#include <QModelIndex>
#include <QStringList>

inline QString fileStateText(const QModelIndex &index) {
  const auto raw = index.data(TreeModel::StatusRole).toString();
  QStringList words;
  for (const auto code : raw) {
    QString word;
    switch (code.toLatin1()) {
      case 'M': word = QObject::tr("Modified"); break;
      case 'A': word = QObject::tr("Added"); break;
      case 'D': word = QObject::tr("Deleted"); break;
      case 'R': word = QObject::tr("Renamed"); break;
      case 'C': word = QObject::tr("Copied"); break;
      case '!': case 'U': word = QObject::tr("Conflicted"); break;
      case '?': word = QObject::tr("Untracked"); break;
      case 'I': word = QObject::tr("Ignored"); break;
      case 'T': word = QObject::tr("Type changed"); break;
      case 'X': word = QObject::tr("Unreadable"); break;
      case 'a': word = QObject::tr("Assume unchanged"); break;
      case 'S': word = QObject::tr("Skip worktree"); break;
      case '=': case ' ': word = QObject::tr("Unchanged"); break;
      default: word = QObject::tr("Unknown state"); break;
    }
    if (!words.contains(word)) words << word;
  }
  if (words.isEmpty()) return {};
  const auto staged = index.sibling(index.row(), 0).data(Qt::CheckStateRole);
  if (staged.isValid() && !raw.contains('!') && !raw.contains('U') && !raw.contains('?')) {
    if (staged.toInt() == Qt::Checked) words << QObject::tr("Staged");
    else if (staged.toInt() == Qt::PartiallyChecked) words << QObject::tr("Partially staged");
  }
  return words.join(QString::fromUtf8(" · "));
}
