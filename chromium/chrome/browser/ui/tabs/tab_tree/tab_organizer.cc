// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_tree/tab_organizer.h"

#include <algorithm>
#include <utility>

namespace tab_tree {

TabOrganizer::TabOrganizer(Delegate& delegate)
    : TabOrganizer(delegate, Options()) {}

TabOrganizer::TabOrganizer(Delegate& delegate, const Options& options)
    : delegate_(delegate), options_(options) {}

TabOrganizer::~TabOrganizer() = default;

void TabOrganizer::OnStripChanged(const TabId& moved) {
  if (!applying_edit_) {
    Sync(moved);
  }
}

std::map<TabId, TabId> TabOrganizer::RestoreTabs(
    const std::map<TabId, TabRecord>& records) {
  const StripSnapshot strip = delegate_->GetStrip();
  std::map<TabId, TabId> new_ids =
      tree_.RestoreTabs(strip, current_panel_, records);
  if (!std::ranges::contains(tree_.panels(), current_panel_)) {
    current_panel_ = tree_.panels()[0];
  }
  const auto active = new_ids.find(strip.active);
  active_ = active == new_ids.end() ? strip.active : active->second;
  Reveal(active_);
  delegate_->OnOrganizationChanged();
  return new_ids;
}

bool TabOrganizer::MoveNode(const NodeId& node,
                            const Destination& destination) {
  return ApplyEdit([&](std::vector<NativeMove>& moves) {
    return tree_.MoveNode(node, destination, moves);
  });
}

bool TabOrganizer::CreateGroup(const GroupId& id,
                               const GroupVisuals& visuals,
                               const std::vector<NodeId>& nodes) {
  return ApplyEdit([&](std::vector<NativeMove>& moves) {
    return tree_.CreateGroup(id, visuals, nodes, moves);
  });
}

bool TabOrganizer::Ungroup(const GroupId& id) {
  return ApplyEdit(
      [&](std::vector<NativeMove>& moves) { return tree_.Ungroup(id, moves); });
}

bool TabOrganizer::SetCollapsed(const NodeId& node, bool collapsed) {
  if (!tree_.Contains(node) ||
      (collapsed && node.is_tab() && !tree_.HasChildren(node.id))) {
    return false;
  }

  if (collapsed && std::ranges::contains(tree_.GetTabs(node), active_) &&
      node != NodeId::Tab(active_)) {
    const std::optional<TabId> next =
        node.is_tab() ? node.id : FindVisibleTabNear(node.id);
    if (!next) {
      return false;
    }
    delegate_->ActivateTab(*next);
  }

  if (node.is_tab()) {
    tree_.SetCollapsed(node, collapsed);
    delegate_->OnOrganizationChanged();
    return true;
  }
  GroupVisuals visuals = tree_.groups().at(node.id).visuals;
  visuals.collapsed = collapsed;
  return SetGroupVisuals(node.id, visuals);
}

bool TabOrganizer::SetTabColor(const TabId& id, std::optional<int> color) {
  if (!tree_.SetTabColor(id, color)) {
    return false;
  }
  delegate_->OnOrganizationChanged();
  return true;
}

bool TabOrganizer::SetGroupVisuals(const GroupId& id,
                                   const GroupVisuals& visuals) {
  if (!tree_.Contains(NodeId::Group(id))) {
    return false;
  }
  if (IsNativeGroup(id)) {
    delegate_->SetGroupVisuals(id, visuals);
    return true;
  }
  tree_.SetGroupVisuals(id, visuals);
  delegate_->OnOrganizationChanged();
  return true;
}

bool TabOrganizer::AddPanel(const PanelId& id, size_t index) {
  if (!tree_.AddPanel(id, index)) {
    return false;
  }
  delegate_->OnOrganizationChanged();
  return true;
}

bool TabOrganizer::RemovePanel(const PanelId& id) {
  const std::vector<PanelId> panels = tree_.panels();
  if (!tree_.RemovePanel(id)) {
    return false;
  }
  if (current_panel_ == id) {
    current_panel_ =
        panels[0] == id ? panels[1] : *(std::ranges::find(panels, id) - 1);
  }
  last_active_.erase(id);
  delegate_->OnOrganizationChanged();
  return true;
}

bool TabOrganizer::SetCurrentPanel(const PanelId& id) {
  if (!std::ranges::contains(tree_.panels(), id)) {
    return false;
  }
  current_panel_ = id;

  const TabTree::Tab* const active = tree_.FindTab(active_);
  if (active && !active->pinned && active->panel != id) {
    std::optional<TabId> next;
    for (const Row& row : GetRows()) {
      if (row.node.is_tab() && (!next || row.node.id == last_active_[id])) {
        next = row.node.id;
      }
    }
    if (next) {
      delegate_->ActivateTab(*next);
    }
  }
  delegate_->OnOrganizationChanged();
  return true;
}

bool TabOrganizer::Close(const NodeId& node) {
  const std::vector<TabId> tabs = GetTabsToClose(node);
  if (tabs.empty()) {
    return false;
  }
  delegate_->CloseTabs(tabs);
  return true;
}

std::vector<TabId> TabOrganizer::GetTabsToClose(const NodeId& node) const {
  if (!node.is_tab()) {
    return tree_.GetTabs(node);
  }
  const TabTree::Tab* const tab = tree_.FindTab(node.id);
  if (!tab) {
    return {};
  }
  if (tab->collapsed &&
      options_.close_collapsed_parent == CloseCollapsedParent::kCloseBranch) {
    return tree_.GetTabs(node);
  }
  return {node.id};
}

template <typename Edit>
bool TabOrganizer::ApplyEdit(const Edit& edit) {
  std::vector<NativeMove> moves;
  if (!edit(moves)) {
    return false;
  }

  applying_edit_ = true;
  for (const NativeMove& move : moves) {
    delegate_->MoveTabs(move);
  }
  applying_edit_ = false;
  // Nothing is left to do here unless the strip didn't do as it was told.
  tree_.Reconcile(delegate_->GetStrip(), current_panel_);
  delegate_->OnOrganizationChanged();
  return true;
}

void TabOrganizer::Sync(const TabId& moved) {
  const TabTree old_tree = tree_;
  const PanelId old_panel = current_panel_;
  const StripSnapshot strip = delegate_->GetStrip();
  tree_.Reconcile(strip, current_panel_, moved);
  UpdateActiveTab(strip.active);
  if (tree_ != old_tree || current_panel_ != old_panel) {
    delegate_->OnOrganizationChanged();
  }
}

void TabOrganizer::UpdateActiveTab(const TabId& active) {
  if (active_ == active) {
    return;
  }
  if (const TabTree::Tab* const old_tab = tree_.FindTab(active_);
      old_tab && !old_tab->pinned) {
    last_active_[old_tab->panel] = active_;
  }
  active_ = active;
  Reveal(active);
}

void TabOrganizer::Reveal(const TabId& id) {
  const TabTree::Tab* const tab = tree_.FindTab(id);
  if (!tab || tab->pinned) {
    return;
  }

  current_panel_ = tab->panel;
  for (const NodeId& ancestor : tree_.GetCollapsedAncestors(id)) {
    if (!ancestor.is_tab() && IsNativeGroup(ancestor.id)) {
      GroupVisuals visuals = tree_.groups().at(ancestor.id).visuals;
      visuals.collapsed = false;
      delegate_->SetGroupVisuals(ancestor.id, visuals);
    } else {
      tree_.SetCollapsed(ancestor, false);
    }
  }
}

bool TabOrganizer::IsNativeGroup(const GroupId& id) const {
  return tree_.groups().at(id).parent.empty();
}

std::optional<TabId> TabOrganizer::FindVisibleTabNear(
    const GroupId& group) const {
  const std::vector<TabId> inside = tree_.GetTabs(NodeId::Group(group));
  const std::vector<TabId> tabs =
      tree_.GetPanelTabs(tree_.FindTab(inside.front())->panel);
  const auto is_visible = [&](const TabId& id) {
    return tree_.GetCollapsedAncestors(id).empty();
  };

  const auto begin = std::ranges::find(tabs, inside.front());
  const auto end = begin + inside.size();
  if (const auto next = std::find_if(end, tabs.end(), is_visible);
      next != tabs.end()) {
    return *next;
  }
  const auto previous =
      std::find_if(std::reverse_iterator(begin), tabs.rend(), is_visible);
  return previous == tabs.rend() ? std::nullopt : std::optional(*previous);
}

}  // namespace tab_tree
