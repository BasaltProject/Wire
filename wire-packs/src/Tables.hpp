#pragma once

#include "PackJson.hpp"

#include <map>
#include <string>
#include <vector>

namespace basalt::wire::packs {

using Renames = std::map<std::string, std::string, std::less<>>;

[[nodiscard]] const json::Object& renameTables();
[[nodiscard]] const json::Object& langTables();
[[nodiscard]] const json::Object& sliceTables();
/// `[format, {old: new}]` rows, oldest first.
[[nodiscard]] const json::Array& textureMoves();
/// Java texture path without extension, under `textures/`, to the Bedrock paths it feeds, in Bedrock folders.
[[nodiscard]] const std::map<std::string, std::vector<std::string>, std::less<>>& bedrockTextures();
/// Java sound file path to the Bedrock one.
[[nodiscard]] const Renames& bedrockSounds();

[[nodiscard]] Renames renamesOf(const json::Value* table);
[[nodiscard]] Renames inverted(const Renames& renames);

} // namespace basalt::wire::packs
