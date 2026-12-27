#pragma once

#include <basalt/wire/common/json/Json.hpp>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace basalt::wire::packs::json {

using Value = common::JsonValue;
using Object = common::JsonObject;
using Array = std::vector<Value>;

/// Accepts the byte order mark, comments and trailing commas that real packs carry.
[[nodiscard]] std::optional<Value> parse(std::string_view text);
[[nodiscard]] std::optional<Value> parse(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::vector<std::uint8_t> dump(const Value& value);

/// Empty objects and arrays stand in for missing or mistyped values.
[[nodiscard]] const Object& object(const Value* value);
[[nodiscard]] const Array& array(const Value* value);
[[nodiscard]] std::string string(const Value* value);
[[nodiscard]] std::optional<double> number(const Value* value);

[[nodiscard]] Value str(std::string value);
[[nodiscard]] Value num(std::int64_t value);
[[nodiscard]] Value flag(bool value);
[[nodiscard]] Value arr(Array value);
[[nodiscard]] Value obj(Object value);
[[nodiscard]] Object make(std::initializer_list<std::pair<std::string_view, Value>> members);
[[nodiscard]] Object without(const Object& value, std::string_view key);

/// The plain text of a text component.
[[nodiscard]] std::string plainText(const Value* component);

} // namespace basalt::wire::packs::json
