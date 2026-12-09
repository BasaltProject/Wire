#pragma once

#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/protocol/play/SimplePackets.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace basalt::wire::multiversion::java {

/// parity: ClientboundExplodePacket of 26.3, the shape every translator below 26.4 works in.
struct Explode777 {
    static constexpr std::int32_t kId = 0x24;
    /// parity: Level.DEFAULT_EXPLOSION_BLOCK_PARTICLES.
    static constexpr float kPoofScaling = 0.5F;
    static constexpr float kSmokeScaling = 1.0F;

    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    float radius = 0.0F;
    std::int32_t blockCount = 0;
    std::optional<double> knockbackX;
    double knockbackY = 0.0;
    double knockbackZ = 0.0;
    std::int32_t particleId = 0;
    std::string sound;
    std::vector<protocol::play::ExplosionParticle> blockParticles;
    bool playSound = true;

    void write(io::ByteBuffer& buffer) const;
    /// Only the sound holder write emits is understood: a direct name, never a registry id.
    [[nodiscard]] static std::optional<Explode777> read(io::ByteBuffer& buffer);

    friend bool operator==(const Explode777&, const Explode777&) = default;
};

} // namespace basalt::wire::multiversion::java
