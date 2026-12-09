#pragma once

#include <basalt/wire/protocol/play/ParticleOptions.hpp>

#include <cstdint>

namespace basalt::wire::multiversion::java::nativeParticles {

/// What options follow a particle of this type, by this server's numbering.
[[nodiscard]] protocol::play::ParticleOptionShape shapeOf(std::int32_t nativeType);

/// The same by this build's numbering, for the step between 26.4 and 26.3.
[[nodiscard]] protocol::play::ParticleOptionShape shape26_4(std::int32_t type);

} // namespace basalt::wire::multiversion::java::nativeParticles
