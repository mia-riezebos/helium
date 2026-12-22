// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_moves.h"

#include <algorithm>
#include <utility>

namespace tab_tree {

namespace {

constexpr double kEdgeFraction = 0.25;

std::optional<NodeId> GetParent(const TabTree& tree, const NodeId& node) {
  if (!node.is_tab()) {
    const GroupId& parent = tree.groups().at(node.id).parent;
    return parent.empty() ? std::nullopt : std::optional(NodeId::Group(parent));
  }
  const TabTree::Tab& tab = *tree.FindTab(node.id);
  if (!tab.parent.empty()) {
    return NodeId::Tab(tab.parent);
  }
  return tab.group.empty() ? std::nullopt
                           : std::optional(NodeId::Group(tab.group));
}

// Moving a tab into a split tab puts it after the split instead.
bool IsSplitTab(const TabTree& tree, const NodeId& node) {
  return node.is_tab() && !tree.FindTab(node.id)->split.empty();
}

enum class MoveResult { kRefused, kUnchanged, kMoved };

MoveResult TryMove(const TabTree& tree,
                   const NodeId& node,
                   const Destination& destination) {
  TabTree copy = tree;
  std::vector<NativeMove> moves;
  if (!copy.MoveNode(node, destination, moves)) {
    return MoveResult::kRefused;
  }
  return copy == tree ? MoveResult::kUnchanged : MoveResult::kMoved;
}

bool WouldMove(const TabTree& tree,
               const NodeId& node,
               const Destination& destination) {
  return TryMove(tree, node, destination) == MoveResult::kMoved;
}

// The first row at or after `index` that isn't part of the dragged branch.
size_t SkipBranch(const std::vector<Row>& rows,
                  const NodeId& dragged,
                  size_t index) {
  if (index >= rows.size() || rows[index].node != dragged) {
    return index;
  }
  const int depth = rows[index].depth;
  do {
    ++index;
  } while (index < rows.size() && rows[index].depth > depth);
  return index;
}

std::optional<size_t> FindRow(const std::vector<Row>& rows,
                              const NodeId& node) {
  const auto it = std::ranges::find(rows, node, &Row::node);
  return it == rows.end() ? std::nullopt : std::optional(it - rows.begin());
}

// The destination right after `node`'s branch, where `node` has `depth`.
Destination GetDestinationAfter(const TabTree& tree,
                                const std::vector<Row>& rows,
                                const NodeId& node,
                                const NodeId& dragged) {
  Destination destination{.parent = GetParent(tree, node)};
  size_t next = *FindRow(rows, node);
  const int depth = rows[next].depth;
  do {
    next = SkipBranch(rows, dragged, next + 1);
  } while (next < rows.size() && rows[next].depth > depth);
  if (next < rows.size() && rows[next].depth == depth) {
    destination.before = rows[next].node;
  }
  return destination;
}

}  // namespace

std::optional<DropTarget> GetDropTarget(const TabTree& tree,
                                        const std::vector<Row>& rows,
                                        const NodeId& dragged,
                                        size_t row,
                                        double fraction,
                                        int pointer_depth) {
  using Position = DropTarget::Position;

  if (row >= rows.size() || !tree.Contains(dragged)) {
    return std::nullopt;
  }
  if (IsSplitTab(tree, rows[row].node)) {
    // Tabs only go before or after all of a split.
    const auto is_same_split = [&](size_t other) {
      return other < rows.size() && rows[other].node.is_tab() &&
             tree.FindTab(rows[other].node.id)->split ==
                 tree.FindTab(rows[row].node.id)->split;
    };
    const int step = fraction < 0.5 ? -1 : 1;
    while (is_same_split(row + step)) {
      row += step;
    }
  }
  const NodeId& node = rows[row].node;
  const int depth = rows[row].depth;

  if (fraction >= kEdgeFraction && fraction <= 1 - kEdgeFraction &&
      !IsSplitTab(tree, node)) {
    const Destination inside{.parent = node};
    switch (TryMove(tree, dragged, inside)) {
      case MoveResult::kMoved:
        return DropTarget{.row = row,
                          .position = Position::kInside,
                          .depth = depth + 1,
                          .destination = inside};
      case MoveResult::kUnchanged:
        return std::nullopt;
      case MoveResult::kRefused:
        // The row can't have children of this kind, so all of it is edge.
        break;
    }
  }

  if (fraction < 0.5) {
    const Destination before{.parent = GetParent(tree, node), .before = node};
    if (WouldMove(tree, dragged, before)) {
      return DropTarget{.row = row,
                        .position = Position::kBefore,
                        .depth = depth,
                        .destination = before};
    }
    return std::nullopt;
  }

  const size_t next = SkipBranch(rows, dragged, row + 1);
  const int next_depth = next < rows.size() ? rows[next].depth : 0;
  if (next_depth > depth) {
    // Between an expanded row and its first child.
    const Destination first_child{.parent = node, .before = rows[next].node};
    if (WouldMove(tree, dragged, first_child)) {
      return DropTarget{.row = row,
                        .position = Position::kAfter,
                        .depth = next_depth,
                        .destination = first_child};
    }
    return std::nullopt;
  }

  NodeId sibling = node;
  for (int level = depth; level >= next_depth; --level) {
    if (level <= std::max(pointer_depth, next_depth)) {
      const Destination after =
          GetDestinationAfter(tree, rows, sibling, dragged);
      if (WouldMove(tree, dragged, after)) {
        return DropTarget{.row = row,
                          .position = Position::kAfter,
                          .depth = level,
                          .destination = after};
      }
    }
    if (level > next_depth) {
      sibling = *GetParent(tree, sibling);
    }
  }
  return std::nullopt;
}

std::optional<Destination> GetNestDestination(const TabTree& tree,
                                              const std::vector<Row>& rows,
                                              const NodeId& node) {
  const std::optional<size_t> row = FindRow(rows, node);
  if (!row) {
    return std::nullopt;
  }
  for (size_t i = *row; i-- > 0 && rows[i].depth >= rows[*row].depth;) {
    if (rows[i].depth == rows[*row].depth) {
      const Destination destination{.parent = rows[i].node};
      return !IsSplitTab(tree, rows[i].node) &&
                     WouldMove(tree, node, destination)
                 ? std::optional(destination)
                 : std::nullopt;
    }
  }
  return std::nullopt;
}

std::optional<Destination> GetUnnestDestination(const TabTree& tree,
                                                const std::vector<Row>& rows,
                                                const NodeId& node) {
  if (!FindRow(rows, node)) {
    return std::nullopt;
  }
  const std::optional<NodeId> parent = GetParent(tree, node);
  if (!parent) {
    return std::nullopt;
  }
  const Destination destination =
      GetDestinationAfter(tree, rows, *parent, node);
  return WouldMove(tree, node, destination) ? std::optional(destination)
                                            : std::nullopt;
}

}  // namespace tab_tree
