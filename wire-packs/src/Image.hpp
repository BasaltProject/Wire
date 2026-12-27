#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace basalt::wire::packs {

/// Eight bit RGBA, row by row from the top.
struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] static Image blank(std::uint32_t width, std::uint32_t height);
    /// Parts outside this image come out transparent.
    [[nodiscard]] Image crop(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const;
    void paste(const Image& source, std::uint32_t x, std::uint32_t y);
    [[nodiscard]] Image flipped(bool horizontal, bool vertical) const;
    [[nodiscard]] Image scaled(std::uint32_t w, std::uint32_t h) const;
};

[[nodiscard]] std::optional<Image> decodePng(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::vector<std::uint8_t> encodePng(const Image& image);
/// True colour Targa only, which is what Bedrock packs ship.
[[nodiscard]] std::optional<Image> decodeTga(std::span<const std::uint8_t> bytes);

} // namespace basalt::wire::packs
