// Copyright 2026 The Helium Authors
// You can use, redistribute, and/or modify this source code under
// the terms of the GPL-3.0 license that can be found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_tree/tab_record_serialization.h"

#include <charconv>
#include <system_error>
#include <utility>
#include <vector>

namespace tab_tree {

namespace {

// The data is a list of strings, each written as "<length>:<string>".
constexpr std::string_view kVersion = "1";
constexpr size_t kTabFields = 6;
constexpr size_t kGroupFields = 4;

void AppendField(std::string& data, std::string_view field) {
  data += std::to_string(field.size());
  data += ':';
  data += field;
}

template <typename T>
std::optional<T> ParseNumber(std::string_view text) {
  T number = 0;
  const char* const end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, number);
  if (result.ec != std::errc() || result.ptr != end) {
    return std::nullopt;
  }
  return number;
}

std::optional<std::vector<std::string>> ParseFields(std::string_view data) {
  std::vector<std::string> fields;
  while (!data.empty()) {
    const size_t colon = data.find(':');
    if (colon == std::string_view::npos) {
      return std::nullopt;
    }
    const std::optional<size_t> size =
        ParseNumber<size_t>(data.substr(0, colon));
    data.remove_prefix(colon + 1);
    if (!size || *size > data.size()) {
      return std::nullopt;
    }
    fields.emplace_back(data.substr(0, *size));
    data.remove_prefix(*size);
  }
  return fields;
}

}  // namespace

std::string SerializeTabRecord(const TabRecord& record) {
  std::string data;
  AppendField(data, kVersion);
  AppendField(data, record.id);
  AppendField(data, record.parent);
  AppendField(data, record.panel);
  AppendField(data, record.color ? std::to_string(*record.color) : "");
  AppendField(data, record.collapsed ? "1" : "0");
  for (const GroupRecord& group : record.nested_groups) {
    AppendField(data, group.id);
    AppendField(data, group.visuals.title);
    AppendField(data, std::to_string(group.visuals.color));
    AppendField(data, group.visuals.collapsed ? "1" : "0");
  }
  return data;
}

std::optional<TabRecord> ParseTabRecord(std::string_view data) {
  const std::optional<std::vector<std::string>> parsed = ParseFields(data);
  if (!parsed || parsed->size() < kTabFields ||
      (parsed->size() - kTabFields) % kGroupFields != 0) {
    return std::nullopt;
  }

  const std::vector<std::string>& fields = *parsed;
  if (fields[0] != kVersion || fields[1].empty()) {
    return std::nullopt;
  }
  TabRecord record{.id = fields[1],
                   .parent = fields[2],
                   .panel = fields[3],
                   .collapsed = fields[5] == "1"};
  if (!fields[4].empty()) {
    record.color = ParseNumber<int>(fields[4]);
    if (!record.color) {
      return std::nullopt;
    }
  }

  for (size_t i = kTabFields; i < fields.size(); i += kGroupFields) {
    const std::optional<int> color = ParseNumber<int>(fields[i + 2]);
    if (fields[i].empty() || !color) {
      return std::nullopt;
    }
    record.nested_groups.push_back(
        {.id = fields[i],
         .visuals = {.title = fields[i + 1],
                     .color = *color,
                     .collapsed = fields[i + 3] == "1"}});
  }
  return record;
}

}  // namespace tab_tree
