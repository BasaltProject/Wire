#pragma once

#include <array>
#include <string_view>

namespace basalt::wire::packs {

struct Animated {
    std::string_view texture;
    std::string_view tile;
};

/// Bedrock names an animation by its atlas key, which only for these differs from the file name.
inline constexpr std::array<Animated, 6> kAnimatedTiles{{{"water_still_grey", "still_water_grey"},
                                                         {"water_flow_grey", "flowing_water_grey"},
                                                         {"water_still", "still_water"},
                                                         {"water_flow", "flowing_water"},
                                                         {"lava_still", "still_lava"},
                                                         {"lava_flow", "flowing_lava"}}};

} // namespace basalt::wire::packs
