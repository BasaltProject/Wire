#include <basalt/wire/bedrock/BedrockResourcePacks.hpp>
#include <basalt/wire/bedrock/BedrockTypes.hpp>

#include <algorithm>
#include <mbedtls/sha256.h>

namespace basalt::wire::bedrock {
namespace {

constexpr std::uint8_t kResourcesPackType = 6;

void writeBool(io::ByteBuffer& buffer, const bool value) { buffer.writeByte(value ? 1 : 0); }

} // namespace

std::shared_ptr<const BedrockResourcePack> BedrockResourcePack::of(const common::Uuid id, std::string version,
                                                                   std::vector<std::uint8_t> bytes) {
    auto pack = std::make_shared<BedrockResourcePack>();
    pack->id = id;
    pack->version = std::move(version);
    pack->bytes = std::move(bytes);
    static_cast<void>(mbedtls_sha256(pack->bytes.data(), pack->bytes.size(), pack->sha256.data(), 0));
    return pack;
}

void writeResourcePacksInfo(io::ByteBuffer& buffer, const BedrockResourcePackOffer& offer) {
    writeBool(buffer, offer.required);
    writeBool(buffer, false);
    writeBool(buffer, false);
    writeBool(buffer, false);
    writeUuid(buffer, 0, 0);
    writeString(buffer, "");
    writeVarUInt(buffer, static_cast<std::uint32_t>(offer.packs.size()));
    for (const auto& pack : offer.packs) {
        writeUuid(buffer, pack->id.high(), pack->id.low());
        writeString(buffer, pack->version);
        writeLongLE(buffer, static_cast<std::int64_t>(pack->bytes.size()));
        writeString(buffer, "");
        writeString(buffer, "");
        writeString(buffer, "");
        writeBool(buffer, false);
        writeBool(buffer, false);
        writeBool(buffer, false);
        writeString(buffer, "");
    }
}

void writeResourcePackStack(io::ByteBuffer& buffer, const BedrockResourcePackOffer& offer,
                            const std::string_view gameVersion) {
    writeBool(buffer, offer.required);
    writeVarUInt(buffer, static_cast<std::uint32_t>(offer.packs.size()));
    for (const auto& pack : offer.packs) {
        writeString(buffer, pack->id.toString());
        writeString(buffer, pack->version);
        writeString(buffer, "");
    }
    writeString(buffer, gameVersion);
    writeIntLE(buffer, 0);
    writeBool(buffer, false);
    writeBool(buffer, false);
}

void writeResourcePackDataInfo(io::ByteBuffer& buffer, const BedrockResourcePack& pack) {
    writeString(buffer, pack.key());
    writeIntLE(buffer, static_cast<std::int32_t>(kResourcePackChunkSize));
    writeIntLE(buffer, static_cast<std::int32_t>(pack.chunkCount()));
    writeLongLE(buffer, static_cast<std::int64_t>(pack.bytes.size()));
    writeVarUInt(buffer, static_cast<std::uint32_t>(pack.sha256.size()));
    buffer.writeBytes(pack.sha256);
    writeBool(buffer, false);
    buffer.writeByte(kResourcesPackType);
}

void writeResourcePackChunk(io::ByteBuffer& buffer, const BedrockResourcePack& pack, const std::size_t index) {
    const std::size_t offset = std::min(index * kResourcePackChunkSize, pack.bytes.size());
    const std::size_t length = std::min(kResourcePackChunkSize, pack.bytes.size() - offset);
    writeString(buffer, pack.key());
    writeIntLE(buffer, static_cast<std::int32_t>(index));
    writeLongLE(buffer, static_cast<std::int64_t>(offset));
    writeIntLE(buffer, static_cast<std::int32_t>(length));
    buffer.writeBytes(std::span{pack.bytes}.subspan(offset, length));
}

std::optional<ResourcePackChunkRequest> readResourcePackChunkRequest(io::ByteBuffer& buffer) {
    ResourcePackChunkRequest request;
    request.packKey = readString(buffer, 100);
    request.index = readIntLE(buffer);
    if (buffer.failed() || request.index < 0) {
        return std::nullopt;
    }
    return request;
}

std::vector<const BedrockResourcePack*> BedrockPackDownload::request(const BedrockResourcePackOffer& offer,
                                                                     const std::span<const std::string> keys) {
    std::vector<const BedrockResourcePack*> wanted;
    for (const std::string& key : keys) {
        const auto found = std::ranges::find_if(offer.packs, [&key](const auto& pack) {
            // Clients name a pack with its version, and some with the bare id.
            return pack->key() == key || pack->id.toString() == key;
        });
        const bool known = found == offer.packs.end() || std::ranges::any_of(pending_, [&found](const Pending& one) {
                               return one.pack == found->get();
                           });
        if (known) {
            continue;
        }
        pending_.push_back(Pending{.pack = found->get(), .sent = std::vector<bool>((*found)->chunkCount())});
        wanted.push_back(found->get());
    }
    return wanted;
}

std::optional<BedrockPackDownload::Chunk> BedrockPackDownload::take(const ResourcePackChunkRequest& request) {
    for (Pending& pending : pending_) {
        if (pending.pack->key() != request.packKey && pending.pack->id.toString() != request.packKey) {
            continue;
        }
        const auto index = static_cast<std::size_t>(request.index);
        if (index >= pending.sent.size() || pending.sent[index]) {
            return std::nullopt;
        }
        pending.sent[index] = true;
        return Chunk{.pack = pending.pack, .index = index};
    }
    return std::nullopt;
}

} // namespace basalt::wire::bedrock
