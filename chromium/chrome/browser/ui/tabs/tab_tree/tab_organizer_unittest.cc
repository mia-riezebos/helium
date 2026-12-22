// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

// These tests need nothing but GoogleTest, so they also build without Chromium:
//
//   cd chromium && c++ -std=c++23 -I. chrome/browser/ui/tabs/tab_tree/\
//     {tab_tree,tab_organizer,tab_record_serialization,tab_organizer_unittest}.cc
//     $(pkg-config --cflags --libs gtest_main) -o /tmp/tab_organizer_unittest

#include "chrome/browser/ui/tabs/tab_tree/tab_organizer.h"

#include <algorithm>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/ui/tabs/tab_tree/tab_record_serialization.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tab_tree {
namespace {

using CloseCollapsedParent = TabOrganizer::CloseCollapsedParent;

// Follows TabStripModel: pins come first, groups and splits are contiguous, and
// tabs are regrouped by where they're moved to.
class FakeStrip : public TabOrganizer::Delegate {
 public:
  explicit FakeStrip(TabOrganizer::Options options = {})
      : organizer_(*this, options) {}

  TabOrganizer& organizer() { return organizer_; }
  const TabTree& tree() const { return organizer_.tree(); }
  std::vector<StripTab>& tabs() { return strip_.tabs; }
  const StripSnapshot& strip() const { return strip_; }
  int change_count() const { return change_count_; }

  int IndexOf(const TabId& id) const {
    return std::ranges::find(strip_.tabs, id, &StripTab::id) -
           strip_.tabs.begin();
  }
  int PinCount() const {
    return std::ranges::count(strip_.tabs, true, &StripTab::pinned);
  }
  std::string Order() const {
    std::string order;
    for (const StripTab& tab : strip_.tabs) {
      order += (order.empty() ? "" : " ") + tab.id;
    }
    return order;
  }

  // Native operations, as done by users, extensions and sync.
  void Insert(const TabId& id, int index, const GroupId& group = "") {
    index = std::clamp<int>(index, PinCount(), tabs().size());
    if (index > 0 && index < static_cast<int>(tabs().size()) &&
        !tabs()[index].split.empty() &&
        tabs()[index].split == tabs()[index - 1].split) {
      ++index;
    }
    tabs().insert(tabs().begin() + index, StripTab{.id = id, .group = group});
    if (!group.empty()) {
      strip_.groups.try_emplace(group);
    }
    if (strip_.active.empty()) {
      strip_.active = id;
    }
    Changed();
  }
  void Append(const TabId& id) { Insert(id, tabs().size()); }
  void Remove(const std::set<TabId>& ids) {
    for (StripTab& tab : tabs()) {
      if (ids.contains(tab.id)) {
        Unsplit(tab.split);
      }
    }
    std::erase_if(tabs(),
                  [&](const StripTab& tab) { return ids.contains(tab.id); });
    if (ids.contains(strip_.active)) {
      strip_.active = tabs().empty() ? "" : tabs().back().id;
    }
    Changed();
  }
  void Move(int from, int to) {
    StripTab tab = tabs()[from];
    to = tab.pinned ? std::clamp(to, 0, PinCount() - 1)
                    : std::clamp<int>(to, PinCount(), tabs().size() - 1);
    if (from == to) {
      return;
    }
    Unsplit(tab.split);
    tab.split.clear();
    tabs().erase(tabs().begin() + from);
    const GroupId left = to > 0 ? tabs()[to - 1].group : "";
    const GroupId right =
        to < static_cast<int>(tabs().size()) ? tabs()[to].group : "";
    if (left == right) {
      tab.group = left;
    } else if (tab.group != left && tab.group != right) {
      tab.group.clear();
    }
    if (to > 0 && to < static_cast<int>(tabs().size()) &&
        tabs()[to - 1].split == tabs()[to].split) {
      Unsplit(tabs()[to].split);
    }
    tabs().insert(tabs().begin() + to, tab);
    Changed(tab.id);
  }
  void SetPinned(int index, bool pinned) {
    StripTab tab = tabs()[index];
    if (tab.pinned == pinned) {
      return;
    }
    Unsplit(tab.split);
    tab = {.id = tab.id, .pinned = pinned};
    tabs().erase(tabs().begin() + index);
    tabs().insert(tabs().begin() + PinCount(), tab);
    Changed(tab.id);
  }
  // Puts [begin, end) in `group` without moving it.
  void SetGroup(int begin, int end, const GroupId& group) {
    // Grouping half of a split breaks it up.
    for (int edge : {begin, end}) {
      if (edge > 0 && edge < static_cast<int>(tabs().size()) &&
          tabs()[edge - 1].split == tabs()[edge].split) {
        Unsplit(tabs()[edge].split);
      }
    }
    for (int i = begin; i < end; ++i) {
      tabs()[i].group = group;
    }
    if (!group.empty()) {
      strip_.groups.try_emplace(group);
    }
    Changed();
  }
  void MoveBlock(int begin, int end, int to) {
    const std::vector<StripTab> block(tabs().begin() + begin,
                                      tabs().begin() + end);
    tabs().erase(tabs().begin() + begin, tabs().begin() + end);
    tabs().insert(tabs().begin() + to, block.begin(), block.end());
    // TabStripModel reports these one by one, after moving all of them.
    for (const StripTab& tab : block) {
      Changed(tab.id);
    }
  }
  void Split(int index, const SplitId& split) {
    tabs()[index].split = tabs()[index + 1].split = split;
    Changed();
  }
  void SetVisuals(const GroupId& group, const GroupVisuals& visuals) {
    strip_.groups[group] = visuals;
    Changed();
  }
  void Activate(const TabId& id) {
    strip_.active = id;
    Changed();
  }

  // Restores a window saved by `source`, the way session restore does.
  void Restore(const FakeStrip& source, const TabId& active = TabId()) {
    const std::vector<PanelId>& panels = source.tree().panels();
    for (size_t i = 0; i < panels.size(); ++i) {
      organizer_.AddPanel(panels[i], i);
    }
    if (!std::ranges::contains(panels, kDefaultPanelId)) {
      organizer_.RemovePanel(kDefaultPanelId);
    }

    // The active tab is inserted first and the others around it.
    const std::vector<StripTab>& saved = source.strip_.tabs;
    std::vector<size_t> order(saved.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::stable_partition(
        order, [&](size_t i) { return saved[i].id == active; });
    std::set<size_t> inserted;
    std::map<TabId, TabRecord> records;
    for (size_t i : order) {
      const TabId new_id = "new" + std::to_string(i);
      const int index =
          std::distance(inserted.begin(), inserted.lower_bound(i));
      tabs().insert(
          tabs().begin() + index,
          {.id = new_id, .pinned = saved[i].pinned, .group = saved[i].group});
      inserted.insert(i);
      if (saved[i].id == active) {
        strip_.active = new_id;
      }
      Changed();
      const std::optional<TabRecord> record = ParseTabRecord(
          SerializeTabRecord(source.tree().GetRecord(saved[i].id)));
      ASSERT_TRUE(record);
      records.emplace(new_id, *record);
    }
    for (size_t i = 0; i < saved.size(); ++i) {
      tabs()[i].split = saved[i].split;
    }
    strip_.groups = source.strip_.groups;
    Changed();

    RestoreRecords(records);
    for (size_t i = 0; i < saved.size(); ++i) {
      EXPECT_EQ(tabs()[i].id, saved[i].id);
    }
  }
  void RestoreRecords(const std::map<TabId, TabRecord>& records) {
    const std::map<TabId, TabId> new_ids = organizer_.RestoreTabs(records);
    for (StripTab& tab : tabs()) {
      if (const auto it = new_ids.find(tab.id); it != new_ids.end()) {
        if (strip_.active == tab.id) {
          strip_.active = it->second;
        }
        tab.id = it->second;
      }
    }
    Check();
  }

  void Check() {
    ASSERT_EQ(tree().Validate(strip_), "") << Order();
    CheckNativeRules();
  }

  // TabOrganizer::Delegate:
  StripSnapshot GetStrip() const override { return strip_; }
  void MoveTabs(const NativeMove& move) override {
    const int from = IndexOf(move.tabs[0]);
    std::vector<StripTab> block;
    for (size_t i = 0; i < move.tabs.size(); ++i) {
      ASSERT_LT(from + i, tabs().size());
      block.push_back(tabs()[from + i]);
      ASSERT_EQ(block.back().id, move.tabs[i]) << "block isn't contiguous";
      ASSERT_FALSE(block.back().pinned);
      block.back().group = move.native_group;
    }
    tabs().erase(tabs().begin() + from,
                 tabs().begin() + from + move.tabs.size());
    ASSERT_GE(move.index, PinCount());
    ASSERT_LE(move.index, static_cast<int>(tabs().size()));
    tabs().insert(tabs().begin() + move.index, block.begin(), block.end());
    if (!move.native_group.empty()) {
      strip_.groups.try_emplace(move.native_group, move.visuals);
    }
    CheckNativeRules();
    PruneGroups();
    organizer_.OnStripChanged(move.tabs[0]);
  }
  void SetGroupVisuals(const GroupId& group,
                       const GroupVisuals& visuals) override {
    SetVisuals(group, visuals);
  }
  void CloseTabs(const std::vector<TabId>& ids) override {
    Remove({ids.begin(), ids.end()});
  }
  void ActivateTab(const TabId& id) override { Activate(id); }
  void OnOrganizationChanged() override { ++change_count_; }

 private:
  void Changed(const TabId& moved = "") {
    PruneGroups();
    organizer_.OnStripChanged(moved);
    Check();
  }
  void Unsplit(const SplitId split) {
    for (StripTab& tab : tabs()) {
      if (tab.split == split) {
        tab.split.clear();
      }
    }
  }
  void PruneGroups() {
    std::erase_if(strip_.groups, [&](const auto& group) {
      return !std::ranges::contains(tabs(), group.first, &StripTab::group);
    });
  }
  void CheckNativeRules() const {
    std::set<std::string> seen;
    std::string group;
    std::string split;
    for (const StripTab& tab : strip_.tabs) {
      if (tab.group != group) {
        group = tab.group;
        ASSERT_TRUE(group.empty() || seen.insert("g" + group).second)
            << "native group is torn apart: " << group;
      }
      if (tab.split != split) {
        split = tab.split;
        ASSERT_TRUE(split.empty() || seen.insert("s" + split).second)
            << "split is torn apart: " << split;
      }
    }
  }

  StripSnapshot strip_;
  int change_count_ = 0;
  TabOrganizer organizer_;
};

// Draws a panel like "a [ b c ] G{ d }": brackets hold child tabs, braces hold
// groups. Collapsed rows end with their hidden tab count.
std::string Draw(const FakeStrip& strip, const PanelId& panel) {
  std::string drawing;
  std::vector<std::string> closers;
  const std::vector<Row> rows = strip.tree().GetRows(panel);
  for (size_t i = 0; i < rows.size(); ++i) {
    while (static_cast<int>(closers.size()) > rows[i].depth) {
      drawing += closers.back() + " ";
      closers.pop_back();
    }
    drawing += rows[i].node.id;
    if (rows[i].collapsed) {
      drawing += "+" + std::to_string(rows[i].hidden_tabs);
    }
    const bool has_rows =
        i + 1 < rows.size() && rows[i + 1].depth > rows[i].depth;
    if (has_rows) {
      closers.push_back(rows[i].node.is_tab() ? "]" : "}");
      drawing += rows[i].node.is_tab() ? "[" : "{";
    }
    drawing += " ";
  }
  while (!closers.empty()) {
    drawing += closers.back() + " ";
    closers.pop_back();
  }
  if (!drawing.empty()) {
    drawing.pop_back();
  }
  return drawing;
}

std::string Draw(const FakeStrip& strip) {
  return Draw(strip, strip.tree().panels()[0]);
}

NodeId T(const TabId& id) {
  return NodeId::Tab(id);
}
NodeId G(const GroupId& id) {
  return NodeId::Group(id);
}

// a[ b[ c ] d ] e
void AddBranch(FakeStrip& strip) {
  for (const char* id : {"a", "b", "c", "d", "e"}) {
    strip.Append(id);
  }
  ASSERT_TRUE(strip.organizer().MoveNode(T("b"), {.parent = T("a")}));
  ASSERT_TRUE(strip.organizer().MoveNode(T("c"), {.parent = T("b")}));
  ASSERT_TRUE(strip.organizer().MoveNode(T("d"), {.parent = T("a")}));
  strip.Check();
  ASSERT_EQ(Draw(strip), "a[ b[ c ] d ] e");
}

TEST(TabOrganizerTest, MovesWholeBranch) {
  FakeStrip strip;
  AddBranch(strip);
  EXPECT_TRUE(strip.organizer().MoveNode(T("b"), {.parent = T("e")}));
  EXPECT_EQ(Draw(strip), "a[ d ] e[ b[ c ] ]");
  EXPECT_EQ(strip.Order(), "a d e b c");
  EXPECT_TRUE(strip.organizer().MoveNode(T("e"), {.before = T("a")}));
  EXPECT_EQ(Draw(strip), "e[ b[ c ] ] a[ d ]");
  EXPECT_EQ(strip.Order(), "e b c a d");
}

TEST(TabOrganizerTest, RejectsImpossibleMoves) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().CreateGroup("G", {}, {T("e")}));
  strip.Append("p");
  strip.SetPinned(strip.IndexOf("p"), true);
  const TabTree before = strip.tree();
  EXPECT_FALSE(strip.organizer().MoveNode(T("a"), {.parent = T("c")}));
  EXPECT_FALSE(strip.organizer().MoveNode(T("a"), {.parent = T("a")}));
  EXPECT_FALSE(strip.organizer().MoveNode(G("G"), {.parent = T("a")}));
  EXPECT_FALSE(strip.organizer().MoveNode(G("G"), {.parent = G("G")}));
  EXPECT_FALSE(strip.organizer().MoveNode(T("p"), {.parent = T("a")}));
  EXPECT_FALSE(strip.organizer().MoveNode(T("a"), {.parent = T("p")}));
  EXPECT_FALSE(strip.organizer().MoveNode(T("a"), {.panel = "missing"}));
  EXPECT_FALSE(strip.organizer().MoveNode(T("missing"), {}));
  EXPECT_EQ(strip.tree(), before);
}

TEST(TabOrganizerTest, ClosingOrPinningExpandedParentPromotesChildren) {
  FakeStrip strip;
  AddBranch(strip);
  EXPECT_TRUE(strip.organizer().Close(T("a")));
  EXPECT_EQ(Draw(strip), "b[ c ] d e");
  strip.SetPinned(strip.IndexOf("b"), true);
  EXPECT_EQ(Draw(strip), "c d e");
  EXPECT_EQ(strip.Order(), "b c d e");
}

TEST(TabOrganizerTest, ClosingCollapsedParentIsConfigurable) {
  for (const CloseCollapsedParent behavior :
       {CloseCollapsedParent::kCloseBranch,
        CloseCollapsedParent::kPromoteChildren}) {
    FakeStrip strip({.close_collapsed_parent = behavior});
    AddBranch(strip);
    ASSERT_TRUE(strip.organizer().SetCollapsed(T("a"), true));
    EXPECT_EQ(Draw(strip), "a+3 e");
    EXPECT_TRUE(strip.organizer().Close(T("a")));
    EXPECT_EQ(Draw(strip), behavior == CloseCollapsedParent::kCloseBranch
                               ? "e"
                               : "b[ c ] d e");
  }
}

TEST(TabOrganizerTest, CollapsingBranchActivatesItsTopTab) {
  FakeStrip strip;
  AddBranch(strip);
  strip.Activate("c");
  EXPECT_TRUE(strip.organizer().SetCollapsed(T("a"), true));
  EXPECT_EQ(strip.strip().active, "a");
  EXPECT_EQ(Draw(strip), "a+3 e");
}

TEST(TabOrganizerTest, CollapsingGroupActivatesTabOutside) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().CreateGroup("G", {}, {T("a")}));
  strip.Activate("c");
  EXPECT_TRUE(strip.organizer().SetCollapsed(G("G"), true));
  EXPECT_EQ(strip.strip().active, "e");
  EXPECT_EQ(Draw(strip), "G+4 e");

  strip.organizer().SetCollapsed(G("G"), false);
  strip.Remove({"e"});
  EXPECT_FALSE(strip.organizer().SetCollapsed(G("G"), true));
}

TEST(TabOrganizerTest, ActivatingHiddenTabRevealsIt) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().CreateGroup("G", {}, {T("a")}));
  ASSERT_TRUE(strip.organizer().AddPanel("work", 1));
  ASSERT_TRUE(strip.organizer().MoveNode(G("G"), {.panel = "work"}));
  strip.Activate("e");
  ASSERT_TRUE(strip.organizer().SetCollapsed(T("b"), true));
  ASSERT_TRUE(strip.organizer().SetCollapsed(G("G"), true));
  EXPECT_EQ(Draw(strip, "work"), "G+4");

  strip.Activate("c");
  EXPECT_EQ(strip.organizer().current_panel(), "work");
  EXPECT_EQ(Draw(strip, "work"), "G{ a[ b[ c ] d ] }");
}

TEST(TabOrganizerTest, SwitchingPanelReturnsToLastActiveTab) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().AddPanel("work", 1));
  ASSERT_TRUE(strip.organizer().MoveNode(T("b"), {.panel = "work"}));
  strip.Activate("c");
  strip.Activate("d");
  EXPECT_TRUE(strip.organizer().SetCurrentPanel("work"));
  EXPECT_EQ(strip.strip().active, "c");
  EXPECT_TRUE(strip.organizer().SetCurrentPanel(kDefaultPanelId));
  EXPECT_EQ(strip.strip().active, "d");
}

TEST(TabOrganizerTest, NestsAndUngroupsGroups) {
  FakeStrip strip;
  AddBranch(strip);
  EXPECT_TRUE(strip.organizer().CreateGroup("outer", {}, {T("a"), T("e")}));
  EXPECT_TRUE(
      strip.organizer().CreateGroup("inner", {.title = "Inner"}, {T("a")}));
  EXPECT_TRUE(strip.organizer().CreateGroup("deep", {}, {T("a")}));
  EXPECT_EQ(Draw(strip), "outer{ inner{ deep{ a[ b[ c ] d ] } } e }");
  EXPECT_EQ(strip.tabs()[0].group, "outer");

  // The inner group becomes a native one.
  EXPECT_TRUE(strip.organizer().Ungroup("outer"));
  strip.Check();
  EXPECT_EQ(Draw(strip), "inner{ deep{ a[ b[ c ] d ] } } e");
  EXPECT_EQ(strip.tabs()[0].group, "inner");
  EXPECT_EQ(strip.strip().groups.at("inner").title, "Inner");
  EXPECT_TRUE(strip.tabs()[4].group.empty());
}

TEST(TabOrganizerTest, GroupingChildTabMovesItOutOfItsTree) {
  FakeStrip strip;
  AddBranch(strip);
  EXPECT_TRUE(strip.organizer().CreateGroup("G", {}, {T("b"), T("e")}));
  EXPECT_EQ(Draw(strip), "a[ d ] G{ b[ c ] e }");
  strip.Check();
}

TEST(TabOrganizerTest, NativeMovesStand) {
  FakeStrip strip;
  AddBranch(strip);
  // Out of the branch, taking nothing along.
  strip.Move(strip.IndexOf("b"), 4);
  EXPECT_EQ(strip.Order(), "a c d e b");
  EXPECT_EQ(Draw(strip), "a[ c d ] e b");
  // Into it.
  strip.Move(strip.IndexOf("e"), 1);
  EXPECT_EQ(strip.Order(), "a e c d b");
  EXPECT_EQ(Draw(strip), "a[ e c d ] b");
}

TEST(TabOrganizerTest, NativeSwapUsesReportedTab) {
  FakeStrip strip;
  AddBranch(strip);
  // d and e trade places either way.
  strip.Move(strip.IndexOf("d"), 4);
  EXPECT_EQ(Draw(strip), "a[ b[ c ] ] e d");
}

TEST(TabOrganizerTest, SplitsMoveTogetherAndHaveNoChildren) {
  FakeStrip strip;
  AddBranch(strip);
  strip.Append("f");
  strip.Split(strip.IndexOf("e"), "s");
  EXPECT_TRUE(strip.organizer().MoveNode(T("f"), {.parent = T("a")}));
  EXPECT_EQ(Draw(strip), "a[ b[ c ] d e f ]");
  EXPECT_TRUE(strip.organizer().MoveNode(T("b"), {.parent = T("e")}));
  EXPECT_EQ(Draw(strip), "a[ d e f b[ c ] ]");
  strip.Check();
}

TEST(TabOrganizerTest, RowsHaveInheritedColors) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().CreateGroup("G", {.color = 3}, {T("a")}));
  ASSERT_TRUE(strip.organizer().SetTabColor("b", 5));
  std::map<std::string, std::optional<int>> colors;
  for (const Row& row : strip.organizer().GetRows()) {
    colors[row.node.id] = row.color;
  }
  EXPECT_EQ(colors["a"], 3);
  EXPECT_EQ(colors["b"], 5);
  EXPECT_EQ(colors["c"], 3);
  EXPECT_EQ(colors["e"], std::nullopt);
}

TEST(TabOrganizerTest, RemovingPanelKeepsItsTabs) {
  FakeStrip strip;
  AddBranch(strip);
  ASSERT_TRUE(strip.organizer().AddPanel("work", 1));
  ASSERT_TRUE(strip.organizer().MoveNode(T("a"), {.panel = "work"}));
  ASSERT_TRUE(strip.organizer().SetCurrentPanel("work"));
  EXPECT_TRUE(strip.organizer().RemovePanel("work"));
  EXPECT_EQ(strip.organizer().current_panel(), kDefaultPanelId);
  EXPECT_EQ(Draw(strip), "e a[ b[ c ] d ]");
  EXPECT_FALSE(strip.organizer().RemovePanel(kDefaultPanelId));
}

TEST(TabOrganizerTest, NotifiesOnlyAboutChanges) {
  FakeStrip strip;
  AddBranch(strip);
  const int count = strip.change_count();
  strip.organizer().OnStripChanged();
  strip.Activate("e");
  EXPECT_EQ(strip.change_count(), count);
  strip.organizer().SetTabColor("a", 1);
  EXPECT_EQ(strip.change_count(), count + 1);
}

TEST(TabOrganizerTest, RestoresTabReopenedInItsPlace) {
  FakeStrip strip;
  AddBranch(strip);
  const TabRecord record = strip.tree().GetRecord("c");
  strip.Remove({"c"});
  strip.Insert("new", 2);
  strip.RestoreRecords({{"new", record}});
  EXPECT_EQ(Draw(strip), "a[ b[ c ] d ] e");
}

TEST(TabOrganizerTest, RestoringShowsOnlyTheActiveTab) {
  FakeStrip source;
  for (const char* id : {"a", "b", "c", "pin"}) {
    source.Append(id);
  }
  source.SetPinned(3, true);
  ASSERT_TRUE(source.organizer().CreateGroup("G", {}, {T("a"), T("b")}));
  ASSERT_TRUE(source.organizer().CreateGroup("H", {}, {T("a"), T("b")}));
  ASSERT_TRUE(source.organizer().MoveNode(T("b"), {.parent = T("a")}));
  source.Activate("c");
  ASSERT_TRUE(source.organizer().SetCollapsed(T("a"), true));
  ASSERT_TRUE(source.organizer().SetCollapsed(G("H"), true));
  ASSERT_EQ(Draw(source), "G{ H+2 } c");

  FakeStrip restored;
  restored.Restore(source, "pin");
  EXPECT_EQ(Draw(restored), "G{ H+2 } c");

  FakeStrip reopened;
  reopened.Restore(source, "b");
  EXPECT_EQ(Draw(reopened), "G{ H{ a[ b ] } } c");
}

TEST(TabOrganizerTest, RestoringBringsPanelsBack) {
  FakeStrip strip;
  for (const char* id : {"1", "2", "3"}) {
    strip.Append(id);
  }
  // The order of the ids isn't the order of the panels.
  strip.RestoreRecords({{"1", {.id = "a", .panel = kDefaultPanelId}},
                        {"2", {.id = "z", .panel = "work"}},
                        {"3", {.id = "b", .panel = "play"}}});
  EXPECT_EQ(strip.tree().panels(),
            (std::vector<PanelId>{kDefaultPanelId, "work", "play"}));
  EXPECT_EQ(Draw(strip, "work"), "z");
  EXPECT_EQ(Draw(strip, "play"), "b");
}

TEST(TabOrganizerTest, RestoringReplacesEmptyFirstPanel) {
  FakeStrip strip;
  strip.Append("1");
  strip.RestoreRecords({{"1", {.id = "a", .panel = "work"}}});
  EXPECT_EQ(strip.tree().panels(), std::vector<PanelId>{"work"});
  EXPECT_EQ(strip.organizer().current_panel(), "work");
}

TEST(TabOrganizerTest, ReopeningTabKeepsEmptyPanel) {
  FakeStrip strip;
  strip.Append("pinned");
  strip.SetPinned(0, true);
  strip.Append("1");
  strip.RestoreRecords({{"1", {.id = "a", .panel = "work"}}});
  EXPECT_EQ(strip.tree().panels(),
            (std::vector<PanelId>{kDefaultPanelId, "work"}));
}

TEST(TabOrganizerTest, TabMovedOutOfPanelIsNotItsLastActiveTab) {
  FakeStrip strip;
  for (const char* id : {"a", "b", "c"}) {
    strip.Append(id);
  }
  ASSERT_TRUE(strip.organizer().AddPanel("work", 1));
  ASSERT_TRUE(strip.organizer().MoveNode(T("b"), {.panel = "work"}));
  ASSERT_TRUE(strip.organizer().MoveNode(T("c"), {.panel = "work"}));
  strip.Activate("c");
  strip.Activate("a");
  strip.Append("new");
  strip.Activate("new");
  ASSERT_EQ(strip.organizer().current_panel(), "work");
  ASSERT_TRUE(strip.organizer().MoveNode(T("new"), {.panel = kDefaultPanelId}));
  ASSERT_TRUE(strip.organizer().SetCurrentPanel(kDefaultPanelId));

  ASSERT_TRUE(strip.organizer().SetCurrentPanel("work"));
  EXPECT_EQ(strip.GetStrip().active, "c");
}

TEST(TabOrganizerTest, RestoringBetweenOtherTabsAddsNoEmptyPanel) {
  FakeStrip strip;
  for (const char* id : {"a", "1", "c"}) {
    strip.Append(id);
  }
  strip.RestoreRecords({{"1", {.id = "b", .panel = "gone"}}});
  EXPECT_EQ(strip.tree().panels(), std::vector<PanelId>{kDefaultPanelId});
  EXPECT_EQ(Draw(strip), "a b c");
}

TEST(TabOrganizerTest, DamagedRecordsRestoreFlatInFirstPanel) {
  FakeStrip strip;
  strip.organizer().AddPanel("work", 1);
  for (const char* id : {"1", "2", "3"}) {
    strip.Append(id);
  }
  strip.RestoreRecords({{"1", {.id = "a", .parent = "b"}},
                        {"2", {.id = "b", .parent = "b"}},
                        // The id is taken.
                        {"3", {.id = "a", .parent = "missing"}}});
  EXPECT_EQ(Draw(strip), "a b 3");
}

TEST(TabOrganizerTest, RecordsSurviveSerialization) {
  const TabRecord record = {
      .id = "id",
      .parent = "3:x",
      .panel = "",
      .color = 4,
      .collapsed = true,
      .nested_groups = {{"g", {"T\xC3\xAAte: 1:\n", 2, true}}, {"h", {}}}};
  const std::string data = SerializeTabRecord(record);
  EXPECT_EQ(ParseTabRecord(data), record);

  for (size_t i = 0; i < data.size(); ++i) {
    EXPECT_FALSE(ParseTabRecord(data.substr(0, i)) == record);
  }
  EXPECT_FALSE(ParseTabRecord(""));
  EXPECT_FALSE(ParseTabRecord("garbage"));
  EXPECT_FALSE(ParseTabRecord("99999999999999999999999:x"));
  EXPECT_FALSE(ParseTabRecord("1:2" + data.substr(3)));
}

class TabOrganizerRandomTest : public testing::TestWithParam<int> {
 protected:
  int Random(int count) {
    return std::uniform_int_distribution<int>(0, count - 1)(random_);
  }
  std::string NewId(const char* prefix) {
    return prefix + std::to_string(next_id_++);
  }
  const StripTab& AnyTab(FakeStrip& strip) {
    return strip.tabs()[Random(strip.tabs().size())];
  }
  NodeId AnyNode(FakeStrip& strip) {
    const auto& groups = strip.tree().groups();
    if (!groups.empty() && Random(3) == 0) {
      return G(std::next(groups.begin(), Random(groups.size()))->first);
    }
    return T(AnyTab(strip).id);
  }
  PanelId AnyPanel(FakeStrip& strip) {
    return strip.tree().panels()[Random(strip.tree().panels().size())];
  }

  void NativeStep(FakeStrip& strip, std::set<TabId>& expected) {
    const int count = strip.tabs().size();
    const int index = Random(count);
    const StripTab tab = strip.tabs()[index];
    switch (Random(10)) {
      case 0:
      case 1: {
        const TabId id = NewId("t");
        strip.Insert(id, tab.group.empty() ? count : index, tab.group);
        expected.insert(id);
        break;
      }
      case 2:
        if (count > 3) {
          std::set<TabId> closed = {tab.id, AnyTab(strip).id};
          strip.Remove(closed);
          std::erase_if(expected,
                        [&](const TabId& id) { return closed.contains(id); });
        }
        break;
      case 3:
      case 4:
        strip.Move(index, Random(count));
        break;
      case 5:
        if (Random(3) == 0) {
          strip.SetPinned(index, !tab.pinned);
        }
        break;
      case 6: {
        // Group a run of ungrouped tabs, or ungroup a whole group.
        int end = index;
        if (tab.pinned) {
          break;
        }
        if (!tab.group.empty()) {
          int begin = index;
          while (begin > 0 && strip.tabs()[begin - 1].group == tab.group) {
            --begin;
          }
          while (end < count && strip.tabs()[end].group == tab.group) {
            ++end;
          }
          strip.SetGroup(begin, end, "");
          break;
        }
        while (end < count && end < index + 4 &&
               strip.tabs()[end].group.empty()) {
          ++end;
        }
        strip.SetGroup(index, end, NewId("g"));
        break;
      }
      case 7: {
        // Move a whole native group.
        if (tab.group.empty()) {
          break;
        }
        int begin = index;
        int end = index;
        while (begin > 0 && strip.tabs()[begin - 1].group == tab.group) {
          --begin;
        }
        while (end < count && strip.tabs()[end].group == tab.group) {
          ++end;
        }
        std::vector<StripTab> rest = strip.tabs();
        rest.erase(rest.begin() + begin, rest.begin() + end);
        std::vector<int> targets;
        for (int i = strip.PinCount(); i <= static_cast<int>(rest.size());
             ++i) {
          const bool inside = i > 0 && i < static_cast<int>(rest.size());
          if (!inside ||
              ((rest[i].group.empty() || rest[i - 1].group != rest[i].group) &&
               (rest[i].split.empty() || rest[i - 1].split != rest[i].split))) {
            targets.push_back(i);
          }
        }
        strip.MoveBlock(begin, end, targets[Random(targets.size())]);
        break;
      }
      case 8:
        if (index + 1 < count && tab.split.empty() &&
            strip.tabs()[index + 1].split.empty() &&
            strip.tabs()[index + 1].group == tab.group &&
            strip.tabs()[index + 1].pinned == tab.pinned) {
          strip.Split(index, NewId("s"));
        }
        break;
      case 9:
        if (!tab.group.empty() && Random(2) == 0) {
          strip.SetVisuals(tab.group, {.title = NewId("n"),
                                       .color = Random(9),
                                       .collapsed = Random(2) == 0});
        } else {
          // Moving or collapsing natively can hide the active tab.
          const bool was_active = strip.strip().active == tab.id;
          strip.Activate(tab.id);
          EXPECT_TRUE(was_active ||
                      strip.tree().GetCollapsedAncestors(tab.id).empty());
        }
        break;
    }
  }

  void OrganizerStep(FakeStrip& strip, std::set<TabId>& expected) {
    TabOrganizer& organizer = strip.organizer();
    const NodeId node = AnyNode(strip);
    switch (Random(10)) {
      case 0:
      case 1:
      case 2:
      case 3: {
        Destination destination;
        if (Random(4) != 0) {
          destination.parent = AnyNode(strip);
        } else {
          destination.panel = AnyPanel(strip);
        }
        if (Random(3) == 0) {
          destination.before = AnyNode(strip);
        }
        const TabTree before = strip.tree();
        if (!organizer.MoveNode(node, destination)) {
          EXPECT_EQ(strip.tree(), before);
        }
        break;
      }
      case 4: {
        std::vector<NodeId> nodes = {node};
        while (Random(2) == 0) {
          nodes.push_back(AnyNode(strip));
        }
        const GroupId id = NewId("G");
        if (organizer.CreateGroup(id, {.title = id, .color = 1}, nodes)) {
          const std::vector<TabId> grouped = strip.tree().GetTabs(G(id));
          for (const NodeId& member : nodes) {
            for (const TabId& tab : strip.tree().GetTabs(member)) {
              EXPECT_TRUE(std::ranges::contains(grouped, tab));
            }
          }
        }
        break;
      }
      case 5:
        if (!node.is_tab() && Random(2) == 0) {
          EXPECT_TRUE(organizer.Ungroup(node.id));
        }
        break;
      case 6:
        organizer.SetCollapsed(node, Random(3) != 0);
        break;
      case 7: {
        const std::vector<TabId> closed = organizer.GetTabsToClose(node);
        if (closed.size() + 3 < strip.tabs().size() && Random(2) == 0) {
          organizer.Close(node);
          for (const TabId& id : closed) {
            expected.erase(id);
          }
        }
        break;
      }
      case 8:
        if (strip.tree().panels().size() < 4) {
          EXPECT_TRUE(organizer.AddPanel(NewId("p"), Random(4)));
        } else if (Random(3) == 0) {
          EXPECT_TRUE(organizer.RemovePanel(AnyPanel(strip)));
        } else {
          EXPECT_TRUE(organizer.SetCurrentPanel(AnyPanel(strip)));
        }
        break;
      case 9:
        if (node.is_tab()) {
          EXPECT_TRUE(organizer.SetTabColor(node.id, Random(9)));
        }
        break;
    }
  }

 private:
  std::mt19937 random_{static_cast<unsigned>(GetParam())};
  int next_id_ = 0;
};

TEST_P(TabOrganizerRandomTest, KeepsRulesAndTabs) {
  FakeStrip strip;
  std::set<TabId> expected;
  for (int i = 0; i < 8; ++i) {
    const TabId id = NewId("t");
    strip.Append(id);
    expected.insert(id);
  }

  for (int step = 0; step < 400; ++step) {
    SCOPED_TRACE(testing::Message() << "step " << step);
    if (Random(2) == 0) {
      NativeStep(strip, expected);
    } else {
      OrganizerStep(strip, expected);
    }
    strip.Check();

    std::set<TabId> actual;
    for (const TabTree::Tab& tab : strip.tree().tabs()) {
      actual.insert(tab.id);
    }
    ASSERT_EQ(actual, expected);

    // There's nothing to repair in a strip that already matches.
    const TabTree before = strip.tree();
    strip.organizer().OnStripChanged();
    ASSERT_EQ(strip.tree(), before);

    if (step % 20 == 0) {
      FakeStrip restored;
      restored.Restore(strip);
      for (const StripTab& tab : strip.tabs()) {
        ASSERT_EQ(restored.tree().GetRecord(tab.id),
                  strip.tree().GetRecord(tab.id));
      }
    }
    if (HasFailure()) {
      return;
    }
  }
}

// Records that are garbage or belong to another window never lose a tab.
TEST_P(TabOrganizerRandomTest, SurvivesWrongRecords) {
  FakeStrip source;
  std::set<TabId> ids;
  for (int i = 0; i < 10; ++i) {
    source.Append(NewId("t"));
  }
  for (int i = 0; i < 100; ++i) {
    OrganizerStep(source, ids);
  }

  FakeStrip strip;
  for (int i = 0; i < 20; ++i) {
    const TabId id = NewId("n");
    strip.Insert(id, Random(i + 1));
    TabRecord record = source.tree().GetRecord(AnyTab(source).id);
    if (Random(2) == 0) {
      record.parent = AnyTab(source).id;
    }
    if (Random(3) == 0) {
      std::ranges::reverse(record.nested_groups);
    }
    strip.RestoreRecords({{id, record}});
    if (Random(3) == 0) {
      const int index = Random(i + 1);
      if (strip.tabs()[index].group.empty()) {
        strip.SetGroup(index, index + 1, NewId("g"));
      }
      strip.RestoreRecords({{strip.tabs()[index].id, record}});
    }
    ASSERT_EQ(strip.tree().tabs().size(), static_cast<size_t>(i + 1));
    if (HasFailure()) {
      return;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Seeds, TabOrganizerRandomTest, testing::Range(0, 200));

}  // namespace
}  // namespace tab_tree
