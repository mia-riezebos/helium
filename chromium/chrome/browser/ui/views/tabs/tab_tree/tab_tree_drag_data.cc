// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab_tree/tab_tree_drag_data.h"

#include "base/no_destructor.h"

namespace tab_tree {

const ui::ClipboardFormatType& GetDragFormat() {
  static const base::NoDestructor<ui::ClipboardFormatType> format(
      ui::ClipboardFormatType::CustomPlatformType("helium/x-tab-tree-node"));
  return *format;
}

}  // namespace tab_tree
