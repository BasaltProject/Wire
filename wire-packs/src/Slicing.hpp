#pragma once

#include "Context.hpp"
#include "PackJson.hpp"

#include <string_view>

namespace basalt::wire::packs {

/// Cuts the atlas described by `table` into single textures under `folder`.
void sliceAtlas(Context& context, const json::Value& table, std::string_view folder, bool keepAtlas);
/// Rebuilds the atlas only when every one of its pieces is there: a partial one would blank the rest.
void composeAtlas(Context& context, const json::Value& table, std::string_view folder);

void splitChests(Context& context);
void joinChests(Context& context);

} // namespace basalt::wire::packs
