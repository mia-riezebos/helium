// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_panel_strip.h"

#include <memory>
#include <set>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_drag_data.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/view_class_properties.h"

namespace tab_tree {

namespace {

constexpr int kButtonSize = 24;
constexpr int kIconSize = 16;
constexpr int kSpacing = 2;

}  // namespace

class TabTreePanelStrip::PanelButton : public views::LabelButton,
                                       public views::ContextMenuController {
  METADATA_HEADER(PanelButton, views::LabelButton)

 public:
  PanelButton(const PanelId& panel,
              int number,
              bool is_current,
              Delegate& delegate)
      : views::LabelButton(base::BindRepeating(&Delegate::OnPanelPressed,
                                               base::Unretained(&delegate),
                                               panel),
                           base::NumberToString16(number)),
        panel_(panel),
        is_current_(is_current),
        delegate_(delegate) {
    SetHorizontalAlignment(gfx::ALIGN_CENTER);
    // The tab strip is on a transparent layer.
    label()->SetSubpixelRenderingEnabled(false);
    SetBorder(nullptr);
    SetMinSize(gfx::Size(kButtonSize, kButtonSize));
    SetEnabledTextColors(is_current ? kColorTabForegroundActiveFrameActive
                                    : kColorTabForegroundInactiveFrameActive);
    UpdateBackground(/*is_drop_target=*/false);
    set_context_menu_controller(this);

    const std::u16string name = l10n_util::GetStringFUTF16(
        IDS_TAB_TREE_PANEL_NAME, base::NumberToString16(number));
    SetTooltipText(name);
    GetViewAccessibility().SetRole(ax::mojom::Role::kTab);
    GetViewAccessibility().SetName(name);
    GetViewAccessibility().SetIsSelected(is_current);
  }
  ~PanelButton() override = default;

  // views::LabelButton:
  bool GetDropFormats(int* formats,
                      std::set<ui::ClipboardFormatType>* types) override {
    types->insert(GetDragFormat());
    return true;
  }
  bool CanDrop(const ui::OSExchangeData& data) override {
    return delegate_->CanDropOnPanel(panel_, data);
  }
  void OnDragEntered(const ui::DropTargetEvent& event) override {
    UpdateBackground(/*is_drop_target=*/true);
  }
  int OnDragUpdated(const ui::DropTargetEvent& event) override {
    return ui::DragDropTypes::DRAG_MOVE;
  }
  void OnDragExited() override { UpdateBackground(/*is_drop_target=*/false); }
  DropCallback GetDropCallback(const ui::DropTargetEvent& event) override {
    UpdateBackground(/*is_drop_target=*/false);
    return delegate_->GetPanelDropCallback(panel_);
  }

  // views::ContextMenuController:
  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override {
    delegate_->ShowPanelMenu(panel_, point, source_type);
  }

 private:
  void UpdateBackground(bool is_drop_target) {
    if (!is_current_ && !is_drop_target) {
      SetBackground(nullptr);
      return;
    }
    SetBackground(views::CreateRoundedRectBackground(
        is_current_ ? kColorTabBackgroundActiveFrameActive
                    : kColorTabBackgroundInactiveHoverFrameActive,
        GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius)));
  }

  const PanelId panel_;
  const bool is_current_;
  const raw_ref<Delegate> delegate_;
};

BEGIN_METADATA(TabTreePanelStrip, PanelButton)
END_METADATA

TabTreePanelStrip::TabTreePanelStrip(Delegate& delegate) : delegate_(delegate) {
  auto* const layout = SetLayoutManager(std::make_unique<views::FlexLayout>());
  layout->SetOrientation(views::LayoutOrientation::kHorizontal);
  layout->SetDefault(views::kMarginsKey, gfx::Insets::TLBR(0, 0, 0, kSpacing));
  // Panels that don't fit are left out.
  layout->SetDefault(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kPreferredSnapToZero,
                               views::MaximumFlexSizeRule::kPreferred)
          .WithOrder(2));
  GetViewAccessibility().SetRole(ax::mojom::Role::kTabList);
}

TabTreePanelStrip::~TabTreePanelStrip() = default;

void TabTreePanelStrip::SetPanels(const std::vector<PanelId>& panels,
                                  const PanelId& current) {
  if (panels_ == panels && current_ == current) {
    return;
  }
  panels_ = panels;
  current_ = current;

  RemoveAllChildViews();
  for (size_t i = 0; i < panels.size(); ++i) {
    auto* const button = AddChildView(std::make_unique<PanelButton>(
        panels[i], static_cast<int>(i + 1), panels[i] == current, *delegate_));
    if (panels[i] == current) {
      // The current panel is the last one to be left out.
      button->SetProperty(views::kFlexBehaviorKey,
                          views::FlexSpecification(
                              views::MinimumFlexSizeRule::kPreferredSnapToZero,
                              views::MaximumFlexSizeRule::kPreferred)
                              .WithOrder(1));
    }
  }

  auto add_button = views::CreateVectorImageButtonWithNativeTheme(
      base::BindRepeating(&Delegate::OnAddPanelPressed,
                          base::Unretained(&*delegate_)),
      vector_icons::kAdd2Icon, kIconSize);
  add_button->SetPreferredSize(gfx::Size(kButtonSize, kButtonSize));
  const std::u16string add_text =
      l10n_util::GetStringUTF16(IDS_TAB_TREE_NEW_PANEL);
  add_button->SetTooltipText(add_text);
  add_button->GetViewAccessibility().SetName(add_text);
  add_button->SetProperty(views::kFlexBehaviorKey, views::FlexSpecification());
  AddChildView(std::move(add_button));
}

BEGIN_METADATA(TabTreePanelStrip)
END_METADATA

}  // namespace tab_tree
