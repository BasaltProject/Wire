#include <basalt/wire/multiversion/ChunkRewriter.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/play/PalettedContainer.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace basalt::wire::multiversion {
namespace {

namespace varInt = protocol::varInt;
namespace paletted = protocol::play::palettedContainer;

constexpr std::size_t kCells = 4 * 4 * 4;
constexpr std::size_t kBlocks = 16 * 16 * 16;
/// parity: the global palette width of the vanilla biome registry.
constexpr int kBiomeDirectBits = 7;
constexpr std::size_t kMaxPaletteEntries = 256;

[[nodiscard]] std::size_t packedWords(std::size_t size, int bits) {
    const std::size_t perWord = 64 / static_cast<std::size_t>(bits);
    return (size + perWord - 1) / perWord;
}

[[nodiscard]] std::size_t packedAt(std::span<const std::uint8_t> words, int bits, std::size_t index) {
    const std::size_t perWord = 64 / static_cast<std::size_t>(bits);
    std::uint64_t word = 0;
    for (const std::uint8_t byte : words.subspan((index / perWord) * 8, 8)) {
        word = (word << 8U) | byte;
    }
    return static_cast<std::size_t>((word >> ((index % perWord) * static_cast<std::size_t>(bits))) &
                                    ((std::uint64_t{1} << bits) - 1));
}

/// Reads an indirect container past its bits byte, leaving the packed words where they are.
[[nodiscard]] std::size_t readIndirect(io::ByteBuffer& input, int bits, std::size_t size,
                                       std::array<std::int32_t, kMaxPaletteEntries>& palette,
                                       std::span<const std::uint8_t>& words) {
    const auto entries = static_cast<std::size_t>(protocol::readCollectionSize(input));
    if (entries > palette.size()) {
        input.markFailed();
        return 0;
    }
    for (std::size_t i = 0; i < entries; ++i) {
        palette[i] = varInt::read(input);
    }
    words = input.readSpan(packedWords(size, bits) * 8);
    return input.failed() ? 0 : entries;
}

} // namespace

std::vector<std::uint8_t> ChunkRewriter::rewrite(std::span<const std::uint8_t> sections) {
    io::ByteBuffer input = io::ByteBuffer::wrap(std::vector<std::uint8_t>{sections.begin(), sections.end()});
    io::ByteBuffer output;

    // parity: a server may pad the buffer past its last section; what cannot form a section is dropped.
    while (input.readableBytes() > 0 && !input.failed()) {
        io::ByteBuffer section;
        const std::int16_t blockCount = input.readShort();
        section.writeShort(blockCount);
        const std::int16_t fluids =
            options_.readsFluidCount ? input.readShort() : (options_.fluidCount ? blockCount : 0);
        if (options_.fluidCount) {
            section.writeShort(fluids);
        }

        blockContainer(input, section);
        if (input.failed()) {
            break;
        }
        biomeContainer(input, section);
        if (input.failed()) {
            break;
        }
        output.writeBytes(section.readable());
    }
    return output.toVector();
}

std::vector<std::uint8_t> ChunkRewriter::rewriteBiomes(std::span<const std::uint8_t> biomes) {
    io::ByteBuffer input = io::ByteBuffer::wrap(std::vector<std::uint8_t>{biomes.begin(), biomes.end()});
    io::ByteBuffer output;
    while (input.readableBytes() > 0 && !input.failed()) {
        biomeContainer(input, output);
    }
    return input.failed() ? std::vector<std::uint8_t>{} : output.toVector();
}

void ChunkRewriter::biomeContainer(io::ByteBuffer& input, io::ByteBuffer& output) const {
    if (options_.biomes == Biomes::Cells) {
        copyContainer(input, output, kCells, paletted::kNoiseBiomeMaxIndirectBits);
        return;
    }
    if (options_.biomes == Biomes::BlocksToCells) {
        cellsContainer(input, output);
        return;
    }
    const std::vector<std::int32_t> from = paletted::read(input, kCells, paletted::kNoiseBiomeMaxIndirectBits);
    if (input.failed() || from.size() != kCells) {
        return;
    }
    std::array<std::int32_t, kBlocks> blocks{};
    for (std::size_t block = 0; block < kBlocks; ++block) {
        blocks[block] = from[((block >> 10U) << 4U) | (((block >> 6U) & 3U) << 2U) | ((block >> 2U) & 3U)];
    }
    paletted::write(output, blocks, paletted::kBiomeMinIndirectBits, paletted::kBiomeMaxIndirectBits, kBiomeDirectBits);
}

void ChunkRewriter::blockContainer(io::ByteBuffer& input, io::ByteBuffer& output) {
    const int bits = input.peekByte();
    if (bits < paletted::kBlockMinIndirectBits || bits > paletted::kBlockMaxIndirectBits) {
        const std::vector<std::int32_t> blocks =
            paletted::read(input, kBlocksPerSection, paletted::kBlockMaxIndirectBits);
        if (input.failed() || blocks.size() != kBlocksPerSection) {
            input.markFailed();
            return;
        }
        for (std::size_t i = 0; i < kBlocksPerSection; ++i) {
            scratch_[i] = mapped(blocks[i]);
        }
        writeContainer(output, scratch_, paletted::kBlockMinIndirectBits, paletted::kBlockMaxIndirectBits,
                       options_.olderDirectBits);
        return;
    }

    input.skip(1);
    std::array<std::int32_t, kMaxPaletteEntries> palette{};
    std::span<const std::uint8_t> words;
    const std::size_t entries = readIndirect(input, bits, kBlocksPerSection, palette, words);
    if (input.failed()) {
        return;
    }
    bool distinct = entries > 1;
    for (std::size_t i = 0; i < entries; ++i) {
        palette[i] = mapped(palette[i]);
        const auto earlier = std::span{palette}.first(i);
        distinct = distinct && std::ranges::find(earlier, palette[i]) == earlier.end();
    }
    // Two states falling together shrink the palette, so only then are the blocks packed again.
    if (!distinct) {
        for (std::size_t i = 0; i < kBlocksPerSection; ++i) {
            const std::size_t index = packedAt(words, bits, i);
            if (index >= entries) {
                input.markFailed();
                return;
            }
            scratch_[i] = palette[index];
        }
        writeContainer(output, scratch_, paletted::kBlockMinIndirectBits, paletted::kBlockMaxIndirectBits,
                       options_.olderDirectBits);
        return;
    }
    output.writeByte(static_cast<std::uint8_t>(bits));
    varInt::write(output, static_cast<std::int32_t>(entries));
    for (std::size_t i = 0; i < entries; ++i) {
        varInt::write(output, palette[i]);
    }
    if (options_.lengthPrefixedData) {
        varInt::write(output, static_cast<std::int32_t>(words.size() / 8));
    }
    output.writeBytes(words);
}

std::int32_t ChunkRewriter::mapped(std::int32_t state) const {
    const std::int32_t older = blockStates_->map(state);
    return older == IdLookup::kNone ? options_.fallbackState : older;
}

void ChunkRewriter::cellsContainer(io::ByteBuffer& input, io::ByteBuffer& output) const {
    const int bits = input.peekByte();
    if (bits == 0) {
        input.skip(1);
        const std::int32_t only = varInt::read(input);
        if (!input.failed()) {
            output.writeByte(0);
            varInt::write(output, only);
        }
        return;
    }
    std::vector<std::int32_t> blocks;
    std::array<std::int32_t, kMaxPaletteEntries> palette{};
    std::span<const std::uint8_t> words;
    std::size_t entries = 0;
    const bool indirect = bits > 0 && bits <= paletted::kBiomeMaxIndirectBits;
    if (indirect) {
        input.skip(1);
        entries = readIndirect(input, bits, kBlocks, palette, words);
    } else {
        blocks = paletted::read(input, kBlocks, paletted::kBiomeMaxIndirectBits);
    }
    if (input.failed() || (!indirect && blocks.size() != kBlocks)) {
        input.markFailed();
        return;
    }
    std::array<std::int32_t, kCells> cells{};
    for (std::size_t cell = 0; cell < kCells; ++cell) {
        // The block at the cell's centre is the one the zoom almost always gives back the noise biome for.
        const std::size_t x = (cell & 3U) * 4 + 2;
        const std::size_t z = ((cell >> 2U) & 3U) * 4 + 2;
        const std::size_t y = (cell >> 4U) * 4 + 2;
        const std::size_t at = (y << 8U) | (z << 4U) | x;
        if (!indirect) {
            cells[cell] = blocks[at];
            continue;
        }
        const std::size_t index = packedAt(words, bits, at);
        if (index >= entries) {
            input.markFailed();
            return;
        }
        cells[cell] = palette[index];
    }
    paletted::write(output, cells, paletted::kBiomeMinIndirectBits, paletted::kNoiseBiomeMaxIndirectBits,
                    kBiomeDirectBits);
}

void ChunkRewriter::writeContainer(io::ByteBuffer& output, std::span<const std::int32_t> values, int minIndirectBits,
                                   int maxIndirectBits, int directBits) const {
    if (!options_.lengthPrefixedData) {
        paletted::write(output, values, minIndirectBits, maxIndirectBits, directBits);
        return;
    }

    io::ByteBuffer modern;
    paletted::write(modern, values, minIndirectBits, maxIndirectBits, directBits);

    const std::uint8_t bits = modern.readByte();
    output.writeByte(bits);
    if (bits == 0) {
        varInt::write(output, varInt::read(modern));
        // Leaving it out is a byte short and the client reads the next field as a length.
        varInt::write(output, 0);
        return;
    }
    if (bits <= maxIndirectBits) {
        const std::int32_t entries = varInt::read(modern);
        varInt::write(output, entries);
        for (std::int32_t i = 0; i < entries; ++i) {
            varInt::write(output, varInt::read(modern));
        }
    }

    const auto words = static_cast<std::int32_t>(modern.readableBytes() / 8);
    varInt::write(output, words);
    for (std::int32_t i = 0; i < words; ++i) {
        output.writeLong(modern.readLong());
    }
}

void ChunkRewriter::copyContainer(io::ByteBuffer& input, io::ByteBuffer& output, std::size_t size,
                                  int maxIndirectBits) const {
    const std::uint8_t bits = input.readByte();
    if (bits > 64) {
        input.markFailed();
        return;
    }
    output.writeByte(bits);
    if (bits == 0) {
        varInt::write(output, varInt::read(input));
        if (options_.lengthPrefixedData) {
            varInt::write(output, 0);
        }
        return;
    }
    if (bits <= maxIndirectBits) {
        const std::int32_t entries = protocol::readCollectionSize(input);
        varInt::write(output, entries);
        for (std::int32_t i = 0; i < entries && !input.failed(); ++i) {
            varInt::write(output, varInt::read(input));
        }
    }

    const std::size_t valuesPerLong = 64 / bits;
    const auto words = static_cast<std::int32_t>((size + valuesPerLong - 1) / valuesPerLong);
    if (options_.lengthPrefixedData) {
        varInt::write(output, words);
    }
    for (std::int32_t i = 0; i < words && !input.failed(); ++i) {
        output.writeLong(input.readLong());
    }
}

} // namespace basalt::wire::multiversion
