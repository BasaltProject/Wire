#pragma once

#include "Context.hpp"
#include "Tables.hpp"

#include <cstdint>

namespace basalt::wire::packs {

/// Rewrites the layout of the `minecraft` namespace from one pack format to another.
void convertLayout(Context& context, std::int32_t from, std::int32_t to);

void lowercasePaths(Context& context);
void flatten(Context& context);
void unflatten(Context& context, std::int32_t to);

/// Renames textures under `textures/` of the `minecraft` namespace and the model references to them.
void moveTextures(PackArchive& pack, const Renames& moves);

void upgradeItemModels(Context& context);
void downgradeItemModels(Context& context);

} // namespace basalt::wire::packs
