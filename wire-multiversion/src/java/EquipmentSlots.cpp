#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/multiversion/java/EquipmentSlots.hpp>

#include <algorithm>
#include <vector>

namespace basalt::wire::multiversion::java {
namespace play = protocol::play;

void dropLaterSlots(play::SetEquipmentPacket& equipment, std::int32_t farEnd) {
    using Type = play::SetEquipmentPacket::SlotType;
    const bool hasChest = std::ranges::contains(equipment.slots, Type::Chest, &play::SetEquipmentPacket::Slot::type);
    if (farEnd < protocolVersions::kV1_20_5 && !hasChest) {
        for (play::SetEquipmentPacket::Slot& slot : equipment.slots) {
            if (slot.type == Type::Body) {
                slot.type = Type::Chest;
            }
        }
    }
    std::erase_if(equipment.slots, [farEnd](const play::SetEquipmentPacket::Slot& slot) {
        return (slot.type == Type::Body && farEnd < protocolVersions::kV1_20_5) ||
               (slot.type == Type::Saddle && farEnd < protocolVersions::kV1_21_5);
    });
}

} // namespace basalt::wire::multiversion::java
