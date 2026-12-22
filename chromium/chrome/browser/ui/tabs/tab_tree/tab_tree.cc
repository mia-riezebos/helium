// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"

#include <algorithm>
#include <utility>

namespace tab_tree {

namespace {

// The nodes that are open at a position in the strip: groups from the outside
// in, followed by tabs from the top down.
using OpenNodes = std::vector<NodeId>;

// How to place the next tab: keep the first `keep` open nodes, then open
// `groups`.
struct Placement {
  size_t keep = 0;
  std::vector<GroupId> groups;
};

// Returns the longest run of `values` that's in increasing order, as indices.
std::vector<size_t> LongestIncreasingSubsequence(
    const std::vector<size_t>& values) {
  // `tails[n]` ends the best run of length n + 1.
  std::vector<size_t> tails;
  std::vector<std::optional<size_t>> previous(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    const auto it = std::lower_bound(
        tails.begin(), tails.end(), values[i],
        [&](size_t tail, size_t value) { return values[tail] < value; });
    if (it != tails.begin()) {
      previous[i] = *(it - 1);
    }
    if (it == tails.end()) {
      tails.push_back(i);
    } else {
      *it = i;
    }
  }

  std::vector<size_t> result;
  std::optional<size_t> i;
  if (!tails.empty()) {
    i = tails.back();
  }
  while (i) {
    result.push_back(*i);
    i = previous[*i];
  }
  std::reverse(result.begin(), result.end());
  return result;
}

}  // namespace

TabTree::TabTree() = default;
TabTree::TabTree(const TabTree&) = default;
TabTree& TabTree::operator=(const TabTree&) = default;
TabTree::~TabTree() = default;

const TabTree::Tab* TabTree::FindTab(const TabId& id) const {
  const std::optional<size_t> index = FindIndex(id);
  return index ? &tabs_[*index] : nullptr;
}

bool TabTree::Contains(const NodeId& node) const {
  return node.is_tab() ? FindIndex(node.id).has_value()
                       : groups_.contains(node.id);
}

bool TabTree::HasChildren(const TabId& id) const {
  return !id.empty() && std::ranges::contains(tabs_, id, &Tab::parent);
}

std::vector<TabId> TabTree::GetTabs(const NodeId& node) const {
  std::vector<TabId> result;
  if (!node.is_tab()) {
    for (const Tab& tab : tabs_) {
      if (IsInGroup(tab.group, node.id)) {
        result.push_back(tab.id);
      }
    }
    return result;
  }

  const Tab* const root = FindTab(node.id);
  if (!root) {
    return result;
  }
  result.push_back(root->id);
  for (size_t i = *FindIndex(node.id) + 1;
       i < tabs_.size() && IsAncestorTab(*root, tabs_[i]); ++i) {
    result.push_back(tabs_[i].id);
  }
  return result;
}

std::vector<TabId> TabTree::GetPanelTabs(const PanelId& panel) const {
  std::vector<TabId> result;
  for (const Tab& tab : tabs_) {
    if (!tab.pinned && tab.panel == panel) {
      result.push_back(tab.id);
    }
  }
  return result;
}

std::vector<GroupId> TabTree::GetGroupPath(const TabId& id) const {
  std::vector<GroupId> path;
  const Tab* const tab = FindTab(id);
  for (GroupId group = tab ? tab->group : GroupId(); !group.empty();
       group = groups_.at(group).parent) {
    path.push_back(group);
  }
  std::reverse(path.begin(), path.end());
  return path;
}

std::vector<Row> TabTree::GetRows(const PanelId& panel) const {
  std::vector<Row> rows;
  std::vector<GroupId> open_groups;
  // Indexed by the depth inside the innermost group.
  std::vector<TabId> open_tabs;
  // The row of the outermost collapsed ancestor, and that ancestor's depth.
  std::optional<std::pair<size_t, int>> hidden_by;

  const auto add = [&](Row row) {
    if (hidden_by && row.depth <= hidden_by->second) {
      hidden_by.reset();
    }
    if (hidden_by) {
      rows[hidden_by->first].hidden_tabs += row.node.is_tab() ? 1 : 0;
      return;
    }
    if (row.collapsed) {
      hidden_by = {rows.size(), row.depth};
    }
    rows.push_back(std::move(row));
  };

  for (const Tab& tab : tabs_) {
    if (tab.pinned || tab.panel != panel) {
      continue;
    }

    const std::vector<GroupId> path = GetGroupPath(tab.id);
    if (path != open_groups) {
      const size_t common =
          std::ranges::mismatch(path, open_groups).in1 - path.begin();
      open_tabs.clear();
      for (size_t i = common; i < path.size(); ++i) {
        const GroupVisuals& visuals = groups_.at(path[i]).visuals;
        add({.node = NodeId::Group(path[i]),
             .depth = static_cast<int>(i),
             .collapsed = visuals.collapsed,
             .color = visuals.color});
      }
      open_groups = path;
    }

    while (!open_tabs.empty() && open_tabs.back() != tab.parent) {
      open_tabs.pop_back();
    }
    std::optional<int> color = tab.color;
    if (!color && !path.empty()) {
      color = groups_.at(path.back()).visuals.color;
    }
    add({.node = NodeId::Tab(tab.id),
         .depth = static_cast<int>(path.size() + open_tabs.size()),
         .collapsed = tab.collapsed && HasChildren(tab.id),
         .color = color});
    open_tabs.push_back(tab.id);
  }
  return rows;
}

std::vector<NodeId> TabTree::GetCollapsedAncestors(const TabId& id) const {
  std::vector<NodeId> result;
  const Tab* const tab = FindTab(id);
  if (!tab) {
    return result;
  }

  for (const Tab* parent = FindTab(tab->parent); parent;
       parent = FindTab(parent->parent)) {
    if (parent->collapsed) {
      result.push_back(NodeId::Tab(parent->id));
    }
  }
  for (GroupId group = tab->group; !group.empty();
       group = groups_.at(group).parent) {
    if (groups_.at(group).visuals.collapsed) {
      result.push_back(NodeId::Group(group));
    }
  }
  std::reverse(result.begin(), result.end());
  return result;
}

TabRecord TabTree::GetRecord(const TabId& id) const {
  TabRecord record;
  const Tab* const tab = FindTab(id);
  if (!tab) {
    return record;
  }

  record.id = tab->id;
  record.parent = tab->parent;
  record.panel = tab->panel;
  record.color = tab->color;
  record.collapsed = tab->collapsed;
  const std::vector<GroupId> path = GetGroupPath(id);
  for (size_t i = 1; i < path.size(); ++i) {
    record.nested_groups.push_back({path[i], groups_.at(path[i]).visuals});
  }
  return record;
}

void TabTree::Reconcile(const StripSnapshot& strip,
                        const PanelId& current_panel,
                        const TabId& moved) {
  ReconcileImpl(strip, current_panel, FindMovedTabs(strip, moved));
}

std::map<TabId, TabId> TabTree::RestoreTabs(
    const StripSnapshot& strip,
    const PanelId& current_panel,
    const std::map<TabId, TabRecord>& records) {
  ReconcileImpl(strip, current_panel, FindMovedTabs(strip, TabId()));

  StripSnapshot renamed = strip;
  std::map<TabId, TabId> new_ids;
  std::set<TabId> restored;
  for (size_t i = 0; i < tabs_.size(); ++i) {
    const TabId old_id = tabs_[i].id;
    const auto record = records.find(old_id);
    if (record == records.end()) {
      continue;
    }
    TabId new_id = record->second.id;
    if (new_id.empty() || FindIndex(new_id)) {
      new_id = old_id;
    }
    for (Tab& tab : tabs_) {
      if (tab.parent == old_id) {
        tab.parent = new_id;
      }
    }
    tabs_[i].id = new_id;
    renamed.tabs[i].id = new_id;
    if (renamed.active == old_id) {
      renamed.active = new_id;
    }
    new_ids.emplace(old_id, new_id);
    restored.insert(new_id);
  }

  // Panels are only saved with their tabs, which are in the order of the
  // panels.
  const size_t old_panel_count = panels_.size();
  for (const StripTab& tab : strip.tabs) {
    const auto record = records.find(tab.id);
    if (!tab.pinned && record != records.end() &&
        !record->second.panel.empty() &&
        !std::ranges::contains(panels_, record->second.panel)) {
      panels_.push_back(record->second.panel);
    }
  }

  for (const auto& [old_id, new_id] : new_ids) {
    ApplyRecord(tabs_[*FindIndex(new_id)], records.at(old_id));
  }
  ReconcileImpl(renamed, current_panel, std::move(restored));

  // The tabs around a tab can keep it in their panel.
  panels_.erase(std::remove_if(panels_.begin() + old_panel_count, panels_.end(),
                               [&](const PanelId& panel) {
                                 return !std::ranges::contains(tabs_, panel,
                                                               &Tab::panel);
                               }),
                panels_.end());
  // A new window, in which every tab is restored, starts with a panel that the
  // saved one may not have had.
  if (new_ids.size() == tabs_.size() && old_panel_count == 1 &&
      panels_.size() > 1 &&
      !std::ranges::contains(tabs_, panels_[0], &Tab::panel)) {
    panels_.erase(panels_.begin());
  }
  return new_ids;
}

void TabTree::ApplyRecord(Tab& tab, const TabRecord& record) {
  tab.color = record.color;
  tab.collapsed = record.collapsed;
  if (tab.pinned) {
    return;
  }

  tab.parent = record.parent;
  if (!record.panel.empty()) {
    tab.panel = record.panel;
  }
  GroupId group = GetRootGroup(tab.group);
  for (const GroupRecord& nested : record.nested_groups) {
    if (group.empty() || nested.id.empty()) {
      break;
    }
    const auto [it, inserted] =
        groups_.try_emplace(nested.id, Group{group, nested.visuals});
    if (it->second.parent != group) {
      break;
    }
    group = nested.id;
  }
  tab.group = group;
}

bool TabTree::MoveNode(const NodeId& node,
                       const Destination& destination,
                       std::vector<NativeMove>& moves) {
  const std::optional<Range> range = GetRange(node);
  if (!range) {
    return false;
  }

  const auto is_in_block = [&](const NodeId& other) {
    const std::optional<Range> other_range = GetRange(other);
    return other_range && other_range->first >= range->first &&
           other_range->second <= range->second;
  };

  std::optional<NodeId> parent = destination.parent;
  std::optional<size_t> index;
  if (parent) {
    const std::optional<Range> parent_range = GetRange(*parent);
    if (!parent_range || (parent->is_tab() && !node.is_tab()) ||
        *parent == node || (parent->is_tab() && is_in_block(*parent))) {
      return false;
    }
    if (!parent->is_tab() && !node.is_tab() && IsInGroup(parent->id, node.id)) {
      return false;
    }
    index = parent_range->second;

    // Split tabs have no children, so go after the split instead.
    if (parent->is_tab() && !FindTab(parent->id)->split.empty()) {
      const Tab* const split_tab = FindTab(parent->id);
      if (!split_tab->parent.empty()) {
        parent = NodeId::Tab(split_tab->parent);
      } else if (!split_tab->group.empty()) {
        parent = NodeId::Group(split_tab->group);
      } else {
        parent.reset();
      }
    }
  }

  PanelId panel = destination.panel;
  if (parent) {
    panel = tabs_[GetRange(*parent)->first].panel;
  } else if (index) {
    panel = tabs_[*index - 1].panel;
  } else if (panel.empty()) {
    panel = destination.before && GetRange(*destination.before)
                ? tabs_[GetRange(*destination.before)->first].panel
                : tabs_[range->first].panel;
  }
  if (!std::ranges::contains(panels_, panel)) {
    return false;
  }

  if (destination.before) {
    const std::optional<Range> before = GetRange(*destination.before);
    if (!before || is_in_block(*destination.before) ||
        !IsChildOf(*destination.before, parent) ||
        tabs_[before->first].panel != panel) {
      return false;
    }
    index = before->first;
  }

  Relocate(node, index.value_or(GetPanelEnd(panel)), parent, panel, moves);
  return true;
}

bool TabTree::CreateGroup(const GroupId& id,
                          const GroupVisuals& visuals,
                          const std::vector<NodeId>& nodes,
                          std::vector<NativeMove>& moves) {
  if (id.empty() || groups_.contains(id) || nodes.empty()) {
    return false;
  }

  // Nodes inside another one come along with it.
  std::vector<std::pair<Range, NodeId>> roots;
  for (const NodeId& node : nodes) {
    const std::optional<Range> range = GetRange(node);
    if (!range) {
      return false;
    }
    roots.emplace_back(*range, node);
  }
  std::ranges::stable_sort(roots, [&](const auto& a, const auto& b) {
    if (a.first.first != b.first.first) {
      return a.first.first < b.first.first;
    }
    if (a.first.second != b.first.second) {
      return a.first.second > b.first.second;
    }
    // Of nodes with the same tabs, the outermost comes first.
    if (a.second.is_tab() || b.second.is_tab()) {
      return !a.second.is_tab() && b.second.is_tab();
    }
    return a.second != b.second && IsInGroup(b.second.id, a.second.id);
  });
  size_t covered = 0;
  std::erase_if(roots, [&](const auto& root) {
    if (root.first.second <= covered) {
      return true;
    }
    covered = root.first.second;
    return false;
  });

  const auto& [first_range, first] = roots.front();
  size_t index = first_range.first;
  GroupId parent;
  if (first.is_tab()) {
    const Tab* top = FindTab(first.id);
    parent = top->group;
    if (!top->parent.empty()) {
      while (!top->parent.empty()) {
        top = FindTab(top->parent);
      }
      index = GetRange(NodeId::Tab(top->id))->second;
    }
  } else {
    parent = groups_.at(first.id).parent;
  }

  groups_[id] = {parent, visuals};
  Relocate(first, index, NodeId::Group(id), tabs_[first_range.first].panel,
           moves);
  for (size_t i = 1; i < roots.size(); ++i) {
    MoveNode(roots[i].second, {.parent = NodeId::Group(id)}, moves);
  }
  return true;
}

bool TabTree::Ungroup(const GroupId& id, std::vector<NativeMove>& moves) {
  const auto group = groups_.find(id);
  if (group == groups_.end()) {
    return false;
  }

  const GroupId parent = group->second.parent;
  const Range range = *GetRange(NodeId::Group(id));
  for (auto& [other_id, other] : groups_) {
    if (other.parent == id) {
      other.parent = parent;
    }
  }
  for (Tab& tab : tabs_) {
    if (tab.group == id) {
      tab.group = parent;
    }
  }
  groups_.erase(id);
  if (!parent.empty()) {
    return true;
  }

  // The inner groups become native. Going left to right, every block is at the
  // edge of what's left of the group.
  for (size_t i = range.first; i < range.second;) {
    const GroupId root = GetRootGroup(tabs_[i].group);
    NativeMove move{.index = static_cast<int>(i), .native_group = root};
    if (!root.empty()) {
      move.visuals = groups_.at(root).visuals;
    }
    for (; i < range.second && GetRootGroup(tabs_[i].group) == root; ++i) {
      move.tabs.push_back(tabs_[i].id);
    }
    moves.push_back(std::move(move));
  }
  return true;
}

bool TabTree::SetCollapsed(const NodeId& node, bool collapsed) {
  if (!node.is_tab()) {
    const auto it = groups_.find(node.id);
    if (it == groups_.end()) {
      return false;
    }
    it->second.visuals.collapsed = collapsed;
    return true;
  }

  const std::optional<size_t> index = FindIndex(node.id);
  if (!index || (collapsed && !HasChildren(node.id))) {
    return false;
  }
  tabs_[*index].collapsed = collapsed;
  return true;
}

bool TabTree::SetTabColor(const TabId& id, std::optional<int> color) {
  const std::optional<size_t> index = FindIndex(id);
  if (!index) {
    return false;
  }
  tabs_[*index].color = color;
  return true;
}

bool TabTree::SetGroupVisuals(const GroupId& id, const GroupVisuals& visuals) {
  const auto it = groups_.find(id);
  if (it == groups_.end()) {
    return false;
  }
  it->second.visuals = visuals;
  return true;
}

bool TabTree::AddPanel(const PanelId& id, size_t index) {
  if (id.empty() || std::ranges::contains(panels_, id)) {
    return false;
  }
  panels_.insert(panels_.begin() + std::min(index, panels_.size()), id);
  return true;
}

bool TabTree::RemovePanel(const PanelId& id) {
  const auto it = std::ranges::find(panels_, id);
  if (it == panels_.end() || panels_.size() == 1) {
    return false;
  }
  const PanelId heir = it == panels_.begin() ? *(it + 1) : *(it - 1);
  panels_.erase(it);
  for (Tab& tab : tabs_) {
    if (tab.panel == id) {
      tab.panel = heir;
    }
  }
  return true;
}

std::string TabTree::Validate(const StripSnapshot& strip) const {
  if (tabs_.size() != strip.tabs.size()) {
    return "tab count differs from the strip";
  }

  std::set<TabId> seen;
  std::set<GroupId> seen_groups;
  std::vector<GroupId> open_groups;
  std::vector<const Tab*> open_tabs;
  size_t panel = 0;
  for (size_t i = 0; i < tabs_.size(); ++i) {
    const Tab& tab = tabs_[i];
    const StripTab& native = strip.tabs[i];
    const Tab* const previous = i > 0 ? &tabs_[i - 1] : nullptr;
    if (tab.id != native.id || tab.pinned != native.pinned ||
        tab.split != native.split) {
      return "order differs from the strip at " + tab.id;
    }
    if (tab.id.empty() || !seen.insert(tab.id).second) {
      return "duplicate or empty tab id " + tab.id;
    }

    if (tab.pinned) {
      if (!tab.parent.empty() || !tab.group.empty() || !tab.panel.empty() ||
          tab.collapsed) {
        return "pin is organized: " + tab.id;
      }
      if (previous && !previous->pinned) {
        return "pin after a normal tab: " + tab.id;
      }
      continue;
    }

    std::vector<GroupId> path;
    for (GroupId group = tab.group; !group.empty();) {
      const auto it = groups_.find(group);
      if (it == groups_.end() || path.size() > groups_.size()) {
        return "missing group or group cycle: " + group;
      }
      path.insert(path.begin(), group);
      group = it->second.parent;
    }
    if ((path.empty() ? GroupId() : path[0]) != native.group) {
      return "top-level group isn't the native group: " + tab.id;
    }
    if (path != open_groups) {
      for (size_t j =
               std::ranges::mismatch(path, open_groups).in1 - path.begin();
           j < path.size(); ++j) {
        if (!seen_groups.insert(path[j]).second) {
          return "group isn't contiguous: " + path[j];
        }
      }
      open_groups = path;
    }

    const size_t tab_panel = PanelIndex(tab.panel);
    if (tab_panel == panels_.size() || tab_panel < panel) {
      return "panel is unknown or not contiguous at " + tab.id;
    }
    panel = tab_panel;

    while (!open_tabs.empty() && open_tabs.back()->id != tab.parent) {
      open_tabs.pop_back();
    }
    if (!tab.parent.empty()) {
      if (open_tabs.empty()) {
        return "branch isn't contiguous at " + tab.id;
      }
      const Tab& parent = *open_tabs.back();
      if (parent.group != tab.group || parent.panel != tab.panel) {
        return "branch spans groups or panels at " + tab.id;
      }
      if (!parent.split.empty()) {
        return "split tab has a child: " + parent.id;
      }
    }
    open_tabs.push_back(&tab);

    if (!tab.split.empty() && previous && previous->split == tab.split &&
        (previous->parent != tab.parent || previous->group != tab.group ||
         previous->panel != tab.panel)) {
      return "split tabs aren't siblings: " + tab.id;
    }
  }

  if (seen_groups.size() != groups_.size()) {
    return "empty group";
  }
  for (const auto& [id, visuals] : strip.groups) {
    if (seen_groups.contains(id) && groups_.at(id).visuals != visuals) {
      return "group looks different in the strip: " + id;
    }
  }
  return std::string();
}

std::optional<size_t> TabTree::FindIndex(const TabId& id) const {
  if (id.empty()) {
    return std::nullopt;
  }
  const auto it = std::ranges::find(tabs_, id, &Tab::id);
  return it == tabs_.end() ? std::nullopt
                           : std::optional<size_t>(it - tabs_.begin());
}

bool TabTree::IsAncestorTab(const Tab& ancestor, const Tab& tab) const {
  for (const Tab* parent = FindTab(tab.parent); parent;
       parent = FindTab(parent->parent)) {
    if (parent->id == ancestor.id) {
      return true;
    }
  }
  return false;
}

bool TabTree::IsInGroup(const GroupId& group, const GroupId& ancestor) const {
  for (GroupId id = group; !id.empty(); id = groups_.at(id).parent) {
    if (id == ancestor) {
      return true;
    }
  }
  return false;
}

GroupId TabTree::GetRootGroup(const GroupId& group) const {
  GroupId root = group;
  while (!root.empty() && !groups_.at(root).parent.empty()) {
    root = groups_.at(root).parent;
  }
  return root;
}

std::optional<TabTree::Range> TabTree::GetRange(const NodeId& node) const {
  if (node.is_tab()) {
    const std::optional<size_t> index = FindIndex(node.id);
    if (!index || tabs_[*index].pinned) {
      return std::nullopt;
    }
    Range range = {*index, *index + GetTabs(node).size()};
    const SplitId& split = tabs_[*index].split;
    if (!split.empty()) {
      while (range.first > 0 && tabs_[range.first - 1].split == split) {
        --range.first;
      }
      while (range.second < tabs_.size() &&
             tabs_[range.second].split == split) {
        ++range.second;
      }
    }
    return range;
  }

  if (!groups_.contains(node.id)) {
    return std::nullopt;
  }
  const auto is_inside = [&](const Tab& tab) {
    return IsInGroup(tab.group, node.id);
  };
  const auto begin = std::ranges::find_if(tabs_, is_inside);
  if (begin == tabs_.end()) {
    return std::nullopt;
  }
  const auto end = std::find_if_not(begin, tabs_.end(), is_inside);
  return Range(begin - tabs_.begin(), end - tabs_.begin());
}

size_t TabTree::GetPanelEnd(const PanelId& panel) const {
  const size_t panel_index = PanelIndex(panel);
  const auto it = std::ranges::find_if(tabs_, [&](const Tab& tab) {
    return !tab.pinned && PanelIndex(tab.panel) > panel_index;
  });
  return it - tabs_.begin();
}

size_t TabTree::PanelIndex(const PanelId& panel) const {
  return std::ranges::find(panels_, panel) - panels_.begin();
}

bool TabTree::IsChildOf(const NodeId& node,
                        const std::optional<NodeId>& parent) const {
  const GroupId parent_group =
      parent && !parent->is_tab() ? parent->id : GroupId();
  if (!node.is_tab()) {
    return (!parent || !parent->is_tab()) &&
           groups_.at(node.id).parent == parent_group;
  }
  const Tab& tab = *FindTab(node.id);
  if (parent && parent->is_tab()) {
    return tab.parent == parent->id;
  }
  return tab.parent.empty() && tab.group == parent_group;
}

void TabTree::Relocate(const NodeId& node,
                       size_t index,
                       const std::optional<NodeId>& parent,
                       const PanelId& panel,
                       std::vector<NativeMove>& moves) {
  const std::set<TabId> old_parents = GetParentIds();
  const Range range = *GetRange(node);
  const size_t size = range.second - range.first;
  const GroupId old_root = GetRootGroup(tabs_[range.first].group);

  const TabId parent_tab = parent && parent->is_tab() ? parent->id : TabId();
  GroupId parent_group;
  if (parent) {
    parent_group = parent->is_tab() ? FindTab(parent->id)->group : parent->id;
  }

  const TabId old_parent_tab = tabs_[range.first].parent;
  if (!node.is_tab()) {
    groups_.at(node.id).parent = parent_group;
  }
  for (size_t i = range.first; i < range.second; ++i) {
    Tab& tab = tabs_[i];
    tab.panel = panel;
    if (node.is_tab()) {
      tab.group = parent_group;
      if (tab.parent == old_parent_tab) {
        tab.parent = parent_tab;
      }
    }
  }

  const auto begin = tabs_.begin();
  size_t new_begin = range.first;
  if (index > range.second) {
    new_begin = index - size;
    std::rotate(begin + range.first, begin + range.second, begin + index);
  } else if (index < range.first) {
    new_begin = index;
    std::rotate(begin + index, begin + range.first, begin + range.second);
  }

  const GroupId new_root = GetRootGroup(tabs_[new_begin].group);
  if (new_begin != range.first || new_root != old_root) {
    NativeMove move{.index = static_cast<int>(new_begin),
                    .native_group = new_root};
    if (!new_root.empty()) {
      move.visuals = groups_.at(new_root).visuals;
    }
    for (size_t i = new_begin; i < new_begin + size; ++i) {
      move.tabs.push_back(tabs_[i].id);
    }
    moves.push_back(std::move(move));
  }
  CleanUp(old_parents);
}

void TabTree::ReconcileImpl(const StripSnapshot& strip,
                            const PanelId& current_panel,
                            std::set<TabId> moved) {
  const std::set<TabId> old_parents = GetParentIds();
  std::map<TabId, Tab> old_tabs;
  std::map<GroupId, PanelId> group_panels;
  for (Tab& tab : tabs_) {
    if (!tab.group.empty()) {
      group_panels.try_emplace(GetRootGroup(tab.group), tab.panel);
    }
    old_tabs.emplace(tab.id, std::move(tab));
  }
  for (const StripTab& tab : strip.tabs) {
    const auto old_tab = old_tabs.find(tab.id);
    if (old_tab == old_tabs.end() || old_tab->second.pinned) {
      moved.insert(tab.id);
    }
    if (!tab.group.empty()) {
      groups_.try_emplace(tab.group);
    }
  }
  for (const auto& [id, visuals] : strip.groups) {
    const auto it = groups_.find(id);
    if (it != groups_.end()) {
      it->second.visuals = visuals;
    }
  }

  OpenNodes open;
  std::set<GroupId> used_groups;
  std::set<TabId> split_tabs;
  for (const StripTab& tab : strip.tabs) {
    if (!tab.split.empty()) {
      split_tabs.insert(tab.id);
    }
  }

  const auto open_root_group = [&] {
    return !open.empty() && !open[0].is_tab() ? open[0].id : GroupId();
  };

  // Finds the closest old ancestor that can still contain `tab` here.
  const auto place = [&](const StripTab& tab) -> Placement {
    const bool is_moved = moved.contains(tab.id);
    const auto old_tab = old_tabs.find(tab.id);
    const Tab* const old =
        old_tab == old_tabs.end() ? nullptr : &old_tab->second;

    // The step limit guards against cycles in damaged saved data.
    size_t steps = old_tabs.size();
    TabId parent = old ? old->parent : TabId();
    while (!parent.empty() && steps-- > 0) {
      const auto it = std::ranges::find(open, NodeId::Tab(parent));
      if (it != open.end() && open_root_group() == tab.group &&
          !split_tabs.contains(parent) &&
          (is_moved || !moved.contains(parent))) {
        return {.keep = static_cast<size_t>(it - open.begin()) + 1};
      }
      const auto old_parent = old_tabs.find(parent);
      parent =
          old_parent == old_tabs.end() ? TabId() : old_parent->second.parent;
    }

    if (tab.group.empty()) {
      return {};
    }
    GroupId group = old ? old->group : GroupId();
    if (GetRootGroup(group) != tab.group) {
      group = tab.group;
    }
    // A group that was already closed can't be opened again, but the one around
    // it might still be open.
    Placement placement;
    for (; !group.empty(); group = groups_.at(group).parent) {
      const auto it = std::ranges::find(open, NodeId::Group(group));
      if (it != open.end()) {
        placement.keep = it - open.begin() + 1;
        break;
      }
      if (used_groups.contains(group) && !groups_.at(group).parent.empty()) {
        placement.groups.clear();
      } else {
        placement.groups.insert(placement.groups.begin(), group);
      }
    }
    return placement;
  };

  std::vector<Tab> new_tabs;
  new_tabs.reserve(strip.tabs.size());
  size_t last_panel = 0;
  size_t next_settled = 0;
  for (size_t i = 0; i < strip.tabs.size(); ++i) {
    const StripTab& native = strip.tabs[i];
    const auto old_tab = old_tabs.find(native.id);
    Tab tab;
    tab.id = native.id;
    tab.pinned = native.pinned;
    tab.split = native.split;
    if (old_tab != old_tabs.end()) {
      tab.color = old_tab->second.color;
      tab.collapsed = old_tab->second.collapsed && !native.pinned;
    }
    if (native.pinned) {
      new_tabs.push_back(std::move(tab));
      continue;
    }

    Placement placement = place(native);

    // A tab that was put between others belongs to whatever they share.
    const StripTab* settled = nullptr;
    if (moved.contains(native.id)) {
      next_settled = std::max(next_settled, i + 1);
      while (next_settled < strip.tabs.size() &&
             moved.contains(strip.tabs[next_settled].id)) {
        ++next_settled;
      }
      if (next_settled < strip.tabs.size()) {
        settled = &strip.tabs[next_settled];
      }
    }
    if (settled && settled->group == native.group) {
      const size_t shared = place(*settled).keep;
      if (placement.keep < shared && open_root_group() == native.group) {
        placement = {.keep = shared};
      }
    }

    const bool joins_split = !native.split.empty() && !new_tabs.empty() &&
                             !open.empty() &&
                             new_tabs.back().split == native.split &&
                             open_root_group() == native.group;
    if (joins_split) {
      placement = {.keep = open.size() - 1};
    }

    if (placement.keep == 0 && !joins_split) {
      PanelId panel = current_panel;
      if (const auto it = group_panels.find(native.group);
          it != group_panels.end()) {
        panel = it->second;
      } else if (old_tab != old_tabs.end() && !old_tab->second.pinned) {
        panel = old_tab->second.panel;
      }
      size_t panel_index = PanelIndex(panel);
      if (panel_index == panels_.size()) {
        panel_index = 0;
      }
      if (settled) {
        panel_index =
            std::min(panel_index, PanelIndex(old_tabs.at(settled->id).panel));
      }
      last_panel = std::max(last_panel, panel_index);
    }

    open.resize(placement.keep);
    for (const GroupId& group : placement.groups) {
      open.push_back(NodeId::Group(group));
      used_groups.insert(group);
    }
    if (!open.empty() && open.back().is_tab()) {
      tab.parent = open.back().id;
    }
    const auto group =
        std::ranges::find_if(open.rbegin(), open.rend(),
                             [](const NodeId& node) { return !node.is_tab(); });
    if (group != open.rend()) {
      tab.group = group->id;
    }
    tab.panel = panels_[last_panel];
    open.push_back(NodeId::Tab(native.id));
    new_tabs.push_back(std::move(tab));
  }

  tabs_ = std::move(new_tabs);
  CleanUp(old_parents);
}

std::set<TabId> TabTree::FindMovedTabs(const StripSnapshot& strip,
                                       const TabId& moved) const {
  std::map<TabId, size_t> old_positions;
  for (size_t i = 0; i < tabs_.size(); ++i) {
    if (!tabs_[i].pinned) {
      old_positions.emplace(tabs_[i].id, i);
    }
  }

  std::vector<TabId> ids;
  std::vector<size_t> positions;
  std::vector<size_t> positions_without_moved;
  for (const StripTab& tab : strip.tabs) {
    const auto it = old_positions.find(tab.id);
    if (tab.pinned || it == old_positions.end()) {
      continue;
    }
    ids.push_back(tab.id);
    positions.push_back(it->second);
    if (tab.id != moved) {
      positions_without_moved.push_back(it->second);
    }
  }

  // The strip moves several tabs at once but reports them one by one, so by the
  // second report there's nothing left to do, and the first one doesn't explain
  // everything.
  if (std::ranges::is_sorted(positions)) {
    return {};
  }
  if (std::ranges::is_sorted(positions_without_moved)) {
    return {moved};
  }
  std::set<TabId> result(ids.begin(), ids.end());
  for (size_t index : LongestIncreasingSubsequence(positions)) {
    result.erase(ids[index]);
  }
  return result;
}

std::set<TabId> TabTree::GetParentIds() const {
  std::set<TabId> parents;
  for (const Tab& tab : tabs_) {
    if (!tab.parent.empty()) {
      parents.insert(tab.parent);
    }
  }
  return parents;
}

void TabTree::CleanUp(const std::set<TabId>& old_parents) {
  const std::set<TabId> parents = GetParentIds();
  std::set<GroupId> used_groups;
  for (Tab& tab : tabs_) {
    if (old_parents.contains(tab.id) && !parents.contains(tab.id)) {
      tab.collapsed = false;
    }
    for (GroupId group = tab.group;
         !group.empty() && used_groups.insert(group).second;
         group = groups_.at(group).parent) {
    }
  }
  std::erase_if(groups_, [&](const auto& group) {
    return !used_groups.contains(group.first);
  });
}

}  // namespace tab_tree
