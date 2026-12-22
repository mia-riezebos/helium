// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_VIEW_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"
#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_moves.h"
#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_panel_strip.h"
#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_row_view.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/drag_controller.h"
#include "ui/views/view.h"

class BrowserWindowInterface;
class ExpandOnHoverLock;

namespace views {
class MenuRunner;
class ScrollView;
}  // namespace views

namespace tab_tree {

class TabOrganizerController;

// Shows the unpinned tabs of a window as a tree, one panel at a time. Takes the
// place of the native unpinned tabs in the vertical tab strip.
class TabTreeView : public views::View,
                    public TabTreeRowView::Delegate,
                    public TabTreePanelStrip::Delegate,
                    public views::ContextMenuController,
                    public views::DragController,
                    public ui::SimpleMenuModel::Delegate {
  METADATA_HEADER(TabTreeView, views::View)

 public:
  // Returns null if the window has no tab organizer.
  static std::unique_ptr<TabTreeView> MaybeCreate(
      BrowserWindowInterface* browser);

  explicit TabTreeView(TabOrganizerController& controller);
  TabTreeView(const TabTreeView&) = delete;
  TabTreeView& operator=(const TabTreeView&) = delete;
  ~TabTreeView() override;

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // TabTreeRowView::Delegate:
  void OnRowPressed(const NodeId& node, const ui::Event& event) override;
  void OnRowToggled(const NodeId& node) override;
  void OnRowClosed(const NodeId& node) override;
  void OnRowRenamed(const NodeId& node,
                    std::optional<std::u16string> title) override;
  void OnRowDragDone() override;

  // TabTreePanelStrip::Delegate:
  void OnPanelPressed(const PanelId& panel) override;
  void OnAddPanelPressed() override;
  void ShowPanelMenu(const PanelId& panel,
                     const gfx::Point& point,
                     ui::mojom::MenuSourceType source_type) override;
  bool CanDropOnPanel(const PanelId& panel,
                      const ui::OSExchangeData& data) override;
  DropCallback GetPanelDropCallback(const PanelId& panel) override;

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override;

  // views::DragController:
  void WriteDragDataForView(views::View* sender,
                            const gfx::Point& press_point,
                            ui::OSExchangeData* data) override;
  int GetDragOperationsForView(views::View* sender,
                               const gfx::Point& point) override;
  bool CanStartDragForView(views::View* sender,
                           const gfx::Point& press_point,
                           const gfx::Point& point) override;

  // ui::SimpleMenuModel::Delegate:
  bool IsCommandIdEnabled(int command_id) const override;
  void ExecuteCommand(int command_id, int event_flags) override;

 private:
  class RowList;

  // Shows the current state of the organizer. Never called while a row or a
  // button handles an event, since this deletes them.
  void Update();
  TabTreeRowView::Data GetRowData(const Row& row) const;

  std::optional<DropTarget> GetDropTargetAt(const gfx::Point& point) const;
  // Drops the dragged node at `destination`.
  DropCallback CreateDropCallback(const Destination& destination);
  void Drop(const NodeId& node,
            const Destination& destination,
            const ui::DropTargetEvent& event,
            ui::mojom::DragOperation& output_drag_op,
            std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner);
  void EndDrag();

  void Move(const NodeId& node, const Destination& destination);
  void OpenTabIn(const NodeId& parent);
  void WrapInGroup(const NodeId& node);
  void AddPanel(const std::optional<NodeId>& node);
  // Edits can hide the active tab, which would leave nothing selected.
  void RevealActiveTab();
  void ShowMenu(const gfx::Point& point, ui::mojom::MenuSourceType source_type);
  void ReleaseHoverLockIfIdle();
  // Keeps a strip that expands on hover from collapsing.
  void HoldHoverLock();

  // Gone while the window closes.
  base::WeakPtr<TabOrganizerController> controller_;
  base::CallbackListSubscription changed_subscription_;
  base::CallbackListSubscription paint_as_active_subscription_;

  raw_ptr<TabTreePanelStrip> panel_strip_ = nullptr;
  raw_ptr<views::ScrollView> scroll_view_ = nullptr;
  raw_ptr<RowList> row_list_ = nullptr;

  std::vector<Row> rows_;
  // The tab that was last scrolled to.
  TabId active_;
  std::optional<NodeId> dragged_node_;
  // A new group whose row doesn't exist yet.
  std::optional<GroupId> group_to_rename_;
  bool renaming_ = false;

  // The menu is for a panel if there is no node.
  std::optional<NodeId> menu_node_;
  PanelId menu_panel_;
  std::unique_ptr<ui::SimpleMenuModel> menu_model_;
  std::unique_ptr<ui::SimpleMenuModel> panel_menu_model_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  std::unique_ptr<ExpandOnHoverLock> hover_lock_;

  base::WeakPtrFactory<TabTreeView> weak_factory_{this};
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_VIEW_H_
