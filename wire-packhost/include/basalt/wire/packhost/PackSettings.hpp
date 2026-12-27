#pragma once

#include <basalt/wire/common/toml/Toml.hpp>

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace basalt::wire::packhost {

/// The `[resource-packs]` table of a Basalt product.
struct PackSettings {
    std::string folder = "resource_packs";
    /// File names or http(s) URLs, highest priority first; `*` stands for every file not named.
    std::vector<std::string> packs{"*"};
    bool required = false;
    std::string prompt;
    /// Zero serves downloads on the game port.
    std::int32_t httpPort = 0;
    std::string publicUrl;
    bool convert = true;

    /// The defaults for a missing table; an error names the key that cannot be used.
    [[nodiscard]] static std::expected<PackSettings, std::string> fromToml(const common::toml::TomlTable* table);
};

} // namespace basalt::wire::packhost
