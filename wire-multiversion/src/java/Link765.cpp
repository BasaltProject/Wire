#include <basalt/wire/multiversion/java/ChatShapes.hpp>
#include <basalt/wire/multiversion/java/LegacyStacks.hpp>
#include <basalt/wire/multiversion/java/Link765.hpp>
#include <basalt/wire/multiversion/java/MerchantShapes.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>
#include <basalt/wire/protocol/configuration/ConfigurationPackets.hpp>
#include <basalt/wire/protocol/login/LoginPackets.hpp>
#include <basalt/wire/protocol/play/ChatPackets.hpp>
#include <basalt/wire/protocol/play/EntityPackets.hpp>
#include <basalt/wire/protocol/play/InventoryPackets.hpp>
#include <basalt/wire/protocol/play/ItemComponent.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace basalt::wire::multiversion::java {
namespace {

namespace play = protocol::play;

/// parity: ClientboundServerDataPacket, numbered as this server does.
constexpr std::int32_t kServerData = 89;

/// The distance flag, position, offsets, speed and count that sit before the particle from 1.20.5.
constexpr std::size_t kParticleHeadBytes = 1 + 3 * sizeof(double) + 4 * sizeof(float) + sizeof(std::int32_t);
using protocol::ProtocolState;

constexpr std::int32_t kContinues = 0x80;

/// Up to 1.20.4 the armour a trim material overrides is named without its namespace.
void unnamespaceTrimArmour(MutablePacket& packet) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    auto data = protocol::configuration::RegistryDataPacket::read(input);
    if (!data.has_value() || data->registryId != "minecraft:trim_material") {
        return;
    }
    for (protocol::configuration::RegistryEntry& entry : data->entries) {
        nbt::NbtCompound* material = entry.value ? entry.value->get<nbt::NbtCompound>() : nullptr;
        const nbt::NbtCompound* overrides =
            material != nullptr ? material->getCompound("override_armor_materials") : nullptr;
        if (overrides == nullptr) {
            continue;
        }
        nbt::NbtCompound plain;
        for (std::size_t i = 0; i < overrides->size(); ++i) {
            const std::string& name = overrides->names()[i];
            plain.set(name.substr(name.find(':') + 1), overrides->values()[i]);
        }
        material->set("override_armor_materials", nbt::NbtTag::ofCompound(std::move(plain)));
    }
    io::ByteBuffer output;
    data->write(output);
    packet.body = output.toVector();
}

/// Up to 1.20.4 the bounds of a uniform light level hang under `value`.
void wrapUniformLight(MutablePacket& packet) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    auto data = protocol::configuration::RegistryDataPacket::read(input);
    if (!data.has_value() || data->registryId != "minecraft:dimension_type") {
        return;
    }
    for (protocol::configuration::RegistryEntry& entry : data->entries) {
        nbt::NbtCompound* dimension = entry.value ? entry.value->get<nbt::NbtCompound>() : nullptr;
        nbt::NbtTag* light = dimension != nullptr ? dimension->find("monster_spawn_light_level") : nullptr;
        nbt::NbtCompound* provider = light != nullptr ? light->get<nbt::NbtCompound>() : nullptr;
        if (provider == nullptr || !provider->contains("min_inclusive")) {
            continue;
        }
        nbt::NbtCompound range;
        range.putInt("min_inclusive", provider->getInt("min_inclusive", 0));
        range.putInt("max_inclusive", provider->getInt("max_inclusive", 7));
        provider->remove("min_inclusive");
        provider->remove("max_inclusive");
        provider->set("value", nbt::NbtTag::ofCompound(std::move(range)));
    }
    io::ByteBuffer output;
    data->write(output);
    packet.body = output.toVector();
}

} // namespace

bool Link765::clientbound(ProtocolState state, MutablePacket& packet) {
    if (state == ProtocolState::Login && packet.nativeId() == protocol::login::LoginFinishedPacket::kId) {
        // The strict-errors flag the 1.20.5 link appended is not there yet in 1.20.4.
        if (!packet.body.empty()) {
            packet.body.pop_back();
        }
        return true;
    }
    if (state == ProtocolState::Configuration &&
        packet.nativeId() == protocol::configuration::RegistryDataPacket::kId) {
        unnamespaceTrimArmour(packet);
        wrapUniformLight(packet);
    }
    if (state != ProtocolState::Play) {
        return true;
    }
    switch (packet.nativeId()) {
    case play::PlayerChatPacket::kId:
    case play::DisguisedChatPacket::kId:
        chatShapes::chatTypeAsIndex(packet);
        break;
    case play::LevelParticlesPacket::kId: {
        // Before 1.20.5 the particle came first and its options last.
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const std::span<const std::uint8_t> head = input.readSpan(kParticleHeadBytes);
        const std::int32_t type = protocol::varInt::read(input);
        if (input.failed()) {
            return false;
        }
        io::ByteBuffer output;
        protocol::varInt::write(output, type);
        output.writeBytes(head);
        output.writeBytes(input.readable());
        packet.body = output.toVector();
        break;
    }
    case kServerData:
        // 1.20.5 moved whether chat must be signed from here into the login.
        packet.body.push_back(0);
        break;
    case play::UpdateMobEffectPacket::kId:
        // 1.20.5 made the amplifier a varint and dropped the factor data that followed the flags.
        rewrite(packet, [](io::ByteBuffer& input, io::ByteBuffer& output) {
            protocol::varInt::write(output, protocol::varInt::read(input));
            protocol::varInt::write(output, protocol::varInt::read(input));
            output.writeByte(static_cast<std::uint8_t>(protocol::varInt::read(input)));
            protocol::varInt::write(output, protocol::varInt::read(input));
            output.writeByte(input.readByte());
            protocol::writeBoolean(output, false);
        });
        break;
    case play::UpdateAttributesPacket::kId:
        nameAttributes(packet);
        break;
    case play::ContainerSetSlotPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const std::uint8_t container = input.readByte();
        const std::int32_t stateId = protocol::varInt::read(input);
        const std::int16_t slot = input.readShort();
        const std::optional<play::WireItemStack> item = play::WireItemStack::read(input);
        encode(packet, [&](io::ByteBuffer& output) {
            output.writeByte(container);
            protocol::varInt::write(output, stateId);
            output.writeShort(slot);
            legacyStacks::write(output, item, older());
        });
        break;
    }
    case play::ContainerSetContentPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const std::uint8_t container = input.readByte();
        const std::int32_t stateId = protocol::varInt::read(input);
        const std::int32_t count = protocol::varInt::read(input);
        std::vector<std::optional<play::WireItemStack>> items;
        items.reserve(std::min(static_cast<std::size_t>(count < 0 ? 0 : count), input.readableBytes()));
        for (std::int32_t i = 0; i < count && !input.failed(); ++i) {
            items.push_back(play::WireItemStack::read(input));
        }
        const std::optional<play::WireItemStack> carried = play::WireItemStack::read(input);
        encode(packet, [&](io::ByteBuffer& output) {
            output.writeByte(container);
            protocol::varInt::write(output, stateId);
            protocol::varInt::write(output, static_cast<std::int32_t>(items.size()));
            for (const std::optional<play::WireItemStack>& item : items) {
                legacyStacks::write(output, item, older());
            }
            legacyStacks::write(output, carried, older());
        });
        break;
    }
    case play::MerchantOffersPacket::kId:
        merchantShapes::toFlaggedStacks(packet, older());
        break;
    case play::SetEquipmentPacket::kId: {
        const auto equipment = decode(packet, [](io::ByteBuffer& in) { return play::SetEquipmentPacket::read(in); });
        if (!equipment.has_value()) {
            return true;
        }
        encode(packet, [&](io::ByteBuffer& output) {
            protocol::varInt::write(output, equipment->entityId);
            for (std::size_t index = 0; index < equipment->slots.size(); ++index) {
                const play::SetEquipmentPacket::Slot& slot = equipment->slots[index];
                const auto marker = static_cast<std::int32_t>(slot.type);
                const bool last = index + 1 == equipment->slots.size();
                output.writeByte(static_cast<std::uint8_t>(last ? marker : marker | kContinues));
                legacyStacks::write(output, slot.stack, older());
            }
        });
        break;
    }
    default:
        break;
    }
    return true;
}

bool Link765::serverbound(ProtocolState state, MutablePacket& packet) {
    if (state == ProtocolState::Play) {
        chatShapes::to1_20_5(packet);
    }
    if (state != ProtocolState::Play || packet.nativeId() != play::ServerboundSetCreativeModeSlotPacket::kId) {
        return true;
    }
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int16_t slot = input.readShort();
    if (input.readByte() == 0) {
        encode(packet, [&](io::ByteBuffer& output) {
            output.writeShort(slot);
            protocol::varInt::write(output, 0);
        });
        return true;
    }
    const std::int32_t itemId = protocol::varInt::read(input);
    const std::int32_t count = input.readByte();
    const nbt::NbtTag tag = protocol::readAnonymousNbt(input);
    const auto* compound = tag.get<nbt::NbtCompound>();
    const bool tagged = compound != nullptr && !compound->empty();
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeShort(slot);
        protocol::varInt::write(output, count);
        protocol::varInt::write(output, itemId);
        protocol::varInt::write(output, tagged ? 1 : 0);
        protocol::varInt::write(output, 0);
        if (tagged) {
            // The whole tag rides as custom data, in the delimited shape the native packet reads.
            io::ByteBuffer payload;
            protocol::writeAnonymousNbt(payload, tag);
            protocol::varInt::write(output, play::dataComponent::kCustomData);
            protocol::varInt::write(output, static_cast<std::int32_t>(payload.readableBytes()));
            output.writeBytes(payload.readable());
        }
    });
    return true;
}

void Link765::nameAttributes(MutablePacket& packet) const {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int32_t entityId = protocol::varInt::read(input);

    struct Modifier {
        common::Uuid uuid;
        double amount = 0.0;
        std::uint8_t operation = 0;
    };

    struct Attribute {
        std::string name;
        double base = 0.0;
        std::vector<Modifier> modifiers;
    };

    std::vector<Attribute> named;
    const std::int32_t count = protocol::varInt::read(input);
    for (std::int32_t i = 0; i < count && !input.failed(); ++i) {
        const std::int32_t id = protocol::varInt::read(input);
        Attribute attribute;
        attribute.base = input.readDouble();
        const std::int32_t modifiers = protocol::varInt::read(input);
        for (std::int32_t j = 0; j < modifiers && !input.failed(); ++j) {
            Modifier modifier;
            modifier.uuid = protocol::readUuid(input);
            modifier.amount = input.readDouble();
            modifier.operation = input.readByte();
            attribute.modifiers.push_back(modifier);
        }
        const std::string_view name = target_->attributeNames().name(id);
        if (name.empty()) {
            continue;
        }
        attribute.name = name;
        named.push_back(std::move(attribute));
    }
    if (input.failed()) {
        return;
    }
    encode(packet, [&](io::ByteBuffer& output) {
        protocol::varInt::write(output, entityId);
        protocol::varInt::write(output, static_cast<std::int32_t>(named.size()));
        for (const Attribute& attribute : named) {
            protocol::writeString(output, attribute.name);
            output.writeDouble(attribute.base);
            protocol::varInt::write(output, static_cast<std::int32_t>(attribute.modifiers.size()));
            for (const Modifier& modifier : attribute.modifiers) {
                protocol::writeUuid(output, modifier.uuid);
                output.writeDouble(modifier.amount);
                output.writeByte(modifier.operation);
            }
        }
    });
}

} // namespace basalt::wire::multiversion::java
