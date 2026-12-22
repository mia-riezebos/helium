// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

// These tests need nothing but GoogleTest, so they also build without Chromium:
//
//   cd chromium && c++ -std=c++23 -I. \
//     chrome/browser/ui/tabs/tab_tree/tab_tree.cc \
//     chrome/browser/ui/views/tabs/tab_tree/tab_tree_moves{,_unittest}.cc \
//     $(pkg-config --cflags --libs gtest_main) -o /tmp/tab_tree_moves_unittest

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_moves.h"

#include <optional>
#include <string>
#include <vector>

#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tab_tree {
namespace {

using Position = DropTarget::Position;

constexpr double kTop = 0.1;
constexpr double kMiddle = 0.5;
constexpr double kBottom = 0.9;

NodeId T(const TabId& id) {
  return NodeId::Tab(id);
}
NodeId G(const GroupId& id) {
  return NodeId::Group(id);
}

class TabTreeMovesTest : public testing::Test {
 protected:
  // a
  //   b
  //     c
  // [g]
  //   d
  //   [h]
  //     e
  // f
  TabTreeMovesTest() {
    StripSnapshot strip;
    for (const char* id : {"a", "b", "c", "d", "e", "f"}) {
      strip.tabs.push_back({.id = id});
    }
    tree_.Reconcile(strip, kDefaultPanelId);
    Move(T("b"), {.parent = T("a")});
    Move(T("c"), {.parent = T("b")});
    std::vector<NativeMove> moves;
    EXPECT_TRUE(tree_.CreateGroup("g", {}, {T("d"), T("e")}, moves));
    EXPECT_TRUE(tree_.CreateGroup("h", {}, {T("e")}, moves));
    EXPECT_EQ(Rows(), "a >b >>c [g] >d >[h] >>e f");
  }

  void Move(const NodeId& node, const Destination& destination) {
    std::vector<NativeMove> moves;
    EXPECT_TRUE(tree_.MoveNode(node, destination, moves));
  }

  std::string Rows() const {
    std::string result;
    for (const Row& row : tree_.GetRows(kDefaultPanelId)) {
      result += (result.empty() ? "" : " ") + std::string(row.depth, '>') +
                (row.node.is_tab() ? row.node.id : "[" + row.node.id + "]");
    }
    return result;
  }

  std::optional<DropTarget> Target(const NodeId& dragged,
                                   const NodeId& over,
                                   double fraction,
                                   int pointer_depth = 100) const {
    const std::vector<Row> rows = tree_.GetRows(kDefaultPanelId);
    size_t index = 0;
    while (index < rows.size() && rows[index].node != over) {
      ++index;
    }
    return GetDropTarget(tree_, rows, dragged, index, fraction, pointer_depth);
  }

  // Drops the node and returns the resulting rows, or "none".
  std::string Drop(const NodeId& dragged,
                   const NodeId& over,
                   double fraction,
                   int pointer_depth = 100) {
    const auto target = Target(dragged, over, fraction, pointer_depth);
    if (!target) {
      return "none";
    }
    Move(dragged, target->destination);
    for (const Row& row : tree_.GetRows(kDefaultPanelId)) {
      if (row.node == dragged) {
        EXPECT_EQ(row.depth, target->depth);
      }
    }
    return Rows();
  }

  TabTree tree_;
};

TEST_F(TabTreeMovesTest, DropsInsideTab) {
  EXPECT_EQ(Drop(T("f"), T("b"), kMiddle), "a >b >>c >>f [g] >d >[h] >>e");
}

TEST_F(TabTreeMovesTest, DropsInsideNestedGroup) {
  EXPECT_EQ(Drop(T("a"), G("h"), kMiddle), "[g] >d >[h] >>e >>a >>>b >>>>c f");
}

TEST_F(TabTreeMovesTest, DropsBefore) {
  EXPECT_EQ(Drop(T("f"), T("b"), kTop), "a >f >b >>c [g] >d >[h] >>e");
  EXPECT_EQ(Drop(T("f"), T("a"), kTop), "f a >b >>c [g] >d >[h] >>e");
}

TEST_F(TabTreeMovesTest, DropsAfterExpandedRowAsFirstChild) {
  EXPECT_EQ(Drop(T("f"), T("a"), kBottom), "a >f >b >>c [g] >d >[h] >>e");
  EXPECT_EQ(Drop(T("f"), G("g"), kBottom), "a >b >>c [g] >f >d >[h] >>e");
}

TEST_F(TabTreeMovesTest, PointerDepthPicksAncestor) {
  EXPECT_EQ(Target(T("f"), T("c"), kBottom)->depth, 2);
  EXPECT_EQ(Target(T("f"), T("c"), kBottom, 1)->depth, 1);
  EXPECT_EQ(Target(T("f"), T("c"), kBottom, 0)->depth, 0);
  EXPECT_EQ(Target(T("f"), T("c"), kBottom, -3)->depth, 0);
  EXPECT_EQ(Drop(T("f"), T("c"), kBottom, 1), "a >b >>c >f [g] >d >[h] >>e");
  EXPECT_EQ(Drop(T("f"), T("e"), kBottom, 1), "a >b >>c [g] >d >[h] >>e >f");
}

TEST_F(TabTreeMovesTest, LastRowReachesTopLevel) {
  Move(T("f"), {.parent = T("e")});
  EXPECT_EQ(Rows(), "a >b >>c [g] >d >[h] >>e >>>f");
  EXPECT_EQ(Drop(T("a"), T("f"), kBottom, 0), "[g] >d >[h] >>e >>>f a >b >>c");
}

TEST_F(TabTreeMovesTest, IgnoresDraggedBranchBelow) {
  // `b` is what follows `a`, so it's as if `a` had no children.
  EXPECT_EQ(Drop(T("b"), T("a"), kBottom), "a b >c [g] >d >[h] >>e f");
}

TEST_F(TabTreeMovesTest, RefusesOwnBranch) {
  for (const double fraction : {kTop, kMiddle, kBottom}) {
    EXPECT_FALSE(Target(T("a"), T("a"), fraction));
    EXPECT_FALSE(Target(T("a"), T("b"), fraction));
    EXPECT_FALSE(Target(G("g"), G("h"), fraction));
  }
  EXPECT_FALSE(Target(T("a"), T("c"), kBottom));
}

TEST_F(TabTreeMovesTest, KeepsGroupsOutOfTabs) {
  EXPECT_EQ(Target(G("g"), T("a"), 0.4)->position, Position::kBefore);
  EXPECT_FALSE(Target(G("g"), T("b"), kMiddle));
  EXPECT_FALSE(Target(G("g"), T("a"), kBottom));
  // The only valid level below `c` is the top one, where `g` already is.
  EXPECT_FALSE(Target(G("g"), T("c"), kBottom));
  EXPECT_EQ(Drop(G("h"), T("c"), kBottom), "a >b >>c [h] >e [g] >d f");
}

TEST_F(TabTreeMovesTest, RefusesMovesThatChangeNothing) {
  EXPECT_FALSE(Target(T("f"), T("e"), kBottom, 0));
  EXPECT_FALSE(Target(T("c"), T("b"), kMiddle));
}

TEST_F(TabTreeMovesTest, RefusesUnknownNodes) {
  EXPECT_FALSE(Target(T("x"), T("a"), kMiddle));
  EXPECT_FALSE(Target(T("a"), T("x"), kMiddle));
}

TEST_F(TabTreeMovesTest, DropsIntoCollapsedRowOrAfterIt) {
  EXPECT_TRUE(tree_.SetCollapsed(T("a"), true));
  EXPECT_EQ(Rows(), "a [g] >d >[h] >>e f");
  EXPECT_EQ(Drop(T("f"), T("a"), kBottom), "a f [g] >d >[h] >>e");
  const auto inside = Target(T("f"), T("a"), kMiddle);
  ASSERT_TRUE(inside);
  Move(T("f"), inside->destination);
  EXPECT_EQ(Rows(), "a [g] >d >[h] >>e");
  EXPECT_EQ(tree_.FindTab("f")->parent, "a");
}

TEST_F(TabTreeMovesTest, Nests) {
  const auto rows = [&] { return tree_.GetRows(kDefaultPanelId); };
  // The sibling above `f` is a group, below which it becomes the last child.
  const auto nested = GetNestDestination(tree_, rows(), T("f"));
  ASSERT_TRUE(nested);
  Move(T("f"), *nested);
  EXPECT_EQ(Rows(), "a >b >>c [g] >d >[h] >>e >f");

  EXPECT_FALSE(GetNestDestination(tree_, rows(), T("a")));
  EXPECT_FALSE(GetNestDestination(tree_, rows(), T("b")));
  EXPECT_FALSE(GetNestDestination(tree_, rows(), G("g")));
}

TEST_F(TabTreeMovesTest, NeverNestsInSplitTabs) {
  StripSnapshot strip;
  strip.tabs = {{.id = "a", .split = "s"}, {.id = "b", .split = "s"}};
  strip.tabs.push_back({.id = "c"});
  strip.tabs.push_back({.id = "d"});
  tree_ = TabTree();
  tree_.Reconcile(strip, kDefaultPanelId);
  EXPECT_FALSE(
      GetNestDestination(tree_, tree_.GetRows(kDefaultPanelId), T("c")));

  // Either half of the split stands for all of it.
  const TabTree original = tree_;
  for (const NodeId& half : {T("a"), T("b")}) {
    const auto after = Target(T("d"), half, kMiddle);
    ASSERT_TRUE(after);
    EXPECT_EQ(after->row, 1u);
    EXPECT_EQ(after->position, Position::kAfter);
    EXPECT_EQ(Drop(T("d"), half, kMiddle), "a b d c");
    tree_ = original;

    const auto before = Target(T("d"), half, kTop);
    ASSERT_TRUE(before);
    EXPECT_EQ(before->row, 0u);
    EXPECT_EQ(before->position, Position::kBefore);
    EXPECT_EQ(Drop(T("d"), half, kTop), "d a b c");
    tree_ = original;
  }
}

TEST_F(TabTreeMovesTest, Unnests) {
  const auto rows = [&] { return tree_.GetRows(kDefaultPanelId); };
  const auto unnested = GetUnnestDestination(tree_, rows(), T("b"));
  ASSERT_TRUE(unnested);
  Move(T("b"), *unnested);
  EXPECT_EQ(Rows(), "a b >c [g] >d >[h] >>e f");

  const auto out_of_group = GetUnnestDestination(tree_, rows(), T("e"));
  ASSERT_TRUE(out_of_group);
  Move(T("e"), *out_of_group);
  EXPECT_EQ(Rows(), "a b >c [g] >d >e f");

  EXPECT_FALSE(GetUnnestDestination(tree_, rows(), T("a")));
}

}  // namespace
}  // namespace tab_tree
