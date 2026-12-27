#include "Image.hpp"

#include <basalt/wire/io/Compression.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <zlib.h>

namespace basalt::wire::packs {
namespace {

constexpr std::array<std::uint8_t, 8> kSignature{137, 80, 78, 71, 13, 10, 26, 10};
constexpr std::uint32_t kMaxSide = 8192;
constexpr std::uint64_t kMaxPixels = 4096ULL * 4096ULL;

std::uint32_t be32(const std::uint8_t* at) {
    return (std::uint32_t{at[0]} << 24U) | (std::uint32_t{at[1]} << 16U) | (std::uint32_t{at[2]} << 8U) | at[3];
}

struct Header {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t colour = 0;
    bool interlaced = false;

    [[nodiscard]] std::uint32_t channels() const {
        constexpr std::array<std::uint32_t, 7> kChannels{1, 0, 3, 1, 2, 0, 4};
        return kChannels[colour];
    }

    [[nodiscard]] std::size_t rowBytes(std::uint32_t w) const {
        return (static_cast<std::size_t>(w) * channels() * depth + 7) / 8;
    }
};

struct Pass {
    std::uint32_t x0, y0, dx, dy;
};

constexpr std::array<Pass, 7> kAdam7{
    {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}}};
constexpr std::array<Pass, 1> kWhole{{{0, 0, 1, 1}}};

std::uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    return static_cast<std::uint8_t>(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

bool unfilter(std::uint8_t filter, std::span<std::uint8_t> row, std::span<const std::uint8_t> above, std::size_t step) {
    if (filter > 4) {
        return false;
    }
    for (std::size_t i = 0; i < row.size(); ++i) {
        const int left = i >= step ? row[i - step] : 0;
        const int up = above[i];
        const int corner = i >= step ? above[i - step] : 0;
        const int add = filter == 1   ? left
                        : filter == 2 ? up
                        : filter == 3 ? (left + up) / 2
                        : filter == 4 ? paeth(left, up, corner)
                                      : 0;
        row[i] = static_cast<std::uint8_t>(row[i] + add);
    }
    return true;
}

struct Palette {
    std::array<std::array<std::uint8_t, 4>, 256> colours{};
    std::array<std::uint16_t, 3> key{};
    bool keyed = false;
};

void expand(const Header& header, const Palette& palette, std::span<const std::uint8_t> row, std::uint32_t x,
            std::uint8_t* out) {
    const auto sample = [&](std::uint32_t index) -> std::uint16_t {
        if (header.depth == 16) {
            return static_cast<std::uint16_t>((row[index * 2] << 8U) | row[index * 2 + 1]);
        }
        if (header.depth == 8) {
            return row[index];
        }
        const std::uint32_t bit = index * header.depth;
        return static_cast<std::uint16_t>((row[bit / 8] >> (8 - header.depth - bit % 8)) & ((1U << header.depth) - 1));
    };
    const auto byte = [&](std::uint16_t value) -> std::uint8_t {
        if (header.depth == 16) {
            return static_cast<std::uint8_t>(value >> 8U);
        }
        return static_cast<std::uint8_t>(value * 255U / ((1U << header.depth) - 1));
    };
    const std::uint32_t first = x * header.channels();
    if (header.colour == 3) {
        std::memcpy(out, palette.colours[sample(first) & 0xffU].data(), 4);
        return;
    }
    const bool grey = header.colour == 0 || header.colour == 4;
    const std::uint16_t r = sample(first);
    const std::uint16_t g = grey ? r : sample(first + 1);
    const std::uint16_t b = grey ? r : sample(first + 2);
    out[0] = byte(r);
    out[1] = byte(g);
    out[2] = byte(b);
    if (header.colour == 4 || header.colour == 6) {
        out[3] = byte(sample(first + header.channels() - 1));
    } else {
        const bool match =
            palette.keyed && r == palette.key[0] && (grey || (g == palette.key[1] && b == palette.key[2]));
        out[3] = match ? 0 : 255;
    }
}

void appendChunk(std::vector<std::uint8_t>& out, std::string_view type, std::span<const std::uint8_t> body) {
    const auto put = [&out](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<std::uint8_t>(value >> static_cast<unsigned>(shift)));
        }
    };
    put(static_cast<std::uint32_t>(body.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), body.begin(), body.end());
    put(static_cast<std::uint32_t>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

} // namespace

Image Image::blank(std::uint32_t width, std::uint32_t height) {
    return {width, height, std::vector<std::uint8_t>(std::size_t{width} * height * 4)};
}

Image Image::crop(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) const {
    Image result = blank(w, h);
    if (x >= width || y >= height) {
        return result;
    }
    for (std::uint32_t row = 0; row < std::min(h, height - y); ++row) {
        std::memcpy(result.pixels.data() + std::size_t{row} * w * 4,
                    pixels.data() + (std::size_t{y + row} * width + x) * 4, std::size_t{std::min(w, width - x)} * 4);
    }
    return result;
}

void Image::paste(const Image& source, std::uint32_t x, std::uint32_t y) {
    if (x >= width || y >= height) {
        return;
    }
    for (std::uint32_t row = 0; row < std::min(source.height, height - y); ++row) {
        std::memcpy(pixels.data() + (std::size_t{y + row} * width + x) * 4,
                    source.pixels.data() + std::size_t{row} * source.width * 4,
                    std::size_t{std::min(source.width, width - x)} * 4);
    }
}

Image Image::flipped(bool horizontal, bool vertical) const {
    Image result = blank(width, height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t fromX = horizontal ? width - 1 - x : x;
            const std::uint32_t fromY = vertical ? height - 1 - y : y;
            std::memcpy(result.pixels.data() + (std::size_t{y} * width + x) * 4,
                        pixels.data() + (std::size_t{fromY} * width + fromX) * 4, 4);
        }
    }
    return result;
}

Image Image::scaled(std::uint32_t w, std::uint32_t h) const {
    Image result = blank(w, h);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::size_t fromX = std::size_t{x} * width / w;
            const std::size_t fromY = std::size_t{y} * height / h;
            std::memcpy(result.pixels.data() + (std::size_t{y} * w + x) * 4,
                        pixels.data() + (fromY * width + fromX) * 4, 4);
        }
    }
    return result;
}

std::optional<Image> decodePng(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kSignature.size() || !std::equal(kSignature.begin(), kSignature.end(), bytes.begin())) {
        return std::nullopt;
    }
    Header header;
    Palette palette;
    for (auto& colour : palette.colours) {
        colour = {0, 0, 0, 255};
    }
    std::vector<std::uint8_t> compressed;
    for (std::size_t at = 8; at + 12 <= bytes.size();) {
        const std::uint32_t length = be32(bytes.data() + at);
        if (length > bytes.size() - at - 12) {
            return std::nullopt;
        }
        const std::string_view type{reinterpret_cast<const char*>(bytes.data() + at + 4), 4};
        const std::span<const std::uint8_t> body = bytes.subspan(at + 8, length);
        if (type == "IHDR" && length == 13) {
            header = {be32(body.data()), be32(body.data() + 4), body[8], body[9], body[12] == 1};
        } else if (type == "PLTE") {
            for (std::size_t i = 0; i < std::min<std::size_t>(length / 3, 256); ++i) {
                std::memcpy(palette.colours[i].data(), body.data() + i * 3, 3);
            }
        } else if (type == "tRNS" && header.colour == 3) {
            for (std::size_t i = 0; i < std::min<std::size_t>(length, 256); ++i) {
                palette.colours[i][3] = body[i];
            }
        } else if (type == "tRNS" && length >= 2) {
            palette.keyed = true;
            for (std::size_t i = 0; i < std::min<std::size_t>(length / 2, 3); ++i) {
                palette.key[i] = static_cast<std::uint16_t>((body[i * 2] << 8U) | body[i * 2 + 1]);
            }
        } else if (type == "IDAT") {
            compressed.insert(compressed.end(), body.begin(), body.end());
        } else if (type == "IEND") {
            break;
        }
        at += std::size_t{length} + 12;
    }
    const bool depthKnown =
        header.depth == 1 || header.depth == 2 || header.depth == 4 || header.depth == 8 || header.depth == 16;
    if (header.width == 0 || header.height == 0 || header.width > kMaxSide || header.height > kMaxSide ||
        std::uint64_t{header.width} * header.height > kMaxPixels || !depthKnown || header.colour > 6 ||
        header.channels() == 0) {
        return std::nullopt;
    }
    const std::span<const Pass> passes =
        header.interlaced ? std::span<const Pass>{kAdam7} : std::span<const Pass>{kWhole};
    const auto size = [&header](const Pass& pass) {
        return std::pair{(header.width + pass.dx - 1 - pass.x0) / pass.dx,
                         (header.height + pass.dy - 1 - pass.y0) / pass.dy};
    };
    std::size_t expected = 0;
    for (const Pass& pass : passes) {
        const auto [w, h] = size(pass);
        expected += w == 0 ? 0 : (header.rowBytes(w) + 1) * h;
    }
    auto raw = io::zlib::decompress(compressed, expected);
    if (!raw || raw->size() < expected) {
        return std::nullopt;
    }
    Image image = Image::blank(header.width, header.height);
    const std::size_t step = std::max<std::size_t>(1, header.channels() * header.depth / 8);
    std::size_t at = 0;
    for (const Pass& pass : passes) {
        const auto [w, h] = size(pass);
        if (w == 0) {
            continue;
        }
        const std::size_t length = header.rowBytes(w);
        std::vector<std::uint8_t> above(length);
        for (std::uint32_t y = 0; y < h; ++y) {
            const std::uint8_t filter = (*raw)[at++];
            const std::span<std::uint8_t> row{raw->data() + at, length};
            if (!unfilter(filter, row, above, step)) {
                return std::nullopt;
            }
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::size_t pixel = std::size_t{pass.y0 + y * pass.dy} * header.width + pass.x0 + x * pass.dx;
                expand(header, palette, row, x, image.pixels.data() + pixel * 4);
            }
            std::ranges::copy(row, above.begin());
            at += length;
        }
    }
    return image;
}

std::vector<std::uint8_t> encodePng(const Image& image) {
    const std::size_t length = std::size_t{image.width} * 4;
    std::vector<std::uint8_t> raw;
    raw.reserve((length + 1) * image.height);
    for (std::uint32_t y = 0; y < image.height; ++y) {
        const std::uint8_t* row = image.pixels.data() + y * length;
        raw.push_back(y == 0 ? 0 : 2);
        for (std::size_t i = 0; i < length; ++i) {
            raw.push_back(y == 0 ? row[i] : static_cast<std::uint8_t>(row[i] - (row - length)[i]));
        }
    }
    std::vector<std::uint8_t> out{kSignature.begin(), kSignature.end()};
    std::array<std::uint8_t, 13> ihdr{};
    for (unsigned i = 0; i < 4; ++i) {
        ihdr[i] = static_cast<std::uint8_t>(image.width >> (24U - 8U * i));
        ihdr[4 + i] = static_cast<std::uint8_t>(image.height >> (24U - 8U * i));
    }
    ihdr[8] = 8;
    ihdr[9] = 6;
    appendChunk(out, "IHDR", ihdr);
    const auto compressed = io::zlib::compress(raw, 9);
    appendChunk(out, "IDAT", compressed ? std::span<const std::uint8_t>{*compressed} : std::span<const std::uint8_t>{});
    appendChunk(out, "IEND", {});
    return out;
}

std::optional<Image> decodeTga(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 18 || (bytes[2] != 2 && bytes[2] != 10) || (bytes[16] != 24 && bytes[16] != 32)) {
        return std::nullopt;
    }
    const std::uint32_t width = bytes[12] | (std::uint32_t{bytes[13]} << 8U);
    const std::uint32_t height = bytes[14] | (std::uint32_t{bytes[15]} << 8U);
    if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide ||
        std::uint64_t{width} * height > kMaxPixels) {
        return std::nullopt;
    }
    const std::size_t stride = bytes[16] / 8U;
    const bool packed = bytes[2] == 10;
    std::size_t at = 18U + bytes[0];
    Image image = Image::blank(width, height);
    const std::size_t total = std::size_t{width} * height;
    for (std::size_t pixel = 0; pixel < total;) {
        std::size_t run = total;
        bool repeat = false;
        if (packed) {
            if (at >= bytes.size()) {
                return std::nullopt;
            }
            repeat = (bytes[at] & 0x80U) != 0;
            run = (bytes[at++] & 0x7fU) + 1U;
        }
        for (std::size_t i = 0; i < run && pixel < total; ++i, ++pixel) {
            if (at + stride > bytes.size()) {
                return std::nullopt;
            }
            std::uint8_t* out = image.pixels.data() + pixel * 4;
            out[0] = bytes[at + 2];
            out[1] = bytes[at + 1];
            out[2] = bytes[at];
            out[3] = stride == 4 ? bytes[at + 3] : 255;
            if (!repeat || i + 1 == run) {
                at += stride;
            }
        }
    }
    return (bytes[17] & 0x20U) != 0 ? image : image.flipped(false, true);
}

} // namespace basalt::wire::packs
