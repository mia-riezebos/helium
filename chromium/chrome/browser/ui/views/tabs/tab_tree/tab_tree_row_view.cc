// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_row_view.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/strings/string_number_conversions.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/widget/widget.h"

namespace tab_tree {

namespace {

constexpr int kIndentWidth = 12;
constexpr int kButtonSize = 16;
constexpr int kIconSize = 16;
constexpr int kSpacing = 6;
constexpr int kStripeWidth = 3;
constexpr int kStripeMargin = 5;
constexpr int kNarrowWidth = 64;

std::unique_ptr<views::ImageButton> CreateButton(
    views::Button::PressedCallback callback) {
  auto button = std::make_unique<views::ImageButton>(std::move(callback));
  button->SetImageHorizontalAlignment(views::ImageButton::ALIGN_CENTER);
  button->SetImageVerticalAlignment(views::ImageButton::ALIGN_MIDDLE);
  button->SetFocusBehavior(views::View::FocusBehavior::ACCESSIBLE_ONLY);
  return button;
}

std::unique_ptr<views::Label> CreateLabel() {
  auto label = std::make_unique<views::Label>();
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetElideBehavior(gfx::FADE_TAIL);
  label->SetBackgroundColor(SK_ColorTRANSPARENT);
  label->SetAutoColorReadabilityEnabled(false);
  label->SetCanProcessEventsWithinSubtree(false);
  label->GetViewAccessibility().SetIsIgnored(true);
  return label;
}

}  // namespace

// Finishes the rename when it loses focus.
class TabTreeRowView::RenameField : public views::Textfield {
  METADATA_HEADER(RenameField, views::Textfield)

 public:
  explicit RenameField(TabTreeRowView& row) : row_(row) {}
  ~RenameField() override = default;

  // views::Textfield:
  void OnBlur() override {
    views::Textfield::OnBlur();
    row_->FinishRename(/*commit=*/true);
  }

 private:
  const raw_ref<TabTreeRowView> row_;
};

BEGIN_METADATA(TabTreeRowView, RenameField)
END_METADATA

TabTreeRowView::TabTreeRowView(const NodeId& node, Delegate& delegate)
    : node_(node), delegate_(delegate) {
  SetCallback(base::BindRepeating(
      [](TabTreeRowView* row, const ui::Event& event) {
        row->delegate_->OnRowPressed(row->node_, event);
      },
      base::Unretained(this)));
  if (node_.is_tab()) {
    SetTriggerableEventFlags(ui::EF_LEFT_MOUSE_BUTTON |
                             ui::EF_MIDDLE_MOUSE_BUTTON);
  }
  // The close button is part of the hovered area.
  SetNotifyEnterExitOnChild(true);
  GetViewAccessibility().SetRole(ax::mojom::Role::kTreeItem);

  toggle_button_ = AddChildView(CreateButton(base::BindRepeating(
      [](TabTreeRowView* row) { row->delegate_->OnRowToggled(row->node_); },
      base::Unretained(this))));

  auto icon = std::make_unique<views::ImageView>();
  icon->SetImageSize(gfx::Size(kIconSize, kIconSize));
  icon->SetCanProcessEventsWithinSubtree(false);
  icon->GetViewAccessibility().SetIsIgnored(true);
  icon_ = AddChildView(std::move(icon));

  title_ = AddChildView(CreateLabel());
  hidden_count_ = AddChildView(CreateLabel());

  close_button_ = AddChildView(CreateButton(base::BindRepeating(
      [](TabTreeRowView* row) { row->delegate_->OnRowClosed(row->node_); },
      base::Unretained(this))));
  const std::u16string close_text = l10n_util::GetStringUTF16(
      node_.is_tab() ? IDS_ACCNAME_CLOSE
                     : IDS_TAB_GROUP_HEADER_CXMENU_CLOSE_GROUP);
  close_button_->SetTooltipText(close_text);
  close_button_->GetViewAccessibility().SetName(close_text);
}

TabTreeRowView::~TabTreeRowView() = default;

void TabTreeRowView::SetData(Data data) {
  data_ = std::move(data);

  title_->SetText(data_.title);
  SetTooltipText(data_.title);
  icon_->SetImage(data_.icon);
  hidden_count_->SetText(data_.row.hidden_tabs > 0
                             ? base::NumberToString16(data_.row.hidden_tabs)
                             : std::u16string());

  const std::u16string toggle_text = l10n_util::GetStringUTF16(
      data_.row.collapsed ? IDS_TAB_TREE_EXPAND : IDS_TAB_TREE_COLLAPSE);
  toggle_button_->SetTooltipText(toggle_text);
  toggle_button_->GetViewAccessibility().SetName(toggle_text);

  views::ViewAccessibility& accessibility = GetViewAccessibility();
  if (data_.title.empty()) {
    accessibility.SetName(std::u16string(),
                          ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  } else {
    accessibility.SetName(data_.title);
  }
  accessibility.SetIsSelected(data_.active);
  accessibility.SetHierarchicalLevel(data_.row.depth + 1);
  if (data_.has_children) {
    if (data_.row.collapsed) {
      accessibility.SetIsCollapsed();
    } else {
      accessibility.SetIsExpanded();
    }
  } else {
    accessibility.RemoveExpandCollapseState();
  }

  UpdateButtons();
  UpdateColors();
  InvalidateLayout();
}

void TabTreeRowView::SetIsDropTarget(bool is_drop_target) {
  if (is_drop_target_ != is_drop_target) {
    is_drop_target_ = is_drop_target;
    SchedulePaint();
  }
}

void TabTreeRowView::StartRename(const std::u16string& title) {
  if (!rename_field_) {
    auto field = std::make_unique<RenameField>(*this);
    field->SetController(this);
    field->GetViewAccessibility().SetName(l10n_util::GetStringUTF16(
        IDS_TAB_GROUP_HEADER_CXMENU_TAB_GROUP_TITLE_ACCESSIBLE_NAME));
    rename_field_ = AddChildView(std::move(field));
  }
  renaming_ = true;
  rename_field_->SetText(title);
  rename_field_->SetVisible(true);
  title_->SetVisible(false);
  InvalidateLayout();
  rename_field_->RequestFocus();
  rename_field_->SelectAll(/*reversed=*/false);
}

// static
int TabTreeRowView::GetIndent(int depth, int row_width) {
  if (IsNarrow(row_width)) {
    return 0;
  }
  // Keeps half of the row for the title however deep it is.
  return std::min(depth * kIndentWidth, row_width / 2);
}

// static
int TabTreeRowView::GetDepthAt(int x, int row_width) {
  return IsNarrow(row_width) ? 0 : std::max(x, 0) / kIndentWidth;
}

// static
bool TabTreeRowView::IsNarrow(int row_width) {
  return row_width < kNarrowWidth;
}

gfx::Size TabTreeRowView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return gfx::Size(available_size.width().value_or(0),
                   GetLayoutConstant(LayoutConstant::kVerticalTabHeight));
}

void TabTreeRowView::Layout(PassKey) {
  const auto place = [&](views::View* view, int x, int width, int height) {
    view->SetBounds(x, (this->height() - height) / 2, width, height);
  };

  if (IsNarrow(width())) {
    // Groups have no icon, so their toggle takes its place.
    const bool show_toggle = !node_.is_tab();
    place(toggle_button_, (width() - kButtonSize) / 2,
          show_toggle ? kButtonSize : 0, kButtonSize);
    place(icon_, (width() - kIconSize) / 2, show_toggle ? 0 : kIconSize,
          kIconSize);
    for (views::View* view : {static_cast<views::View*>(title_),
                              static_cast<views::View*>(hidden_count_),
                              static_cast<views::View*>(close_button_),
                              static_cast<views::View*>(rename_field_)}) {
      if (view) {
        view->SetBoundsRect(gfx::Rect());
      }
    }
    return;
  }

  int left = GetIndent(data_.row.depth, width()) + kStripeMargin + kStripeWidth;
  place(toggle_button_, left, kButtonSize, kButtonSize);
  left += kButtonSize + kSpacing / 2;
  if (node_.is_tab()) {
    place(icon_, left, kIconSize, kIconSize);
    left += kIconSize + kSpacing;
  } else {
    icon_->SetBoundsRect(gfx::Rect());
  }

  int right = width() - kSpacing;
  if (close_button_->GetVisible()) {
    right -= kButtonSize;
    place(close_button_, right, kButtonSize, kButtonSize);
    right -= kSpacing;
  }
  const gfx::Size count_size = hidden_count_->GetPreferredSize({});
  if (count_size.width() > 0) {
    right -= count_size.width();
    place(hidden_count_, right, count_size.width(), count_size.height());
    right -= kSpacing;
  } else {
    hidden_count_->SetBoundsRect(gfx::Rect());
  }

  const int title_width = std::max(right - left, 0);
  place(title_, left, title_width, title_->GetPreferredSize({}).height());
  if (rename_field_) {
    place(rename_field_, left, title_width,
          std::min(rename_field_->GetPreferredSize({}).height(), height()));
  }
}

void TabTreeRowView::OnPaintBackground(gfx::Canvas* canvas) {
  const ui::ColorProvider* const colors = GetColorProvider();
  const bool frame_active = GetWidget()->ShouldPaintAsActive();

  std::optional<ui::ColorId> background;
  if (data_.active) {
    background = frame_active ? kColorTabBackgroundActiveFrameActive
                              : kColorTabBackgroundActiveFrameInactive;
  } else if (is_drop_target_ || GetState() == STATE_HOVERED ||
             GetState() == STATE_PRESSED) {
    background = frame_active ? kColorTabBackgroundInactiveHoverFrameActive
                              : kColorTabBackgroundInactiveHoverFrameInactive;
  }

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  if (background) {
    flags.setColor(colors->GetColor(*background));
    canvas->DrawRoundRect(
        GetLocalBounds(),
        GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius), flags);
  }

  if (const std::optional<SkColor> color = GetColor()) {
    gfx::Rect stripe = GetLocalBounds();
    stripe.set_x(GetIndent(data_.row.depth, width()) +
                 (IsNarrow(width()) ? 0 : kStripeMargin / 2));
    stripe.set_width(kStripeWidth);
    stripe.Inset(gfx::Insets::VH(kStripeMargin, 0));
    flags.setColor(*color);
    canvas->DrawRoundRect(GetMirroredRect(stripe), kStripeWidth / 2, flags);
  }
}

void TabTreeRowView::OnThemeChanged() {
  views::Button::OnThemeChanged();
  UpdateColors();
}

void TabTreeRowView::StateChanged(ButtonState old_state) {
  views::Button::StateChanged(old_state);
  UpdateButtons();
  SchedulePaint();
}

bool TabTreeRowView::OnKeyPressed(const ui::KeyEvent& event) {
  if (data_.has_children && !event.IsShiftDown() && !event.IsControlDown() &&
      !event.IsAltDown() && !event.IsCommandDown()) {
    const ui::KeyboardCode collapse =
        base::i18n::IsRTL() ? ui::VKEY_RIGHT : ui::VKEY_LEFT;
    const ui::KeyboardCode expand =
        base::i18n::IsRTL() ? ui::VKEY_LEFT : ui::VKEY_RIGHT;
    if (event.key_code() == (data_.row.collapsed ? expand : collapse)) {
      delegate_->OnRowToggled(node_);
      return true;
    }
  }
  return views::Button::OnKeyPressed(event);
}

void TabTreeRowView::OnDragDone() {
  delegate_->OnRowDragDone();
}

bool TabTreeRowView::HandleKeyEvent(views::Textfield* sender,
                                    const ui::KeyEvent& key_event) {
  if (key_event.type() != ui::EventType::kKeyPressed) {
    return false;
  }
  if (key_event.key_code() == ui::VKEY_RETURN ||
      key_event.key_code() == ui::VKEY_ESCAPE) {
    FinishRename(/*commit=*/key_event.key_code() == ui::VKEY_RETURN);
    return true;
  }
  return false;
}

void TabTreeRowView::FinishRename(bool commit) {
  // Hiding the field takes its focus, which ends up here again.
  if (!std::exchange(renaming_, false)) {
    return;
  }
  const std::u16string title(rename_field_->GetText());
  rename_field_->SetVisible(false);
  title_->SetVisible(true);
  delegate_->OnRowRenamed(node_, commit ? std::optional(title) : std::nullopt);
}

void TabTreeRowView::UpdateColors() {
  if (!GetWidget()) {
    return;
  }
  const bool frame_active = GetWidget()->ShouldPaintAsActive();
  const ui::ColorId foreground =
      data_.active ? (frame_active ? kColorTabForegroundActiveFrameActive
                                   : kColorTabForegroundActiveFrameInactive)
                   : (frame_active ? kColorTabForegroundInactiveFrameActive
                                   : kColorTabForegroundInactiveFrameInactive);
  title_->SetEnabledColor(foreground);
  hidden_count_->SetEnabledColor(foreground);
  toggle_button_->SetImageModel(
      STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(
          data_.row.collapsed ? vector_icons::kKeyboardArrowRightFlippableIcon
                              : vector_icons::kKeyboardArrowDownIcon,
          foreground, kButtonSize));
  close_button_->SetImageModel(
      STATE_NORMAL, ui::ImageModel::FromVectorIcon(vector_icons::kCloseIcon,
                                                   foreground, kButtonSize));
  SchedulePaint();
}

void TabTreeRowView::UpdateButtons() {
  toggle_button_->SetVisible(data_.has_children);
  const bool show_close = data_.active || GetState() == STATE_HOVERED ||
                          GetState() == STATE_PRESSED;
  if (close_button_->GetVisible() != show_close) {
    close_button_->SetVisible(show_close);
    InvalidateLayout();
  }
}

std::optional<SkColor> TabTreeRowView::GetColor() const {
  if (!data_.row.color) {
    return std::nullopt;
  }
  // This constructor replaces unknown colors.
  const tab_groups::TabGroupVisualData visuals(
      std::u16string(), static_cast<uint32_t>(*data_.row.color));
  return GetColorProvider()->GetColor(GetTabGroupTabStripColorId(
      visuals.color(), GetWidget()->ShouldPaintAsActive()));
}

BEGIN_METADATA(TabTreeRowView)
END_METADATA

}  // namespace tab_tree
