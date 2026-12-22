// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_H_
#define CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_H_

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"

namespace tab_tree {

// The organization of one window's tabs. Tabs are kept as a flat list in strip
// order, each annotated with its parent, innermost group and panel, so the tree
// read top to bottom is always the strip order.
//
// Validate() describes the rules this always keeps. Edits return the native
// moves that make the strip match; Reconcile() goes the other way and accepts
// whatever the strip did.
class TabTree {
 public:
  struct Tab {
    TabId id;
    TabId parent;
    // The innermost group.
    GroupId group;
    // Empty for pinned tabs.
    PanelId panel;
    std::optional<int> color;
    bool collapsed = false;
    bool pinned = false;
    SplitId split;

    bool operator==(const Tab&) const = default;
  };

  struct Group {
    // Empty for top-level groups, which are the native ones.
    GroupId parent;
    GroupVisuals visuals;

    bool operator==(const Group&) const = default;
  };

  TabTree();
  TabTree(const TabTree&);
  TabTree& operator=(const TabTree&);
  ~TabTree();

  bool operator==(const TabTree&) const = default;

  const std::vector<Tab>& tabs() const { return tabs_; }
  const std::map<GroupId, Group>& groups() const { return groups_; }
  const std::vector<PanelId>& panels() const { return panels_; }

  const Tab* FindTab(const TabId& id) const;
  bool Contains(const NodeId& node) const;
  bool HasChildren(const TabId& id) const;
  // The tab and its descendants, or all tabs in the group, in strip order.
  std::vector<TabId> GetTabs(const NodeId& node) const;
  std::vector<TabId> GetPanelTabs(const PanelId& panel) const;
  // Outermost first, starting with the native group.
  std::vector<GroupId> GetGroupPath(const TabId& id) const;
  std::vector<Row> GetRows(const PanelId& panel) const;
  // The collapsed ancestors of the tab, outermost first.
  std::vector<NodeId> GetCollapsedAncestors(const TabId& id) const;
  TabRecord GetRecord(const TabId& id) const;

  // Adopts the strip's state. Relationships the strip still allows are kept;
  // tabs that lost their parent move up to the nearest remaining ancestor.
  // `moved` is the tab the strip reports as moved, which can't be told apart
  // from its neighbor when the two swap places. New tabs go to `current_panel`
  // unless their surroundings are in another one.
  void Reconcile(const StripSnapshot& strip,
                 const PanelId& current_panel,
                 const TabId& moved = TabId());

  // Applies saved data to tabs that are already in the strip, as far as their
  // positions allow. Tabs get their saved ids, unless another tab has them.
  // Returns the new ids by old id.
  std::map<TabId, TabId> RestoreTabs(const StripSnapshot& strip,
                                     const PanelId& current_panel,
                                     const std::map<TabId, TabRecord>& records);

  // These return false and change nothing if the edit would break a rule.
  bool MoveNode(const NodeId& node,
                const Destination& destination,
                std::vector<NativeMove>& moves);
  // Wraps `nodes` in a new group, placed where the first one is. A group can't
  // be inside a tab, so child tabs leave their parent.
  bool CreateGroup(const GroupId& id,
                   const GroupVisuals& visuals,
                   const std::vector<NodeId>& nodes,
                   std::vector<NativeMove>& moves);
  // Removes the group and moves its contents up one level.
  bool Ungroup(const GroupId& id, std::vector<NativeMove>& moves);
  bool SetCollapsed(const NodeId& node, bool collapsed);
  bool SetTabColor(const TabId& id, std::optional<int> color);
  bool SetGroupVisuals(const GroupId& id, const GroupVisuals& visuals);
  bool AddPanel(const PanelId& id, size_t index);
  // The panel's tabs join the previous panel, or the next one if there is none.
  // The last panel can't be removed.
  bool RemovePanel(const PanelId& id);

  // Returns the first broken rule, or an empty string.
  std::string Validate(const StripSnapshot& strip) const;

 private:
  // [begin, end) in `tabs_`.
  using Range = std::pair<size_t, size_t>;

  std::optional<size_t> FindIndex(const TabId& id) const;
  bool IsAncestorTab(const Tab& ancestor, const Tab& tab) const;
  bool IsInGroup(const GroupId& group, const GroupId& ancestor) const;
  GroupId GetRootGroup(const GroupId& group) const;
  // The node's block. Includes the other half of a split tab.
  std::optional<Range> GetRange(const NodeId& node) const;
  size_t GetPanelEnd(const PanelId& panel) const;
  size_t PanelIndex(const PanelId& panel) const;
  bool IsChildOf(const NodeId& node, const std::optional<NodeId>& parent) const;

  // Moves the block so that it's before the tab now at `index`.
  void Relocate(const NodeId& node,
                size_t index,
                const std::optional<NodeId>& parent,
                const PanelId& panel,
                std::vector<NativeMove>& moves);
  void ApplyRecord(Tab& tab, const TabRecord& record);
  void ReconcileImpl(const StripSnapshot& strip,
                     const PanelId& current_panel,
                     std::set<TabId> moved);
  std::set<TabId> FindMovedTabs(const StripSnapshot& strip,
                                const TabId& moved) const;
  std::set<TabId> GetParentIds() const;
  // Drops empty groups, and the collapsed state of tabs that were in
  // `old_parents` but have no children anymore.
  void CleanUp(const std::set<TabId>& old_parents);

  std::vector<Tab> tabs_;
  std::map<GroupId, Group> groups_;
  std::vector<PanelId> panels_ = {kDefaultPanelId};
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_H_
