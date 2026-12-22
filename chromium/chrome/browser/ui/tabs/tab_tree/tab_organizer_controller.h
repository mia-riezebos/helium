// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_CONTROLLER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_organizer.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class TabStripModel;

namespace content {
class WebContents;
}  // namespace content

namespace tab_tree {

// Connects a window's TabOrganizer to its TabStripModel and saves the
// organization in the session. Ids of native groups are TabGroupId strings.
class TabOrganizerController : public TabStripModelObserver,
                               public TabOrganizer::Delegate {
 public:
  DECLARE_USER_DATA(TabOrganizerController);

  // Returns null if the feature is off or the window can't have tab groups.
  static std::unique_ptr<TabOrganizerController> MaybeCreate(
      BrowserWindowInterface& browser);

  explicit TabOrganizerController(BrowserWindowInterface& browser);
  TabOrganizerController(const TabOrganizerController&) = delete;
  TabOrganizerController& operator=(const TabOrganizerController&) = delete;
  ~TabOrganizerController() override;

  static TabOrganizerController* From(BrowserWindowInterface* browser);

  // Keeps a restored tab's data until all tabs restored with it are in the
  // strip.
  static void StashRestoredData(
      content::WebContents* contents,
      const std::map<std::string, std::string>& extra_data);
  static std::map<std::string, std::string> GetSessionExtraData(
      content::WebContents* contents);

  TabOrganizer& organizer() { return organizer_; }
  BrowserWindowInterface& browser() { return *browser_; }

  const TabId& GetTabId(const tabs::TabInterface& tab) const;
  // Returns null if the tab isn't in this window anymore.
  tabs::TabInterface* FindTab(const TabId& id) const;

  // Closes native groups as a whole, so that they can be reopened as one.
  void CloseBranch(const NodeId& node);

  // Runs after the organization, the active tab or how a tab looks changed. It
  // never runs while the strip is notifying, and combines changes made in quick
  // succession.
  base::CallbackListSubscription AddChangedCallback(
      base::RepeatingClosure callback);
  base::WeakPtr<TabOrganizerController> GetWeakPtr();

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabChangedAt(tabs::TabInterface* tab,
                      TabChangeType change_type) override;
  void OnTabPinnedStateChanged(tabs::TabInterface* tab, int index) override;
  void TabGroupedStateChanged(TabStripModel* tab_strip_model,
                              std::optional<tab_groups::TabGroupId> old_group,
                              std::optional<tab_groups::TabGroupId> new_group,
                              tabs::TabInterface* tab,
                              int index) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;
  void WillCloseAllTabs(TabStripModel* tab_strip_model) override;
  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override;

  // TabOrganizer::Delegate:
  StripSnapshot GetStrip() const override;
  void MoveTabs(const NativeMove& move) override;
  void SetGroupVisuals(const GroupId& group,
                       const GroupVisuals& visuals) override;
  void CloseTabs(const std::vector<TabId>& tabs) override;
  void ActivateTab(const TabId& tab) override;
  void OnOrganizationChanged() override;

 private:
  struct TabState {
    TabId id;
    // What the session has for this tab.
    int32_t saved_session_id = 0;
    std::string saved_data;
  };

  // Gives the tab an id if it has none.
  TabState& GetState(const tabs::TabInterface& tab) const;
  int GetIndex(const TabId& id) const;

  void OnStripChanged(const TabId& moved = TabId());
  void SetGroupVisualsNow(const GroupId& group, const GroupVisuals& visuals);
  void MoveTabsOneByOne(const NativeMove& move,
                        std::optional<tab_groups::TabGroupId> group);

  // Restores and saves in one go once the strip has settled.
  void Update();
  void ApplyRestoredData();
  // Tabs added to the end of the strip end up in the last panel. Moves them to
  // the one they were opened in.
  void MoveNewTab(const TabId& tab, const PanelId& panel);
  void ScheduleNotification();
  void NotifyChanged();
  void Save();

  const raw_ref<BrowserWindowInterface> browser_;
  const raw_ref<TabStripModel> model_;
  // Tabs get their state when they are first seen, which can be while reading
  // the strip.
  mutable std::map<tabs::TabHandle, TabState> states_;
  TabOrganizer organizer_;
  bool update_scheduled_ = false;
  bool notification_scheduled_ = false;
  base::RepeatingClosureList changed_callbacks_;
  // TabStripModel::closing_all() stays true if closing is canceled.
  bool closing_all_ = false;

  ui::ScopedUnownedUserData<TabOrganizerController> scoped_unowned_user_data_;
  base::WeakPtrFactory<TabOrganizerController> weak_factory_{this};
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_ORGANIZER_CONTROLLER_H_
