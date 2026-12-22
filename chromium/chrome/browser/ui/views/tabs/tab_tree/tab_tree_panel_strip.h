// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_PANEL_STRIP_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_PANEL_STRIP_H_

#include <optional>
#include <vector>

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace tab_tree {

// A button for each panel, and one that adds a panel.
class TabTreePanelStrip : public views::View {
  METADATA_HEADER(TabTreePanelStrip, views::View)

 public:
  // Buttons are only deleted after these return.
  class Delegate {
   public:
    virtual void OnPanelPressed(const PanelId& panel) = 0;
    virtual void OnAddPanelPressed() = 0;
    virtual void ShowPanelMenu(const PanelId& panel,
                               const gfx::Point& point,
                               ui::mojom::MenuSourceType source_type) = 0;
    // Whether `data` is a node that can move to the panel.
    virtual bool CanDropOnPanel(const PanelId& panel,
                                const ui::OSExchangeData& data) = 0;
    virtual views::View::DropCallback GetPanelDropCallback(
        const PanelId& panel) = 0;

   protected:
    virtual ~Delegate() = default;
  };

  explicit TabTreePanelStrip(Delegate& delegate);
  TabTreePanelStrip(const TabTreePanelStrip&) = delete;
  TabTreePanelStrip& operator=(const TabTreePanelStrip&) = delete;
  ~TabTreePanelStrip() override;

  void SetPanels(const std::vector<PanelId>& panels, const PanelId& current);

 private:
  class PanelButton;

  const raw_ref<Delegate> delegate_;
  std::vector<PanelId> panels_;
  std::optional<PanelId> current_;
};

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_PANEL_STRIP_H_
