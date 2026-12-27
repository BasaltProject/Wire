#pragma once

#include "PackJson.hpp"

#include <basalt/wire/packs/Pack.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace basalt::wire::packs {

/// The newest format this build writes.
inline constexpr std::int32_t kLatestFormat = 104;
/// From this format on a pack states `min_format` and `max_format` instead of one number.
inline constexpr std::int32_t kLastSingleNumber = 64;

struct FormatRange {
    std::int32_t min = 0;
    std::int32_t max = 0;

    [[nodiscard]] bool contains(std::int32_t format) const { return format >= min && format <= max; }
};

struct Overlay {
    std::string directory;
    FormatRange formats;
};

struct PackMeta {
    FormatRange formats{.min = 0, .max = 0};
    bool bounded = false;
    json::Value description;
    json::Object root;
    std::vector<Overlay> overlays;

    [[nodiscard]] bool supports(std::int32_t format) const {
        return formats.contains(format) && (format <= kLastSingleNumber || bounded);
    }
};

[[nodiscard]] std::optional<PackMeta> readMeta(const PackArchive& pack);
/// The format whose layout the files follow, when converting to `target`.
[[nodiscard]] std::int32_t sourceFormat(const PackArchive& pack, const PackMeta& meta, std::int32_t target);
/// Folds the overlays that apply to `format` into the base and drops the rest.
void applyOverlays(PackArchive& pack, const PackMeta& meta, std::int32_t format);
void writeMeta(PackArchive& pack, const PackMeta& meta, FormatRange formats);

} // namespace basalt::wire::packs
