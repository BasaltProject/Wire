#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace basalt::wire::bedrock {

/// Past every id the client already holds, so a name it knows and this server never declares cannot share a number.
inline constexpr std::int32_t kItemIdOffset = 10000;

[[nodiscard]] constexpr std::int32_t wireItemId(const std::int32_t runtimeId) {
    return runtimeId == 0 ? 0 : runtimeId + kItemIdOffset;
}

struct ItemName {
    std::string_view java;
    std::int32_t palettePlace = 0;
    std::int32_t data = 0;
};

struct ItemStandIn {
    std::int32_t palettePlace = 0;
    int since = 0;
    std::int32_t standInPlace = 0;
    std::int32_t standInData = 0;
};

/// The names this server declares to a client, in the order it declares them.
[[nodiscard]] std::span<const std::string_view> bedrockItemPalette();

/// Every name some older client lacks, sorted by palette place.
[[nodiscard]] std::span<const ItemStandIn> bedrockItemStandIns();

[[nodiscard]] const ItemStandIn* bedrockItemStandIn(std::int32_t palettePlace, int protocol);

/// Whether a client of this protocol knows a palette name.
[[nodiscard]] bool bedrockItemNameKnown(std::string_view name, int protocol);

[[nodiscard]] std::span<const ItemName> bedrockItems();

[[nodiscard]] const ItemName* bedrockItem(std::string_view javaItem);

struct ItemDefinitionRow {
    std::string_view name;
    std::int32_t version = 2;
    bool componentBased = false;
    std::uint32_t begin = 0;
    std::uint32_t size = 0;
};

struct ItemDefinition {
    std::int32_t version = 2;
    bool componentBased = false;
    std::span<const std::uint8_t> components;
};

[[nodiscard]] std::span<const ItemDefinitionRow> bedrockItemDefinitionRows();

[[nodiscard]] std::span<const std::uint8_t> bedrockItemDefinitionBlob();

/// What a client of this protocol is told about an item: its version, whether it is data, and its components.
[[nodiscard]] ItemDefinition bedrockItemDefinition(std::string_view name, int protocol);

} // namespace basalt::wire::bedrock
