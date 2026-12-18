#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/multiversion/java/BlockEntityTypes.hpp>
#include <basalt/wire/multiversion/java/CodecElements.hpp>
#include <basalt/wire/multiversion/java/JavaTranslators.hpp>
#include <basalt/wire/multiversion/java/Link756.hpp>
#include <basalt/wire/multiversion/java/NamedBlockEntities.hpp>
#include <basalt/wire/multiversion/java/NamedNbt.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>
#include <basalt/wire/protocol/play/BitStorage.hpp>
#include <basalt/wire/protocol/play/BlockEntityPackets.hpp>
#include <basalt/wire/protocol/play/PlayPackets.hpp>
#include <basalt/wire/protocol/play/WorldPackets.hpp>

#include <algorithm>
#include <cstdint>
#include <string>

namespace basalt::wire::multiversion::java {
namespace {

namespace play = protocol::play;
using protocol::ProtocolState;

/// parity: `ServerboundClientInformationPacket`.
constexpr std::int32_t kClientInformationConfiguration = 0x00;
constexpr std::int32_t kClientInformationPlay = 14;

constexpr std::size_t kBlocksPerSection = 16 * 16 * 16;
constexpr std::size_t kBiomesPerSection = 4 * 4 * 4;
constexpr int kBlockMaxIndirectBits = 8;
constexpr int kBiomeMaxIndirectBits = 3;

/// parity: `PalettedContainer` never goes below four bits for blocks.
constexpr int kSmallestPalette = 4;

constexpr std::size_t kBitsPerWord = 64;

constexpr std::int32_t kColumnSide = 16;
constexpr std::int32_t kColumnMask = 15;

[[nodiscard]] std::int32_t lightId() {
    static const std::int32_t id = javaTranslators::packetIdAt(protocolVersions::kV1_17_1, ProtocolState::Play, true,
                                                               play::UpdateLightPacket::kId);
    return id;
}

void setBit(std::vector<std::int64_t>& mask, std::size_t index) {
    const std::size_t word = index / kBitsPerWord;
    while (mask.size() <= word) {
        mask.push_back(0);
    }
    mask[word] |= static_cast<std::int64_t>(std::uint64_t{1} << (index % kBitsPerWord));
}

/// Copies one container across without decoding it, length prefix and all.
void copyContainer(io::ByteBuffer& input, io::ByteBuffer& output, std::size_t size, int maxIndirectBits) {
    const int bits = input.readByte();
    if (bits == 0) {
        const std::int32_t value = protocol::varInt::read(input);
        static_cast<void>(protocol::varInt::read(input));
        output.writeByte(static_cast<std::uint8_t>(kSmallestPalette));
        protocol::varInt::write(output, 1);
        protocol::varInt::write(output, value);
        const auto longs = static_cast<std::int32_t>(size * static_cast<std::size_t>(kSmallestPalette) / kBitsPerWord);
        protocol::varInt::write(output, longs);
        for (std::int32_t i = 0; i < longs; ++i) {
            output.writeLong(0);
        }
        return;
    }
    output.writeByte(static_cast<std::uint8_t>(bits));
    if (bits <= maxIndirectBits) {
        const std::int32_t entries = protocol::varInt::read(input);
        protocol::varInt::write(output, entries);
        for (std::int32_t i = 0; i < entries && !input.failed(); ++i) {
            protocol::varInt::write(output, protocol::varInt::read(input));
        }
    }
    const std::int32_t longs = protocol::varInt::read(input);
    protocol::varInt::write(output, longs);
    for (std::int32_t i = 0; i < longs && !input.failed(); ++i) {
        output.writeLong(input.readLong());
    }
}

[[nodiscard]] std::vector<std::int32_t> readContainer(io::ByteBuffer& input, std::size_t size, int maxIndirectBits) {
    const int bits = input.readByte();
    if (bits == 0) {
        const std::int32_t value = protocol::varInt::read(input);
        static_cast<void>(protocol::varInt::read(input));
        return std::vector<std::int32_t>(size, value);
    }
    std::vector<std::int32_t> palette;
    const bool indirect = bits <= maxIndirectBits;
    if (indirect) {
        const std::int32_t entries = protocol::varInt::read(input);
        palette.reserve(std::min(static_cast<std::size_t>(entries < 0 ? 0 : entries), input.readableBytes()));
        for (std::int32_t i = 0; i < entries && !input.failed(); ++i) {
            palette.push_back(protocol::varInt::read(input));
        }
    }
    const std::int32_t longs = protocol::varInt::read(input);
    std::vector<std::uint64_t> words;
    words.reserve(std::min(static_cast<std::size_t>(longs < 0 ? 0 : longs), input.readableBytes()));
    for (std::int32_t i = 0; i < longs && !input.failed(); ++i) {
        words.push_back(static_cast<std::uint64_t>(input.readLong()));
    }
    if (bits < 0 || bits > 32 || words.size() != play::bitStorageLongCount(bits, size)) {
        input.markFailed();
        return {};
    }
    const play::BitStorageView storage{bits, size, words};
    std::vector<std::int32_t> values;
    values.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        const std::int32_t raw = storage.get(i);
        if (!indirect) {
            values.push_back(raw);
        } else if (raw >= 0 && static_cast<std::size_t>(raw) < palette.size()) {
            values.push_back(palette[static_cast<std::size_t>(raw)]);
        } else {
            values.push_back(0);
        }
    }
    return values;
}

} // namespace

bool Link756::clientbound(ProtocolState state, MutablePacket& packet) {
    if (state != ProtocolState::Play) {
        return true;
    }
    if (packet.nativeId() == play::LoginPlayPacket::kId) {
        dropSimulationDistance(packet);
        return true;
    }
    if (packet.nativeId() == play::BlockEntityDataPacket::kId) {
        return nameBlockEntity(packet);
    }
    if (packet.nativeId() != play::MapChunkPacket::kId) {
        return true;
    }
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int32_t x = input.readInt();
    const std::int32_t z = input.readInt();
    const nbt::NbtTag heightmaps = readNamedTag(input);
    const std::int32_t sectionBytes = protocol::varInt::read(input);
    io::ByteBuffer sections =
        io::ByteBuffer::wrap(input.readBytes(static_cast<std::size_t>(sectionBytes < 0 ? 0 : sectionBytes)));

    std::vector<std::int64_t> mask;
    std::vector<std::int32_t> biomes;
    io::ByteBuffer kept;
    std::size_t index = 0;
    while (sections.readableBytes() > 0 && !sections.failed()) {
        const std::int16_t nonAir = sections.readShort();
        io::ByteBuffer blocks;
        copyContainer(sections, blocks, kBlocksPerSection, kBlockMaxIndirectBits);
        const std::vector<std::int32_t> sectionBiomes =
            readContainer(sections, kBiomesPerSection, kBiomeMaxIndirectBits);
        biomes.insert(biomes.end(), sectionBiomes.begin(), sectionBiomes.end());
        if (nonAir != 0) {
            setBit(mask, index);
            kept.writeShort(nonAir);
            kept.writeBytes(blocks.readable());
        }
        index++;
    }

    const std::int32_t blockEntities = protocol::varInt::read(input);
    std::vector<nbt::NbtCompound> named;
    for (std::int32_t i = 0; i < blockEntities && !input.failed(); ++i) {
        const std::uint8_t packedXZ = input.readByte();
        const std::int16_t y = input.readShort();
        const std::int32_t type = protocol::varInt::read(input);
        const nbt::NbtTag tag = readNamedTag(input);
        named.push_back(namedBlockEntities::tagFor(type, tag.get<nbt::NbtCompound>(), x * kColumnSide + (packedXZ >> 4),
                                                   y, z * kColumnSide + (packedXZ & kColumnMask)));
    }
    if (!input.failed()) {
        // The light rode inside the chunk from 1.18; before, it is a packet of its own that follows the chunk.
        io::ByteBuffer light;
        protocol::varInt::write(light, x);
        protocol::varInt::write(light, z);
        light.writeBytes(input.readable());
        packet.continued.push_back({lightId(), play::UpdateLightPacket::kId, light.toVector()});
    }

    const std::vector<std::uint8_t> data = kept.toVector();
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeInt(x);
        output.writeInt(z);
        protocol::varInt::write(output, static_cast<std::int32_t>(mask.size()));
        for (const std::int64_t word : mask) {
            output.writeLong(word);
        }
        writeNamedNbt(output, heightmaps);
        protocol::varInt::write(output, static_cast<std::int32_t>(biomes.size()));
        for (const std::int32_t biome : biomes) {
            protocol::varInt::write(output, biome);
        }
        protocol::varInt::write(output, static_cast<std::int32_t>(data.size()));
        output.writeBytes(data);
        protocol::varInt::write(output, static_cast<std::int32_t>(named.size()));
        for (const nbt::NbtCompound& tag : named) {
            writeNamedNbt(output, nbt::NbtTag::ofCompound(tag));
        }
    });
    return true;
}

bool Link756::nameBlockEntity(MutablePacket& packet) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int64_t packed = input.readLong();
    const std::int32_t type = protocol::varInt::read(input);
    const nbt::NbtTag tag = readNamedTag(input);
    const std::uint8_t action = namedBlockEntities::actionFor(blockEntityTypes::nativeName(type));
    if (input.failed() || action == namedBlockEntities::kNoAction) {
        return false;
    }
    const play::BlockPos pos = play::BlockPos::unpack(packed);
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeLong(packed);
        output.writeByte(action);
        writeNamedNbt(output, nbt::NbtTag::ofCompound(
                                  namedBlockEntities::tagFor(type, tag.get<nbt::NbtCompound>(), pos.x, pos.y, pos.z)));
    });
    return true;
}

void Link756::dropSimulationDistance(MutablePacket& packet) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int32_t entityId = input.readInt();
    const std::uint8_t hardcore = input.readByte();
    const std::uint8_t gamemode = input.readByte();
    const std::uint8_t previousGamemode = input.readByte();
    const std::int32_t worlds = protocol::varInt::read(input);
    std::vector<std::string> worldNames;
    for (std::int32_t i = 0; i < worlds && !input.failed(); ++i) {
        worldNames.push_back(protocol::readString(input));
    }
    nbt::NbtTag codec = readNamedTag(input);
    // parity: `Biome` read its terrain shape until 1.18.
    forEachCodecElement(codec, "minecraft:worldgen/biome", [](nbt::NbtCompound&, nbt::NbtCompound& biome) {
        biome.set("depth", nbt::NbtTag::ofFloat(0.125F));
        biome.set("scale", nbt::NbtTag::ofFloat(0.05F));
    });
    const nbt::NbtTag dimension = readNamedTag(input);
    const std::string worldName = protocol::readString(input);
    const std::int64_t hashedSeed = input.readLong();
    const std::int32_t maxPlayers = protocol::varInt::read(input);
    const std::int32_t viewDistance = protocol::varInt::read(input);
    static_cast<void>(protocol::varInt::read(input));
    if (input.failed()) {
        return;
    }
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeInt(entityId);
        output.writeByte(hardcore);
        output.writeByte(gamemode);
        output.writeByte(previousGamemode);
        protocol::varInt::write(output, static_cast<std::int32_t>(worldNames.size()));
        for (const std::string& name : worldNames) {
            protocol::writeString(output, name);
        }
        writeNamedNbt(output, codec);
        writeNamedNbt(output, dimension);
        protocol::writeString(output, worldName);
        output.writeLong(hashedSeed);
        protocol::varInt::write(output, maxPlayers);
        protocol::varInt::write(output, viewDistance);
        output.writeBytes(input.readable());
    });
}

bool Link756::serverbound(ProtocolState state, MutablePacket& packet) {
    // What a client says about itself grew: 1.18 added whether it wants to be listed.
    const bool settings =
        (state == ProtocolState::Configuration && packet.nativeId() == kClientInformationConfiguration) ||
        (state == ProtocolState::Play && packet.nativeId() == kClientInformationPlay);
    if (!settings) {
        return true;
    }
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeBytes(packet.body);
        output.writeByte(1);
    });
    return true;
}

} // namespace basalt::wire::multiversion::java
