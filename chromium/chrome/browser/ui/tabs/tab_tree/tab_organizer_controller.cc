// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_tree/tab_organizer_controller.h"

#include <algorithm>
#include <iterator>
#include <ranges>
#include <set>
#include <utility>

#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/token.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_tree/features.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_record_serialization.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"

namespace tab_tree {

namespace {

// Session extra data key.
constexpr char kTabRecordKey[] = "helium.tab_organizer";

class RestoredData : public content::WebContentsUserData<RestoredData> {
 public:
  ~RestoredData() override = default;

  const std::string& data() const { return data_; }

 private:
  friend class content::WebContentsUserData<RestoredData>;

  RestoredData(content::WebContents* contents, std::string data)
      : content::WebContentsUserData<RestoredData>(*contents),
        data_(std::move(data)) {}

  const std::string data_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(RestoredData);

std::optional<tab_groups::TabGroupId> ParseGroupId(const GroupId& id) {
  return tab_groups::TabGroupId::FromOptionalToken(base::Token::FromString(id));
}

GroupVisuals FromNative(const tab_groups::TabGroupVisualData& visuals) {
  return {.title = base::UTF16ToUTF8(visuals.title()),
          .color = static_cast<int>(visuals.color()),
          .collapsed = visuals.is_collapsed()};
}

tab_groups::TabGroupVisualData ToNative(const GroupVisuals& visuals) {
  // This constructor replaces unknown colors.
  return tab_groups::TabGroupVisualData(base::UTF8ToUTF16(visuals.title),
                                        static_cast<uint32_t>(visuals.color),
                                        visuals.collapsed);
}

}  // namespace

DEFINE_USER_DATA(TabOrganizerController);

// static
std::unique_ptr<TabOrganizerController> TabOrganizerController::MaybeCreate(
    BrowserWindowInterface& browser) {
  if (!base::FeatureList::IsEnabled(kTabOrganizer) ||
      browser.GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
      !browser.GetTabStripModel()->SupportsTabGroups()) {
    return nullptr;
  }
  return std::make_unique<TabOrganizerController>(browser);
}

TabOrganizerController::TabOrganizerController(BrowserWindowInterface& browser)
    : browser_(browser),
      model_(*browser.GetTabStripModel()),
      organizer_(*this),
      scoped_unowned_user_data_(browser.GetUnownedUserDataHost(), *this) {
  model_->AddObserver(this);
  OnStripChanged();
}

TabOrganizerController::~TabOrganizerController() = default;

// static
TabOrganizerController* TabOrganizerController::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
void TabOrganizerController::StashRestoredData(
    content::WebContents* contents,
    const std::map<std::string, std::string>& extra_data) {
  if (!base::FeatureList::IsEnabled(kTabOrganizer)) {
    return;
  }
  if (const std::string* data = base::FindOrNull(extra_data, kTabRecordKey)) {
    RestoredData::CreateForWebContents(contents, *data);
  }
}

// static
std::map<std::string, std::string> TabOrganizerController::GetSessionExtraData(
    content::WebContents* contents) {
  if (!base::FeatureList::IsEnabled(kTabOrganizer)) {
    return {};
  }
  if (const auto* restored = RestoredData::FromWebContents(contents)) {
    return {{kTabRecordKey, restored->data()}};
  }

  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(contents);
  TabOrganizerController* const controller =
      tab ? From(tab->GetBrowserWindowInterface()) : nullptr;
  if (!controller) {
    return {};
  }
  const TabTree& tree = controller->organizer_.tree();
  const TabId& id = controller->GetState(*tab).id;
  if (!tree.FindTab(id)) {
    return {};
  }
  return {{kTabRecordKey, SerializeTabRecord(tree.GetRecord(id))}};
}

const TabId& TabOrganizerController::GetTabId(
    const tabs::TabInterface& tab) const {
  return GetState(tab).id;
}

void TabOrganizerController::CloseBranch(const NodeId& node) {
  if (!node.is_tab()) {
    const std::optional<tab_groups::TabGroupId> group = ParseGroupId(node.id);
    if (group && model_->group_model()->ContainsTabGroup(*group) &&
        !model_->IsEphemeralTabGroup(*group)) {
      model_->CloseAllTabsInGroup(*group);
      return;
    }
  }
  CloseTabs(organizer_.tree().GetTabs(node));
}

base::CallbackListSubscription TabOrganizerController::AddChangedCallback(
    base::RepeatingClosure callback) {
  return changed_callbacks_.Add(std::move(callback));
}

base::WeakPtr<TabOrganizerController> TabOrganizerController::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void TabOrganizerController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  const PanelId panel = organizer_.current_panel();
  ScheduleNotification();
  OnStripChanged(change.type() == TabStripModelChange::kMoved
                     ? GetState(*change.GetMove()->tab).id
                     : TabId());
  if (change.type() == TabStripModelChange::kInserted && !closing_all_) {
    const auto& inserted = change.GetInsert()->contents.back();
    const TabId& id = GetState(*inserted.tab).id;
    const TabTree::Tab* const tab = organizer_.tree().FindTab(id);
    // Restored tabs go back to their own panel.
    if (inserted.index == model_->count() - 1 && tab && !tab->pinned &&
        tab->panel != panel &&
        !RestoredData::FromWebContents(inserted.contents)) {
      // The strip can't be changed while it's notifying.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&TabOrganizerController::MoveNewTab,
                                    weak_factory_.GetWeakPtr(), id, panel));
    }
  }
  if (change.type() == TabStripModelChange::kReplaced) {
    // The new contents have nothing saved yet.
    OnOrganizationChanged();
  }
}

void TabOrganizerController::OnTabChangedAt(tabs::TabInterface* tab,
                                            TabChangeType change_type) {
  ScheduleNotification();
}

void TabOrganizerController::OnTabPinnedStateChanged(tabs::TabInterface* tab,
                                                     int index) {
  OnStripChanged();
}

void TabOrganizerController::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabInterface* tab,
    int index) {
  OnStripChanged();
}

void TabOrganizerController::OnTabGroupChanged(const TabGroupChange& change) {
  OnStripChanged();
}

void TabOrganizerController::OnSplitTabChanged(const SplitTabChange& change) {
  OnStripChanged();
}

void TabOrganizerController::WillCloseAllTabs(TabStripModel* tab_strip_model) {
  closing_all_ = true;
}

void TabOrganizerController::CloseAllTabsStopped(TabStripModel* tab_strip_model,
                                                 CloseAllStoppedReason reason) {
  if (reason == kCloseAllCanceled) {
    closing_all_ = false;
    OnStripChanged();
  }
}

StripSnapshot TabOrganizerController::GetStrip() const {
  StripSnapshot strip;
  for (const tabs::TabInterface* tab : *model_) {
    StripTab& strip_tab = strip.tabs.emplace_back();
    strip_tab.id = GetState(*tab).id;
    strip_tab.pinned = tab->IsPinned();
    if (const auto split = tab->GetSplit()) {
      strip_tab.split = split->ToString();
    }
    if (const auto group = tab->GetGroup()) {
      strip_tab.group = group->ToString();
      if (!strip.groups.contains(strip_tab.group) &&
          model_->group_model()->ContainsTabGroup(*group)) {
        strip.groups.emplace(
            strip_tab.group,
            FromNative(
                *model_->group_model()->GetTabGroup(*group)->visual_data()));
      }
    }
  }
  if (const tabs::TabInterface* const active = model_->GetActiveTab()) {
    strip.active = GetState(*active).id;
  }
  return strip;
}

void TabOrganizerController::MoveTabs(const NativeMove& move) {
  if (move.native_group.empty()) {
    MoveTabsOneByOne(move, std::nullopt);
    return;
  }

  const TabGroupModel& groups = *model_->group_model();
  std::optional<tab_groups::TabGroupId> group = ParseGroupId(move.native_group);
  if (!group || !groups.ContainsTabGroup(*group)) {
    // Restoring a window twice gives nested groups the same id in both, but
    // native ids have to be unique across windows.
    if (!group || tab_groups::SavedTabGroupUtils::GetTabGroupWithId(*group)) {
      group = tab_groups::TabGroupId::GenerateNew();
    }
    std::vector<int> indices;
    for (const TabId& id : move.tabs) {
      indices.push_back(GetIndex(id));
    }
    model_->AddToGroupForRestore(indices, *group);
    model_->ChangeTabGroupVisuals(*group, ToNative(move.visuals),
                                  /*is_customized=*/true);
  }

  if (groups.GetTabGroup(*group)->tab_count() ==
          static_cast<int>(move.tabs.size()) &&
      model_->GetTabAtIndex(GetIndex(move.tabs[0]))->GetGroup() == group) {
    model_->MoveGroupTo(*group, move.index);
  } else {
    MoveTabsOneByOne(move, group);
  }
}

void TabOrganizerController::MoveTabsOneByOne(
    const NativeMove& move,
    std::optional<tab_groups::TabGroupId> group) {
  // Split tabs move together.
  std::vector<std::vector<tabs::TabInterface*>> units;
  for (const TabId& id : move.tabs) {
    tabs::TabInterface* const tab = FindTab(id);
    if (!units.empty() && tab->GetSplit() &&
        units.back()[0]->GetSplit() == tab->GetSplit()) {
      units.back().push_back(tab);
    } else {
      units.push_back({tab});
    }
  }

  const int count = move.tabs.size();
  const int begin = GetIndex(move.tabs[0]);
  const int end = begin + count;
  const auto get_group = [&](int index) {
    return model_->ContainsIndex(index)
               ? model_->GetTabAtIndex(index)->GetGroup()
               : std::nullopt;
  };

  // Every step has to leave native groups in one piece. That only depends on
  // the order when tabs change groups in place: start at the end that borders
  // on the new group, or that doesn't border on the rest of the old one.
  const auto old_group = get_group(begin);
  const bool backwards = move.index == begin && old_group != group &&
                         ((group && get_group(end) == group) ||
                          (old_group && get_group(begin - 1) == old_group));
  if (backwards) {
    std::ranges::reverse(units);
  }

  int offset = 0;
  for (const std::vector<tabs::TabInterface*>& unit : units) {
    const int size = unit.size();
    int index = move.index + offset;
    if (backwards) {
      index = model_->GetIndexOfTab(unit[0]);
    } else if (move.index > begin) {
      // The rest of the block is still on the left.
      index = move.index + count - size;
    }
    offset += size;

    if (size > 1) {
      model_->MoveSplitTo(*unit[0]->GetSplit(), index, /*pinned=*/false, group);
    } else {
      model_->MoveWebContentsAt(model_->GetIndexOfTab(unit[0]), index,
                                /*select_after_move=*/false, group);
    }
  }
}

void TabOrganizerController::SetGroupVisuals(const GroupId& group,
                                             const GroupVisuals& visuals) {
  // The strip can't be changed while it's notifying.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabOrganizerController::SetGroupVisualsNow,
                                weak_factory_.GetWeakPtr(), group, visuals));
}

void TabOrganizerController::SetGroupVisualsNow(const GroupId& id,
                                                const GroupVisuals& visuals) {
  const std::optional<tab_groups::TabGroupId> group = ParseGroupId(id);
  if (!group || !model_->group_model()->ContainsTabGroup(*group)) {
    return;
  }
  const GroupVisuals old =
      FromNative(*model_->group_model()->GetTabGroup(*group)->visual_data());
  model_->ChangeTabGroupVisuals(*group, ToNative(visuals),
                                /*is_customized=*/old.title != visuals.title ||
                                    old.color != visuals.color);
}

void TabOrganizerController::CloseTabs(const std::vector<TabId>& tabs) {
  // Children close first, so that they are saved for reopening while they still
  // have their parent.
  const base::WeakPtr<TabOrganizerController> self = weak_factory_.GetWeakPtr();
  for (const TabId& id : std::views::reverse(tabs)) {
    if (!self) {
      return;
    }
    if (tabs::TabInterface* const tab = FindTab(id)) {
      model_->CloseWebContents(tab->GetContents(),
                               TabCloseTypes::CLOSE_USER_GESTURE |
                                   TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
    }
  }
}

void TabOrganizerController::ActivateTab(const TabId& id) {
  if (tabs::TabInterface* const tab = FindTab(id)) {
    model_->ActivateTab(tab);
  }
}

void TabOrganizerController::OnOrganizationChanged() {
  if (!update_scheduled_) {
    update_scheduled_ = true;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&TabOrganizerController::Update,
                                  weak_factory_.GetWeakPtr()));
  }
  ScheduleNotification();
}

TabOrganizerController::TabState& TabOrganizerController::GetState(
    const tabs::TabInterface& tab) const {
  const auto [it, inserted] = states_.try_emplace(tab.GetHandle());
  if (inserted) {
    it->second.id = base::Token::CreateRandom().ToString();
  }
  return it->second;
}

tabs::TabInterface* TabOrganizerController::FindTab(const TabId& id) const {
  for (tabs::TabInterface* tab : *model_) {
    if (GetState(*tab).id == id) {
      return tab;
    }
  }
  return nullptr;
}

int TabOrganizerController::GetIndex(const TabId& id) const {
  const int index = model_->GetIndexOfTab(FindTab(id));
  CHECK_NE(index, TabStripModel::kNoTab);
  return index;
}

void TabOrganizerController::OnStripChanged(const TabId& moved) {
  // A window that closes keeps its organization, so that it can be reopened.
  if (!closing_all_) {
    organizer_.OnStripChanged(moved);
  }
}

void TabOrganizerController::Update() {
  update_scheduled_ = false;
  if (closing_all_) {
    return;
  }

  std::set<tabs::TabHandle> tabs;
  for (const tabs::TabInterface* tab : *model_) {
    tabs.insert(tab->GetHandle());
  }
  std::erase_if(states_,
                [&](const auto& state) { return !tabs.contains(state.first); });

  ApplyRestoredData();
  Save();
}

void TabOrganizerController::ApplyRestoredData() {
  std::map<TabId, TabRecord> records;
  for (const tabs::TabInterface* tab : *model_) {
    content::WebContents* const contents = tab->GetContents();
    const auto* const restored = RestoredData::FromWebContents(contents);
    if (!restored) {
      continue;
    }
    if (auto record = ParseTabRecord(restored->data())) {
      records.emplace(GetState(*tab).id, *std::move(record));
    }
    contents->RemoveUserData(RestoredData::UserDataKey());
  }
  if (records.empty()) {
    return;
  }

  const std::map<TabId, TabId> new_ids = organizer_.RestoreTabs(records);
  for (auto& [handle, state] : states_) {
    if (const TabId* const new_id = base::FindOrNull(new_ids, state.id)) {
      state.id = *new_id;
    }
  }
}

void TabOrganizerController::MoveNewTab(const TabId& tab,
                                        const PanelId& panel) {
  if (!closing_all_ &&
      organizer_.MoveNode(NodeId::Tab(tab), {.panel = panel}) &&
      GetStrip().active == tab) {
    organizer_.SetCurrentPanel(panel);
  }
}

void TabOrganizerController::ScheduleNotification() {
  if (notification_scheduled_) {
    return;
  }
  notification_scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabOrganizerController::NotifyChanged,
                                weak_factory_.GetWeakPtr()));
}

void TabOrganizerController::NotifyChanged() {
  notification_scheduled_ = false;
  if (!closing_all_) {
    changed_callbacks_.Notify();
  }
}

void TabOrganizerController::Save() {
  // Private windows have no session service.
  SessionService* const service =
      SessionServiceFactory::GetForProfile(browser_->GetProfile());
  if (!service) {
    return;
  }

  for (const tabs::TabInterface* tab : *model_) {
    TabState& state = GetState(*tab);
    const SessionID session_id =
        sessions::SessionTabHelper::IdForTab(tab->GetContents());
    if (!session_id.is_valid() || !organizer_.tree().FindTab(state.id)) {
      continue;
    }
    std::string data =
        SerializeTabRecord(organizer_.tree().GetRecord(state.id));
    if (state.saved_session_id == session_id.id() && state.saved_data == data) {
      continue;
    }
    service->AddTabExtraData(browser_->GetSessionID(), session_id,
                             kTabRecordKey, data);
    state.saved_session_id = session_id.id();
    state.saved_data = std::move(data);
  }
}

}  // namespace tab_tree
