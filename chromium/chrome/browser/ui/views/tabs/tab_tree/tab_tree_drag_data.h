// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_DRAG_DATA_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_DRAG_DATA_H_

#include "ui/base/clipboard/clipboard_format_type.h"

namespace tab_tree {

// Marks the drag of a node. The node itself is only known to the tree that it
// is dragged from.
const ui::ClipboardFormatType& GetDragFormat();

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_TREE_TAB_TREE_DRAG_DATA_H_
