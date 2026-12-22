// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_TYPES_H_
#define CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_TYPES_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

// Plain data shared by the tree logic, the organizer and the native strip
// adapter. Nothing here depends on the browser.
namespace tab_tree {

// Opaque, stable ids. An empty string means "none".
using TabId = std::string;
using GroupId = std::string;
using PanelId = std::string;
using SplitId = std::string;

inline constexpr char kDefaultPanelId[] = "default";

struct GroupVisuals {
  std::string title;
  // A tab_groups::TabGroupColorId.
  int color = 0;
  bool collapsed = false;

  bool operator==(const GroupVisuals&) const = default;
};

// A tab as the native strip reports it.
struct StripTab {
  TabId id;
  bool pinned = false;
  // The native (top-level) group.
  GroupId group;
  SplitId split;

  bool operator==(const StripTab&) const = default;
};

struct StripSnapshot {
  // In strip order.
  std::vector<StripTab> tabs;
  std::map<GroupId, GroupVisuals> groups;
  TabId active;

  bool operator==(const StripSnapshot&) const = default;
};

// A contiguous block of tabs to put at `index`, which is where the first tab
// ends up. The whole block joins `native_group`, or leaves its group if that is
// empty. A group that doesn't exist yet is created with `visuals`.
struct NativeMove {
  std::vector<TabId> tabs;
  int index = 0;
  GroupId native_group;
  GroupVisuals visuals;
};

// Either a tab or a group.
struct NodeId {
  enum class Type { kTab, kGroup };

  static NodeId Tab(const TabId& id) { return {Type::kTab, id}; }
  static NodeId Group(const GroupId& id) { return {Type::kGroup, id}; }

  bool is_tab() const { return type == Type::kTab; }

  bool operator==(const NodeId&) const = default;

  Type type = Type::kTab;
  std::string id;
};

// Where to move a node.
struct Destination {
  // No parent means the top level of `panel`.
  std::optional<NodeId> parent;
  // The sibling to insert before. The node becomes the last child otherwise.
  std::optional<NodeId> before;
  // Only used at the top level. Defaults to the panel the node is in.
  PanelId panel;
};

// One line of a panel, top to bottom.
struct Row {
  NodeId node;
  int depth = 0;
  bool collapsed = false;
  // How many tabs `collapsed` hides.
  int hidden_tabs = 0;
  // The tab's own color, or else its innermost group's.
  std::optional<int> color;

  bool operator==(const Row&) const = default;
};

struct GroupRecord {
  GroupId id;
  GroupVisuals visuals;

  bool operator==(const GroupRecord&) const = default;
};

// What is saved for a tab. It contains the groups nested inside its native
// group, so any single tab can be restored on its own.
struct TabRecord {
  TabId id;
  TabId parent;
  // If empty, the tab stays in the panel it's opened in.
  PanelId panel;
  std::optional<int> color;
  bool collapsed = false;
  // Outermost first. Excludes the native group.
  std::vector<GroupRecord> nested_groups;

  bool operator==(const TabRecord&) const = default;
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_TREE_TYPES_H_
