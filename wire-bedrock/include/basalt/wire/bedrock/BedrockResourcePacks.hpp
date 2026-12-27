#pragma once

#include <basalt/wire/common/Uuid.hpp>
#include <basalt/wire/io/ByteBuffer.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::bedrock {

inline constexpr std::size_t kResourcePackChunkSize = 128UL * 1024UL;

struct BedrockResourcePack {
    common::Uuid id;
    std::string version;
    std::vector<std::uint8_t> bytes;
    std::array<std::uint8_t, 32> sha256{};

    /// Fills the digest, which the client checks once every chunk has arrived.
    [[nodiscard]] static std::shared_ptr<const BedrockResourcePack> of(common::Uuid id, std::string version,
                                                                       std::vector<std::uint8_t> bytes);

    [[nodiscard]] std::string key() const { return id.toString() + "_" + version; }

    [[nodiscard]] std::size_t chunkCount() const noexcept {
        return (bytes.size() + kResourcePackChunkSize - 1) / kResourcePackChunkSize;
    }
};

/// Highest priority first; `required` turns a refusal into a disconnect by the client itself.
struct BedrockResourcePackOffer {
    std::vector<std::shared_ptr<const BedrockResourcePack>> packs;
    bool required = false;
};

void writeResourcePacksInfo(io::ByteBuffer& buffer, const BedrockResourcePackOffer& offer);

void writeResourcePackStack(io::ByteBuffer& buffer, const BedrockResourcePackOffer& offer,
                            std::string_view gameVersion);

void writeResourcePackDataInfo(io::ByteBuffer& buffer, const BedrockResourcePack& pack);

void writeResourcePackChunk(io::ByteBuffer& buffer, const BedrockResourcePack& pack, std::size_t index);

struct ResourcePackChunkRequest {
    std::string packKey;
    std::int32_t index = 0;
};

[[nodiscard]] std::optional<ResourcePackChunkRequest> readResourcePackChunkRequest(io::ByteBuffer& buffer);

/// Which of an offer's chunks a client may still ask for: each one exactly once, so it cannot amplify traffic.
class BedrockPackDownload {
public:
    struct Chunk {
        const BedrockResourcePack* pack = nullptr;
        std::size_t index = 0;
    };

    /// The packs named by a `SendPacks` answer that the offer holds, in the order named.
    [[nodiscard]] std::vector<const BedrockResourcePack*> request(const BedrockResourcePackOffer& offer,
                                                                  std::span<const std::string> keys);

    [[nodiscard]] std::optional<Chunk> take(const ResourcePackChunkRequest& request);

private:
    struct Pending {
        const BedrockResourcePack* pack = nullptr;
        std::vector<bool> sent;
    };

    std::vector<Pending> pending_;
};

} // namespace basalt::wire::bedrock
