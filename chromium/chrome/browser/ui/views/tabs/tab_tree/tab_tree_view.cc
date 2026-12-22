// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_view.h"

#include <algorithm>
#include <cmath>
#include <ranges>

#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/pickle.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/token.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_organizer.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_organizer_controller.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_drag_data.h"
#include "chrome/grit/generated_resources.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/events/event.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace tab_tree {

namespace {

constexpr int kPanelStripHeight = 24;
constexpr int kSpacing = 6;
constexpr int kRowSpacing = 2;
constexpr int kDropIndicatorHeight = 2;

enum Command {
  kNewTab,
  kReload,
  kDuplicate,
  kPin,
  kWrapInGroup,
  kNest,
  kUnnest,
  kMoveToNewPanel,
  kRename,
  kUngroup,
  kClose,
  kCloseBranch,
  kAddPanel,
  kRemovePanel,
  kMoveToPanelSubmenu,
  // One for each panel, so this has to be last.
  kMoveToFirstPanel,
};

std::optional<TabStripModel::ContextMenuCommand> GetNativeCommand(
    int command_id) {
  switch (command_id) {
    case kReload:
      return TabStripModel::CommandReload;
    case kDuplicate:
      return TabStripModel::CommandDuplicate;
    case kPin:
      return TabStripModel::CommandTogglePinned;
    default:
      return std::nullopt;
  }
}

}  // namespace

// The rows of the current panel, and where a dragged row would go.
class TabTreeView::RowList : public views::View {
  METADATA_HEADER(RowList, views::View)

 public:
  explicit RowList(TabTreeView& tree) : tree_(tree) {
    GetViewAccessibility().SetRole(ax::mojom::Role::kTree);
    GetViewAccessibility().SetName(
        l10n_util::GetStringUTF16(IDS_TAB_TREE_ACCESSIBLE_NAME));

    drop_indicator_ = AddChildView(std::make_unique<views::View>());
    drop_indicator_->SetCanProcessEventsWithinSubtree(false);
    drop_indicator_->SetBackground(views::CreateRoundedRectBackground(
        ui::kColorSysPrimary, kDropIndicatorHeight / 2));
    drop_indicator_->SetVisible(false);
  }
  ~RowList() override = default;

  const std::vector<raw_ptr<TabTreeRowView>>& rows() const { return rows_; }

  TabTreeRowView* FindRow(const NodeId& node) const {
    const auto it = std::ranges::find(rows_, node, &TabTreeRowView::node);
    return it == rows_.end() ? nullptr : it->get();
  }

  // Keeps the views of rows that remain, along with their focus.
  void SetRows(const std::vector<Row>& rows) {
    std::vector<raw_ptr<TabTreeRowView>> old_rows = std::move(rows_);
    rows_.clear();
    for (size_t i = 0; i < rows.size(); ++i) {
      const auto it =
          std::ranges::find(old_rows, rows[i].node, &TabTreeRowView::node);
      TabTreeRowView* row = nullptr;
      if (it == old_rows.end()) {
        row = AddChildViewAt(
            std::make_unique<TabTreeRowView>(rows[i].node, *tree_), i);
        row->set_context_menu_controller(&*tree_);
        row->set_drag_controller(&*tree_);
      } else {
        row = *it;
        old_rows.erase(it);
        // Views are focused in this order.
        ReorderChildView(row, i);
      }
      row->SetData(tree_->GetRowData(rows[i]));
      rows_.push_back(row);
    }
    while (!old_rows.empty()) {
      TabTreeRowView* const row = old_rows.back();
      old_rows.pop_back();
      RemoveChildViewT(row);
    }
    PreferredSizeChanged();
  }

  // Returns the row at `y` and how far down it `y` is.
  std::pair<size_t, double> GetRowAt(int y) const {
    const int row_height = GetRowHeight() + kRowSpacing;
    const int row = std::clamp<int>(y / row_height, 0, rows_.size() - 1);
    return {row, std::clamp(double(y - row * row_height) / GetRowHeight(), 0.0,
                            1.0)};
  }

  void SetDropTarget(const std::optional<DropTarget>& target) {
    for (size_t i = 0; i < rows_.size(); ++i) {
      rows_[i]->SetIsDropTarget(target && target->row == i &&
                                target->position ==
                                    DropTarget::Position::kInside);
    }
    const bool show_line =
        target && target->position != DropTarget::Position::kInside;
    drop_indicator_->SetVisible(show_line);
    if (show_line) {
      const int x = TabTreeRowView::GetIndent(target->depth, width());
      const size_t gap =
          target->row +
          (target->position == DropTarget::Position::kAfter ? 1 : 0);
      const int y =
          static_cast<int>(gap) * (GetRowHeight() + kRowSpacing) - kRowSpacing;
      drop_indicator_->SetBounds(
          x, std::clamp(y, 0, std::max(height() - kDropIndicatorHeight, 0)),
          width() - x, kDropIndicatorHeight);
    }
  }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int count = rows_.size();
    return gfx::Size(
        available_size.width().value_or(0),
        std::max(count * (GetRowHeight() + kRowSpacing) - kRowSpacing, 0));
  }
  void Layout(PassKey) override {
    int y = 0;
    for (TabTreeRowView* row : rows_) {
      row->SetBounds(0, y, width(), GetRowHeight());
      y += GetRowHeight() + kRowSpacing;
    }
  }
  bool GetDropFormats(int* formats,
                      std::set<ui::ClipboardFormatType>* types) override {
    types->insert(GetDragFormat());
    return true;
  }
  bool CanDrop(const ui::OSExchangeData& data) override {
    // Nodes of other windows have the format too.
    return tree_->dragged_node_ && data.HasCustomFormat(GetDragFormat());
  }
  int OnDragUpdated(const ui::DropTargetEvent& event) override {
    const std::optional<DropTarget> target =
        tree_->GetDropTargetAt(event.location());
    SetDropTarget(target);
    return target ? ui::DragDropTypes::DRAG_MOVE : ui::DragDropTypes::DRAG_NONE;
  }
  void OnDragExited() override { SetDropTarget(std::nullopt); }
  DropCallback GetDropCallback(const ui::DropTargetEvent& event) override {
    const std::optional<DropTarget> target =
        tree_->GetDropTargetAt(event.location());
    SetDropTarget(std::nullopt);
    return target ? tree_->CreateDropCallback(target->destination)
                  : base::NullCallback();
  }

 private:
  static int GetRowHeight() {
    return GetLayoutConstant(LayoutConstant::kVerticalTabHeight);
  }

  const raw_ref<TabTreeView> tree_;
  std::vector<raw_ptr<TabTreeRowView>> rows_;
  raw_ptr<views::View> drop_indicator_ = nullptr;
};

BEGIN_METADATA(TabTreeView, RowList)
END_METADATA

// static
std::unique_ptr<TabTreeView> TabTreeView::MaybeCreate(
    BrowserWindowInterface* browser) {
  TabOrganizerController* const controller =
      TabOrganizerController::From(browser);
  return controller ? std::make_unique<TabTreeView>(*controller) : nullptr;
}

TabTreeView::TabTreeView(TabOrganizerController& controller)
    : controller_(controller.GetWeakPtr()) {
  panel_strip_ = AddChildView(std::make_unique<TabTreePanelStrip>(*this));

  scroll_view_ = AddChildView(std::make_unique<views::ScrollView>(
      views::ScrollView::ScrollWithLayers::kEnabled));
  scroll_view_->SetBackgroundColor(std::nullopt);
  scroll_view_->SetUseContentsPreferredSize(true);
  scroll_view_->SetHorizontalScrollBarMode(
      views::ScrollView::ScrollBarMode::kDisabled);
  scroll_view_->SetOverflowGradientMask(
      views::ScrollView::GradientDirection::kVertical);
  row_list_ = scroll_view_->SetContents(std::make_unique<RowList>(*this));

  changed_subscription_ = controller.AddChangedCallback(
      base::BindRepeating(&TabTreeView::Update, base::Unretained(this)));
  Update();
}

TabTreeView::~TabTreeView() = default;

gfx::Size TabTreeView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const int height = row_list_->GetPreferredSize({}).height();
  return gfx::Size(available_size.width().value_or(0),
                   kPanelStripHeight + (height > 0 ? kSpacing + height : 0));
}

void TabTreeView::Layout(PassKey) {
  const int padding =
      GetLayoutConstant(LayoutConstant::kVerticalTabStripHorizontalPadding);
  gfx::Rect bounds = GetLocalBounds();
  bounds.Inset(gfx::Insets::VH(0, padding));

  gfx::Rect panel_bounds = bounds;
  panel_bounds.set_height(kPanelStripHeight);
  panel_strip_->SetBoundsRect(panel_bounds);

  bounds.Inset(gfx::Insets::TLBR(kPanelStripHeight + kSpacing, 0, 0, 0));
  scroll_view_->SetBoundsRect(bounds);
}

void TabTreeView::AddedToWidget() {
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(
          base::BindRepeating(&TabTreeView::Update, base::Unretained(this)));
}

void TabTreeView::RemovedFromWidget() {
  paint_as_active_subscription_ = {};
}

void TabTreeView::OnRowPressed(const NodeId& node, const ui::Event& event) {
  if (!controller_) {
    return;
  }
  if (event.IsMouseEvent() && event.AsMouseEvent()->IsOnlyMiddleMouseButton()) {
    OnRowClosed(node);
  } else if (node.is_tab()) {
    controller_->ActivateTab(node.id);
  } else {
    OnRowToggled(node);
  }
}

void TabTreeView::OnRowToggled(const NodeId& node) {
  if (!controller_) {
    return;
  }
  const auto row = std::ranges::find(rows_, node, &Row::node);
  if (row != rows_.end()) {
    controller_->organizer().SetCollapsed(node, !row->collapsed);
  }
}

void TabTreeView::OnRowClosed(const NodeId& node) {
  if (!controller_) {
    return;
  }
  if (node.is_tab()) {
    controller_->organizer().Close(node);
  } else {
    controller_->CloseBranch(node);
  }
}

void TabTreeView::OnRowRenamed(const NodeId& node,
                               std::optional<std::u16string> title) {
  renaming_ = false;
  ReleaseHoverLockIfIdle();
  if (!controller_ || !title) {
    return;
  }
  TabOrganizer& organizer = controller_->organizer();
  const auto group = organizer.tree().groups().find(node.id);
  if (group != organizer.tree().groups().end()) {
    GroupVisuals visuals = group->second.visuals;
    visuals.title = base::UTF16ToUTF8(*title);
    organizer.SetGroupVisuals(node.id, visuals);
  }
}

void TabTreeView::OnRowDragDone() {
  EndDrag();
}

void TabTreeView::OnPanelPressed(const PanelId& panel) {
  if (controller_) {
    controller_->organizer().SetCurrentPanel(panel);
  }
}

void TabTreeView::OnAddPanelPressed() {
  AddPanel(std::nullopt);
}

void TabTreeView::ShowPanelMenu(const PanelId& panel,
                                const gfx::Point& point,
                                ui::mojom::MenuSourceType source_type) {
  if (!controller_) {
    return;
  }
  menu_node_.reset();
  menu_panel_ = panel;
  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  menu_model_->AddItemWithStringId(kAddPanel, IDS_TAB_TREE_NEW_PANEL);
  menu_model_->AddItemWithStringId(kRemovePanel, IDS_TAB_TREE_REMOVE_PANEL);
  ShowMenu(point, source_type);
}

bool TabTreeView::CanDropOnPanel(const PanelId& panel,
                                 const ui::OSExchangeData& data) {
  return dragged_node_ && data.HasCustomFormat(GetDragFormat()) &&
         controller_ && panel != controller_->organizer().current_panel();
}

views::View::DropCallback TabTreeView::GetPanelDropCallback(
    const PanelId& panel) {
  return CreateDropCallback({.panel = panel});
}

void TabTreeView::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  const auto* const row = views::AsViewClass<TabTreeRowView>(source);
  if (!controller_ || !row) {
    return;
  }
  const NodeId node = row->node();
  const TabOrganizer& organizer = controller_->organizer();
  if (!organizer.tree().Contains(node)) {
    return;
  }

  menu_node_ = node;
  menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  if (node.is_tab()) {
    menu_model_->AddItemWithStringId(kNewTab, IDS_TAB_TREE_NEW_CHILD_TAB);
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItemWithStringId(kReload, IDS_TAB_CXMENU_RELOAD);
    menu_model_->AddItemWithStringId(kDuplicate, IDS_TAB_CXMENU_DUPLICATE);
    menu_model_->AddItemWithStringId(kPin, IDS_TAB_CXMENU_PIN_TAB);
  } else {
    menu_model_->AddItemWithStringId(
        kNewTab, IDS_TAB_GROUP_HEADER_CXMENU_NEW_TAB_IN_GROUP);
    menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_model_->AddItemWithStringId(kRename, IDS_TAB_TREE_RENAME_GROUP);
    menu_model_->AddItemWithStringId(kUngroup,
                                     IDS_TAB_GROUP_HEADER_CXMENU_UNGROUP);
  }
  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  menu_model_->AddItemWithStringId(kWrapInGroup, IDS_TAB_TREE_WRAP_IN_GROUP);
  menu_model_->AddItemWithStringId(kNest, IDS_TAB_TREE_NEST);
  menu_model_->AddItemWithStringId(kUnnest, IDS_TAB_TREE_UNNEST);

  panel_menu_model_ = std::make_unique<ui::SimpleMenuModel>(this);
  const std::vector<PanelId>& panels = organizer.tree().panels();
  for (size_t i = 0; i < panels.size(); ++i) {
    panel_menu_model_->AddItem(
        kMoveToFirstPanel + static_cast<int>(i),
        l10n_util::GetStringFUTF16(IDS_TAB_TREE_PANEL_NAME,
                                   base::NumberToString16(i + 1)));
  }
  panel_menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  panel_menu_model_->AddItemWithStringId(kMoveToNewPanel,
                                         IDS_TAB_TREE_NEW_PANEL);
  menu_model_->AddSubMenuWithStringId(
      kMoveToPanelSubmenu, IDS_TAB_TREE_MOVE_TO_PANEL, panel_menu_model_.get());

  menu_model_->AddSeparator(ui::NORMAL_SEPARATOR);
  if (node.is_tab()) {
    menu_model_->AddItemWithStringId(kClose, IDS_TAB_CXMENU_CLOSETAB);
    menu_model_->AddItemWithStringId(kCloseBranch, IDS_TAB_TREE_CLOSE_BRANCH);
  } else {
    menu_model_->AddItemWithStringId(kCloseBranch,
                                     IDS_TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP);
  }
  ShowMenu(point, source_type);
}

void TabTreeView::WriteDragDataForView(views::View* sender,
                                       const gfx::Point& press_point,
                                       ui::OSExchangeData* data) {
  const auto* const row = views::AsViewClass<TabTreeRowView>(sender);
  CHECK(row);
  dragged_node_ = row->node();
  data->SetPickledData(GetDragFormat(), base::Pickle());
  HoldHoverLock();
}

int TabTreeView::GetDragOperationsForView(views::View* sender,
                                          const gfx::Point& point) {
  return ui::DragDropTypes::DRAG_MOVE;
}

bool TabTreeView::CanStartDragForView(views::View* sender,
                                      const gfx::Point& press_point,
                                      const gfx::Point& point) {
  return !renaming_;
}

bool TabTreeView::IsCommandIdEnabled(int command_id) const {
  if (!controller_) {
    return false;
  }
  const TabTree& tree = controller_->organizer().tree();
  if (!menu_node_) {
    return command_id != kRemovePanel || tree.panels().size() > 1;
  }
  if (!tree.Contains(*menu_node_)) {
    return false;
  }

  if (const auto native_command = GetNativeCommand(command_id)) {
    tabs::TabInterface* const tab = controller_->FindTab(menu_node_->id);
    return tab &&
           controller_->browser()
               .GetTabStripModel()
               ->IsContextMenuCommandEnabled(tab->GetHandle(), *native_command);
  }
  switch (command_id) {
    case kNest:
      return GetNestDestination(tree, rows_, *menu_node_).has_value();
    case kUnnest:
      return GetUnnestDestination(tree, rows_, *menu_node_).has_value();
    case kCloseBranch:
      return !menu_node_->is_tab() || tree.HasChildren(menu_node_->id);
    default:
      break;
  }
  if (command_id >= kMoveToFirstPanel) {
    const size_t index = command_id - kMoveToFirstPanel;
    return index < tree.panels().size() &&
           tree.panels()[index] != controller_->organizer().current_panel();
  }
  return true;
}

void TabTreeView::ExecuteCommand(int command_id, int event_flags) {
  // Tabs can close and panels can go away while the menu is open.
  if (!IsCommandIdEnabled(command_id)) {
    return;
  }
  TabOrganizer& organizer = controller_->organizer();

  if (!menu_node_) {
    if (command_id == kAddPanel) {
      AddPanel(std::nullopt);
    } else if (command_id == kRemovePanel) {
      organizer.RemovePanel(menu_panel_);
      active_.clear();
      RevealActiveTab();
    }
    return;
  }

  const NodeId node = *menu_node_;
  if (const auto native_command = GetNativeCommand(command_id)) {
    controller_->browser().GetTabStripModel()->ExecuteContextMenuCommand(
        controller_->FindTab(node.id)->GetHandle(), *native_command);
    return;
  }
  switch (command_id) {
    case kNewTab:
      OpenTabIn(node);
      return;
    case kWrapInGroup:
      WrapInGroup(node);
      return;
    case kNest:
      Move(node, *GetNestDestination(organizer.tree(), rows_, node));
      return;
    case kUnnest:
      Move(node, *GetUnnestDestination(organizer.tree(), rows_, node));
      return;
    case kMoveToNewPanel:
      AddPanel(node);
      return;
    case kRename:
      // The menu still has the focus.
      group_to_rename_ = node.id;
      controller_->OnOrganizationChanged();
      return;
    case kUngroup:
      organizer.Ungroup(node.id);
      return;
    case kClose:
      organizer.Close(node);
      return;
    case kCloseBranch:
      controller_->CloseBranch(node);
      return;
    default:
      break;
  }
  if (command_id >= kMoveToFirstPanel) {
    Move(node,
         {.panel = organizer.tree().panels()[command_id - kMoveToFirstPanel]});
  }
}

void TabTreeView::Update() {
  if (!controller_) {
    return;
  }
  const TabOrganizer& organizer = controller_->organizer();
  rows_ = organizer.GetRows();
  panel_strip_->SetPanels(organizer.tree().panels(), organizer.current_panel());
  row_list_->SetRows(rows_);
  if (dragged_node_ && !row_list_->FindRow(*dragged_node_)) {
    // A view that's gone isn't told when its drag ends.
    EndDrag();
  }
  PreferredSizeChanged();

  if (group_to_rename_) {
    if (TabTreeRowView* const row =
            row_list_->FindRow(NodeId::Group(*group_to_rename_));
        row && GetWidget()) {
      renaming_ = true;
      HoldHoverLock();
      row->StartRename(base::UTF8ToUTF16(
          organizer.tree().groups().at(*group_to_rename_).visuals.title));
    }
    group_to_rename_.reset();
  }

  const TabId active = controller_->GetStrip().active;
  if (active_ != active && GetWidget()) {
    active_ = active;
    if (TabTreeRowView* const row = row_list_->FindRow(NodeId::Tab(active))) {
      GetWidget()->LayoutRootViewIfNecessary();
      row->ScrollViewToVisible();
    }
  }
}

TabTreeRowView::Data TabTreeView::GetRowData(const Row& row) const {
  const TabTree& tree = controller_->organizer().tree();
  TabTreeRowView::Data data{.row = row};
  if (!row.node.is_tab()) {
    data.title = base::UTF8ToUTF16(tree.groups().at(row.node.id).visuals.title);
    if (data.title.empty()) {
      data.title = l10n_util::GetStringUTF16(IDS_TAB_TREE_UNNAMED_GROUP);
    }
    data.has_children = true;
    return data;
  }

  data.has_children = tree.HasChildren(row.node.id);
  if (tabs::TabInterface* const tab = controller_->FindTab(row.node.id)) {
    data.active = tab->IsActivated();
    if (TabUIHelper* const helper = TabUIHelper::From(tab)) {
      data.title = helper->GetTitle();
      data.icon = helper->GetFavicon();
    }
  }
  return data;
}

std::optional<DropTarget> TabTreeView::GetDropTargetAt(
    const gfx::Point& point) const {
  if (!controller_ || !dragged_node_ || rows_.empty()) {
    return std::nullopt;
  }
  const auto [row, fraction] = row_list_->GetRowAt(point.y());
  return GetDropTarget(
      controller_->organizer().tree(), rows_, *dragged_node_, row, fraction,
      TabTreeRowView::GetDepthAt(row_list_->GetMirroredXInView(point.x()),
                                 row_list_->width()));
}

views::View::DropCallback TabTreeView::CreateDropCallback(
    const Destination& destination) {
  return base::BindOnce(&TabTreeView::Drop, weak_factory_.GetWeakPtr(),
                        *dragged_node_, destination);
}

void TabTreeView::Drop(
    const NodeId& node,
    const Destination& destination,
    const ui::DropTargetEvent& event,
    ui::mojom::DragOperation& output_drag_op,
    std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner) {
  output_drag_op = ui::mojom::DragOperation::kMove;
  Move(node, destination);
}

void TabTreeView::EndDrag() {
  dragged_node_.reset();
  row_list_->SetDropTarget(std::nullopt);
  ReleaseHoverLockIfIdle();
}

void TabTreeView::Move(const NodeId& node, const Destination& destination) {
  if (controller_ && controller_->organizer().MoveNode(node, destination)) {
    RevealActiveTab();
  }
}

void TabTreeView::OpenTabIn(const NodeId& parent) {
  TabOrganizer& organizer = controller_->organizer();
  const std::vector<TabId> branch = organizer.tree().GetTabs(parent);
  tabs::TabInterface* const last = controller_->FindTab(branch.back());
  if (!last) {
    return;
  }
  BrowserWindowInterface& browser = controller_->browser();
  const int index = browser.GetTabStripModel()->GetIndexOfTab(last) + 1;
  content::WebContents* const contents = chrome::AddAndReturnTabAt(
      &browser, GURL(), index, /*foreground=*/true, last->GetGroup());
  tabs::TabInterface* const tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  if (tab && controller_) {
    Move(NodeId::Tab(controller_->GetTabId(*tab)), {.parent = parent});
  }
}

void TabTreeView::WrapInGroup(const NodeId& node) {
  TabOrganizer& organizer = controller_->organizer();
  const std::vector<tab_groups::TabGroupColorId> colors =
      TabGroupModel::GetColorOrdering();
  const GroupId id = tab_groups::TabGroupId::GenerateNew().ToString();
  const GroupVisuals visuals{
      .color = static_cast<int>(
          colors[organizer.tree().groups().size() % colors.size()])};
  if (organizer.CreateGroup(id, visuals, {node})) {
    group_to_rename_ = id;
    RevealActiveTab();
  }
}

void TabTreeView::AddPanel(const std::optional<NodeId>& node) {
  if (!controller_) {
    return;
  }
  TabOrganizer& organizer = controller_->organizer();
  const PanelId panel = base::Token::CreateRandom().ToString();
  organizer.AddPanel(panel, organizer.tree().panels().size());
  if (node) {
    Move(*node, {.panel = panel});
  } else {
    organizer.SetCurrentPanel(panel);
  }
}

void TabTreeView::RevealActiveTab() {
  TabOrganizer& organizer = controller_->organizer();
  const TabId active = controller_->GetStrip().active;
  const TabTree::Tab* const tab = organizer.tree().FindTab(active);
  if (!tab || tab->pinned) {
    return;
  }
  for (const NodeId& ancestor :
       organizer.tree().GetCollapsedAncestors(active)) {
    organizer.SetCollapsed(ancestor, false);
  }
  if (tab->panel != organizer.current_panel()) {
    // Scrolls to it once its row is there.
    active_.clear();
    organizer.SetCurrentPanel(PanelId(tab->panel));
  }
}

void TabTreeView::ShowMenu(const gfx::Point& point,
                           ui::mojom::MenuSourceType source_type) {
  HoldHoverLock();
  menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(),
      views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU,
      base::BindRepeating(&TabTreeView::ReleaseHoverLockIfIdle,
                          base::Unretained(this)));
  menu_runner_->RunMenuAt(GetWidget(), nullptr, gfx::Rect(point, gfx::Size()),
                          views::MenuAnchorPosition::kTopLeft, source_type);
}

void TabTreeView::HoldHoverLock() {
  if (hover_lock_ || !controller_) {
    return;
  }
  if (BrowserView* const browser_view =
          BrowserView::GetBrowserViewForBrowser(&controller_->browser())) {
    hover_lock_ = browser_view->tab_strip_view()->GetExpandOnHoverLock(
        ExpandOnHoverLockType::kKeepCurrentState);
  }
}

void TabTreeView::ReleaseHoverLockIfIdle() {
  if (!renaming_ && !dragged_node_) {
    hover_lock_.reset();
  }
}

BEGIN_METADATA(TabTreeView)
END_METADATA

}  // namespace tab_tree
