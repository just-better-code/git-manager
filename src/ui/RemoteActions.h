// Copyright (c) 2026 Git Manager contributors. MIT License.
#pragma once
#include <functional>
class QWidget;
class QMenu;
class RepoView;

namespace RemoteActions {
using Provider = std::function<RepoView *()>;
QMenu *fetchMenu(QWidget *parent, const Provider &provider);
QMenu *syncMenu(QWidget *parent, const Provider &provider);
QMenu *applyStashMenu(QWidget *parent, const Provider &provider);
bool pushFirst();
void applyLatestStash(RepoView *view);
}
