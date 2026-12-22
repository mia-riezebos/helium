// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_ROW_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_ROW_VIEW_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/textfield/textfield_controller.h"

namespace views {
class ImageButton;
class ImageView;
class Label;
class Textfield;
}  // namespace views

namespace tab_tree {

// One tab or group header of the tree.
class TabTreeRowView : public views::Button, public views::TextfieldController {
  METADATA_HEADER(TabTreeRowView, views::Button)

 public:
  // Rows are only deleted after these return.
  class Delegate {
   public:
    virtual void OnRowPressed(const NodeId& node, const ui::Event& event) = 0;
    virtual void OnRowToggled(const NodeId& node) = 0;
    virtual void OnRowClosed(const NodeId& node) = 0;
    // There is no `title` if the user canceled.
    virtual void OnRowRenamed(const NodeId& node,
                              std::optional<std::u16string> title) = 0;
    virtual void OnRowDragDone() = 0;

   protected:
    virtual ~Delegate() = default;
  };

  struct Data {
    Row row;
    std::u16string title;
    // Empty for groups.
    ui::ImageModel icon;
    bool has_children = false;
    bool active = false;
  };

  TabTreeRowView(const NodeId& node, Delegate& delegate);
  TabTreeRowView(const TabTreeRowView&) = delete;
  TabTreeRowView& operator=(const TabTreeRowView&) = delete;
  ~TabTreeRowView() override;

  const NodeId& node() const { return node_; }

  void SetData(Data data);
  // Highlights the row while something is dragged into it.
  void SetIsDropTarget(bool is_drop_target);
  void StartRename(const std::u16string& title);

  // How far the content of a row at `depth` is from the leading edge.
  static int GetIndent(int depth, int row_width);
  // The inverse of GetIndent().
  static int GetDepthAt(int x, int row_width);
  // Whether only the icon fits.
  static bool IsNarrow(int row_width);

  // views::Button:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;
  void OnPaintBackground(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;
  void StateChanged(ButtonState old_state) override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  void OnDragDone() override;

  // views::TextfieldController:
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override;

 private:
  class RenameField;

  void FinishRename(bool commit);
  void UpdateColors();
  void UpdateButtons();
  std::optional<SkColor> GetColor() const;

  const NodeId node_;
  const raw_ref<Delegate> delegate_;
  Data data_;
  bool is_drop_target_ = false;
  bool renaming_ = false;

  raw_ptr<views::ImageButton> toggle_button_ = nullptr;
  raw_ptr<views::ImageView> icon_ = nullptr;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Label> hidden_count_ = nullptr;
  raw_ptr<views::ImageButton> close_button_ = nullptr;
  // Created when it's first needed.
  raw_ptr<views::Textfield> rename_field_ = nullptr;
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_ROW_VIEW_H_
