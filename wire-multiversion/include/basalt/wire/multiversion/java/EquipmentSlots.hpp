#pragma once

#include <basalt/wire/protocol/play/EntityPackets.hpp>

#include <cstdint>

namespace basalt::wire::multiversion::java {

// parity: the body slot came with 1.20.5 and the saddle with 1.21.5; before, horse armour was worn on the chest.
void dropLaterSlots(protocol::play::SetEquipmentPacket& equipment, std::int32_t farEnd);

} // namespace basalt::wire::multiversion::java
