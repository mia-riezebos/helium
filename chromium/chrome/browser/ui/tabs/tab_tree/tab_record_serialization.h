// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_RECORD_SERIALIZATION_H_
#define CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_RECORD_SERIALIZATION_H_

#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/ui/tabs/tab_tree/tab_tree_types.h"

namespace tab_tree {

std::string SerializeTabRecord(const TabRecord& record);

// Returns nothing if `data` is damaged or has an unknown version.
std::optional<TabRecord> ParseTabRecord(std::string_view data);

}  // namespace tab_tree

#endif  // CHROME_BROWSER_UI_TABS_TAB_TREE_TAB_RECORD_SERIALIZATION_H_
