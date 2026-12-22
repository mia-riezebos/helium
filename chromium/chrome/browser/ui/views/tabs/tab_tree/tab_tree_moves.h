// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_MOVES_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_MOVES_H_

#include <cstddef>
#include <optional>
#include <vector>

#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"

// Works out where drags and menu commands move a node. Nothing here depends on
// the browser. `rows` are always the visible rows of one panel, and moves that
// would be refused or change nothing are never returned.
namespace tab_tree {

struct DropTarget {
  enum class Position { kBefore, kInside, kAfter };

  // The row that `position` is relative to.
  size_t row = 0;
  Position position = Position::kInside;
  // How deep the node ends up.
  int depth = 0;
  Destination destination;
};

// `fraction` is how far down the row the pointer is, from 0 to 1. Below the
// last row of a branch, `pointer_depth` picks which ancestor to drop after.
std::optional<DropTarget> GetDropTarget(const TabTree& tree,
                                        const std::vector<Row>& rows,
                                        const NodeId& dragged,
                                        size_t row,
                                        double fraction,
                                        int pointer_depth);

// Makes the node the last child of the sibling above it.
std::optional<Destination> GetNestDestination(const TabTree& tree,
                                              const std::vector<Row>& rows,
                                              const NodeId& node);

// Moves the node out of its parent, to right after it.
std::optional<Destination> GetUnnestDestination(const TabTree& tree,
                                                const std::vector<Row>& rows,
                                                const NodeId& node);

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_MOVES_H_
