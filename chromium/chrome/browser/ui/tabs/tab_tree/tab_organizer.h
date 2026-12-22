// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_H_
#define CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_H_

#include <map>
#include <optional>
#include <vector>

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"

namespace tab_tree {

// Keeps a window's TabTree and its native strip in step. Edits change the tree
// first and then move the native tabs; native changes are always accepted and
// repaired around.
class TabOrganizer {
 public:
  // What closing a tab with collapsed children does.
  enum class CloseCollapsedParent {
    kCloseBranch,
    // Same as for an expanded parent.
    kPromoteChildren,
  };

  struct Options {
    CloseCollapsedParent close_collapsed_parent =
        CloseCollapsedParent::kCloseBranch;
  };

  // The native strip. Except for OnOrganizationChanged(), these are expected to
  // result in OnStripChanged().
  class Delegate {
   public:
    virtual StripSnapshot GetStrip() const = 0;
    virtual void MoveTabs(const NativeMove& move) = 0;
    // Called while handling OnStripChanged() too, so it may be asynchronous.
    virtual void SetGroupVisuals(const GroupId& group,
                                 const GroupVisuals& visuals) = 0;
    virtual void CloseTabs(const std::vector<TabId>& tabs) = 0;
    virtual void ActivateTab(const TabId& tab) = 0;
    virtual void OnOrganizationChanged() = 0;

   protected:
    virtual ~Delegate() = default;
  };

  explicit TabOrganizer(Delegate& delegate);
  TabOrganizer(Delegate& delegate, const Options& options);
  TabOrganizer(const TabOrganizer&) = delete;
  TabOrganizer& operator=(const TabOrganizer&) = delete;
  ~TabOrganizer();

  const TabTree& tree() const { return tree_; }
  const PanelId& current_panel() const { return current_panel_; }
  // The visible rows of the current panel.
  std::vector<Row> GetRows() const { return tree_.GetRows(current_panel_); }

  void set_options(const Options& options) { options_ = options; }

  // Called after any native change. `moved` is the tab that was reported as
  // moved, if any.
  void OnStripChanged(const TabId& moved = TabId());

  // Applies saved data to tabs that are already in the strip, by their current
  // id, and shows the active tab. Restore tabs that belong together in one
  // call. Returns the new ids by old id.
  std::map<TabId, TabId> RestoreTabs(const std::map<TabId, TabRecord>& records);

  // These return false and change nothing if the edit isn't possible. They must
  // not be called while the native strip is notifying about a change.
  bool MoveNode(const NodeId& node, const Destination& destination);
  bool CreateGroup(const GroupId& id,
                   const GroupVisuals& visuals,
                   const std::vector<NodeId>& nodes);
  bool Ungroup(const GroupId& id);
  // If this hides the active tab, the branch's top tab or a tab near the group
  // becomes active. Fails if there is no such tab.
  bool SetCollapsed(const NodeId& node, bool collapsed);
  bool SetTabColor(const TabId& id, std::optional<int> color);
  bool SetGroupVisuals(const GroupId& id, const GroupVisuals& visuals);
  bool AddPanel(const PanelId& id, size_t index);
  bool RemovePanel(const PanelId& id);
  // Activates the panel's last active tab, unless a pinned tab is active.
  bool SetCurrentPanel(const PanelId& id);
  bool Close(const NodeId& node);

  // What Close() would close.
  std::vector<TabId> GetTabsToClose(const NodeId& node) const;

 private:
  template <typename Edit>
  bool ApplyEdit(const Edit& edit);
  void Sync(const TabId& moved);
  // Shows the tab if it just became active.
  void UpdateActiveTab(const TabId& active);
  void Reveal(const TabId& id);
  bool IsNativeGroup(const GroupId& id) const;
  // The closest tab outside of `group` that is in the same panel and visible.
  std::optional<TabId> FindVisibleTabNear(const GroupId& group) const;

  const raw_ref<Delegate> delegate_;
  Options options_;
  TabTree tree_;
  PanelId current_panel_ = kDefaultPanelId;
  TabId active_;
  std::map<PanelId, TabId> last_active_;
  bool applying_edit_ = false;
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_H_
