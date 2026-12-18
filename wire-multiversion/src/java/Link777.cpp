#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/multiversion/java/ClickItems.hpp>
#include <basalt/wire/multiversion/java/Commands777.hpp>
#include <basalt/wire/multiversion/java/EntityDataRewriter.hpp>
#include <basalt/wire/multiversion/java/Explode777.hpp>
#include <basalt/wire/multiversion/java/GameRules.hpp>
#include <basalt/wire/multiversion/java/Link777.hpp>
#include <basalt/wire/multiversion/java/LoginFields.hpp>
#include <basalt/wire/multiversion/java/NativeParticles.hpp>
#include <basalt/wire/multiversion/java/OlderCommands.hpp>
#include <basalt/wire/multiversion/java/Tables777.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>
#include <basalt/wire/protocol/configuration/ConfigurationPackets.hpp>
#include <basalt/wire/protocol/login/LoginPackets.hpp>
#include <basalt/wire/protocol/play/BorderPackets.hpp>
#include <basalt/wire/protocol/play/CommandPackets.hpp>
#include <basalt/wire/protocol/play/EntityData.hpp>
#include <basalt/wire/protocol/play/EntityPackets.hpp>
#include <basalt/wire/protocol/play/InventoryPackets.hpp>
#include <basalt/wire/protocol/play/PlayPackets.hpp>
#include <basalt/wire/protocol/play/PlayerStatePackets.hpp>
#include <basalt/wire/protocol/play/SimplePackets.hpp>
#include <basalt/wire/protocol/play/WorldPackets.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace basalt::wire::multiversion::java {
namespace {

namespace play = protocol::play;
namespace configuration = protocol::configuration;
using protocol::ProtocolState;
using Component = play::ItemComponent;
using Shape = play::ParticleOptionShape;

constexpr std::int32_t kConfigurationTransfer = 11;
constexpr std::int32_t kMoveEntityPos = 55;
constexpr std::int32_t kMoveEntityPosRot = 56;

constexpr std::int32_t kTooltipDisplay = 18;
constexpr std::int32_t kConsumable = 24;
constexpr std::int32_t kEquippable = 32;

/// 26.3 has no way to say a sound is absent, so an absent one is this.
constexpr std::string_view kSilence = "minecraft:intentionally_empty";
/// minecraft:explosion, the particle a 26.3 client is shown for an explosion that now has none.
constexpr std::int32_t kExplosionParticle = 30;

/// parity: ClientboundLevelParticlesPacket's two types that gained a float in 26.4, as this build numbers them.
constexpr std::int32_t kCurrentDown = 83;
constexpr std::int32_t kBubbleColumnUp = 84;

void copyString(io::ByteBuffer& input, io::ByteBuffer& output) {
    protocol::writeString(output, protocol::readString(input));
}

bool copyBoolean(io::ByteBuffer& input, io::ByteBuffer& output) {
    const bool value = protocol::readBoolean(input);
    protocol::writeBoolean(output, value);
    return value;
}

void copyVarInt(io::ByteBuffer& input, io::ByteBuffer& output) {
    protocol::varInt::write(output, protocol::varInt::read(input));
}

void copySoundHolder(io::ByteBuffer& input, io::ByteBuffer& output) {
    const std::int32_t id = protocol::varInt::read(input);
    protocol::varInt::write(output, id);
    if (id == 0) {
        copyString(input, output);
        if (copyBoolean(input, output)) {
            output.writeBytes(input.readSpan(4));
        }
    }
}

void reshapeSound(io::ByteBuffer& input, io::ByteBuffer& output, bool newer) {
    if (newer) {
        protocol::writeBoolean(output, true);
        copySoundHolder(input, output);
    } else if (protocol::readBoolean(input)) {
        copySoundHolder(input, output);
    } else {
        protocol::varInt::write(output, 0);
        protocol::writeString(output, std::string{kSilence});
        protocol::writeBoolean(output, false);
    }
}

/// A component already renumbered for the far side, in that side's shape.
std::optional<Component> reshaped(const Component& component, std::int32_t nativeId, const ComposedTables& tables,
                                  bool newer) {
    if (nativeId != kTooltipDisplay && nativeId != kConsumable && nativeId != kEquippable) {
        return component;
    }
    io::ByteBuffer input;
    component.writePayload(input);
    io::ByteBuffer output;
    if (nativeId == kTooltipDisplay) {
        if (newer) {
            protocol::writeBoolean(output, false);
        } else {
            static_cast<void>(protocol::readBoolean(input));
        }
        copyBoolean(input, output);
        std::vector<std::int32_t> hidden;
        const std::int32_t count = protocol::readCollectionSize(input);
        for (std::int32_t i = 0; i < count && !input.failed(); ++i) {
            const std::int32_t id = tables.dataComponentType.map(protocol::varInt::read(input));
            if (id != IdMap::kNone) {
                hidden.push_back(id);
            }
        }
        protocol::varInt::write(output, static_cast<std::int32_t>(hidden.size()));
        for (const std::int32_t id : hidden) {
            protocol::varInt::write(output, id);
        }
    } else if (nativeId == kConsumable) {
        output.writeBytes(input.readSpan(4));
        copyVarInt(input, output);
        reshapeSound(input, output, newer);
        output.writeBytes(input.readable());
        input.skip(input.readableBytes());
    } else {
        copyVarInt(input, output);
        reshapeSound(input, output, newer);
        for (int name = 0; name < 2; ++name) {
            if (copyBoolean(input, output)) {
                copyString(input, output);
            }
        }
        if (copyBoolean(input, output)) {
            const std::int32_t size = protocol::varInt::read(input);
            protocol::varInt::write(output, size);
            if (size == 0) {
                copyString(input, output);
            }
            for (std::int32_t i = 1; i < size && !input.failed(); ++i) {
                copyVarInt(input, output);
            }
        }
        for (int flag = 0; flag < 5; ++flag) {
            copyBoolean(input, output);
        }
        reshapeSound(input, output, newer);
    }
    if (input.failed() || input.readableBytes() != 0) {
        return std::nullopt;
    }
    return Component{component.id(), Component::Raw{output.toVector()}};
}

/// The block state or item a particle's options name, renumbered.
void renumberOptions(std::optional<play::ParticleOptions>& options, const ComposedTables& tables) {
    if (!options) {
        return;
    }
    if (const auto* state = options->as<play::ParticleOptions::BlockState>()) {
        const std::int32_t mapped = tables.blockStates.map(state->stateId);
        options = play::ParticleOptions{play::ParticleOptions::BlockState{mapped == IdMap::kNone ? 0 : mapped}};
    } else if (const auto* item = options->as<play::ParticleOptions::Item>()) {
        auto moved = *item;
        const std::int32_t mapped = tables.item.map(item->itemId);
        moved.itemId = mapped == IdMap::kNone ? 0 : mapped;
        moved.components.clear();
        options = play::ParticleOptions{std::move(moved)};
    }
}

bool renumberParticle(play::SetEntityDataPacket::ParticleValue& particle, const ComposedTables& tables) {
    particle.particleId = tables.particleType.map(particle.particleId);
    renumberOptions(particle.options, tables);
    return particle.particleId != IdMap::kNone;
}

constexpr std::int32_t kZombieVillagerType = 159;
constexpr std::int32_t kFrostbiteType = 57;
/// Clients see a frostbite as a stray, which has nothing past the fields every mob carries.
constexpr std::uint8_t kLastMobIndex = 15;
constexpr std::array<std::int32_t, 4> kFrostbiteConvertingTypes = {156, 69, 39, 160};
constexpr std::uint8_t kFrostbiteConversionIndex = 19;

// parity: 26.4 added Zombie.DATA_FROSTBITE_CONVERSION_ID at 19, which moves the zombie villager's own fields up by one.
void dropFrostbiteConversion(play::SetEntityDataPacket& data, bool zombieVillager) {
    std::erase_if(data.entries, [&](const play::SetEntityDataPacket::Entry& entry) {
        return entry.index == kFrostbiteConversionIndex;
    });
    if (zombieVillager) {
        for (play::SetEntityDataPacket::Entry& entry : data.entries) {
            if (entry.index > kFrostbiteConversionIndex) {
                --entry.index;
            }
        }
    }
}

template <typename Stack, typename State>
void entityData(MutablePacket& packet, const ComposedTables& tables, Shape (*shapes)(std::int32_t), Stack&& stack,
                State&& blockState, const std::unordered_map<std::int32_t, std::int32_t>* kinds = nullptr) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    auto data = EntityDataRewriter::read(input, shapes);
    if (!data) {
        return;
    }
    if (kinds != nullptr) {
        if (const auto kind = kinds->find(data->entityId); kind != kinds->end()) {
            if (kind->second == kFrostbiteType) {
                std::erase_if(data->entries, [](const auto& entry) { return entry.index > kLastMobIndex; });
            } else if (kind->second == kZombieVillagerType) {
                dropFrostbiteConversion(*data, true);
            } else if (std::ranges::find(kFrostbiteConvertingTypes, kind->second) != kFrostbiteConvertingTypes.end()) {
                dropFrostbiteConversion(*data, false);
            }
        }
    }
    for (play::SetEntityDataPacket::Entry& entry : data->entries) {
        if (auto* item = std::get_if<play::SetEntityDataPacket::ItemValue>(&entry.value)) {
            item->stack = stack(item->stack);
        } else if (auto* one = std::get_if<play::SetEntityDataPacket::ParticleValue>(&entry.value)) {
            static_cast<void>(renumberParticle(*one, tables));
        } else if (auto* many = std::get_if<play::SetEntityDataPacket::ParticlesValue>(&entry.value)) {
            std::erase_if(many->particles, [&](auto& each) { return !renumberParticle(each, tables); });
        } else if (auto* raw = std::get_if<play::SetEntityDataPacket::RawValue>(&entry.value);
                   raw != nullptr && EntityDataRewriter::isBlockState(raw->serializer)) {
            io::ByteBuffer state = io::ByteBuffer::wrap(raw->bytes);
            io::ByteBuffer moved;
            protocol::varInt::write(moved, blockState(protocol::varInt::read(state)));
            raw->bytes = moved.toVector();
        }
    }
    io::ByteBuffer output;
    data->write(output);
    packet.body = output.toVector();
}

void positionSync(MutablePacket& packet, bool newer) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    io::ByteBuffer output;
    copyVarInt(input, output);
    const std::int32_t path = protocol::varInt::read(input);
    protocol::varInt::write(output, path);
    if (path == 0) {
        output.writeBytes(input.readSpan(3 * 8));
    } else {
        const std::int32_t steps = protocol::readCollectionSize(input, 25);
        protocol::varInt::write(output, steps);
        for (std::int32_t i = 0; i < steps && !input.failed(); ++i) {
            output.writeBytes(input.readSpan(3 * 8));
            copyVarInt(input, output);
        }
        if (newer) {
            protocol::writeBoolean(output, false);
        } else {
            static_cast<void>(protocol::readBoolean(input));
        }
    }
    const float yaw = input.readFloat();
    output.writeFloat(yaw);
    output.writeFloat(input.readFloat());
    if (newer) {
        output.writeFloat(yaw);
    } else {
        static_cast<void>(input.readFloat());
    }
    output.writeBytes(input.readable());
    if (!input.failed()) {
        packet.body = output.toVector();
    }
}

void moveEntity(MutablePacket& packet, bool newer) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    io::ByteBuffer output;
    copyVarInt(input, output);
    const std::int32_t properties = protocol::varInt::read(input);
    protocol::varInt::write(output, properties);
    if ((properties >> 1) == 0) {
        return;
    }
    if (newer) {
        protocol::writeBoolean(output, false);
    } else {
        static_cast<void>(protocol::readBoolean(input));
    }
    output.writeBytes(input.readable());
    if (!input.failed()) {
        packet.body = output.toVector();
    }
}

/// parity: CommonPlayerSpawnInfo, which lost the seed and the debug flag in 26.4.
void joinOrRespawn(MutablePacket& packet, bool join, bool newer) {
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    io::ByteBuffer output;
    if (join) {
        const LoginFields login = LoginFields::read(input, true, true, true, newer);
        login.write(output, true, true, true, !newer);
    } else {
        const LoginFields::SpawnFields spawn = LoginFields::SpawnFields::read(input, true, true, newer);
        spawn.write(output, true, true, !newer);
        output.writeByte(input.readByte());
    }
    if (!input.failed()) {
        packet.body = output.toVector();
    }
}

} // namespace

Step26_3::Step26_3(const SubstitutionLabels* labels, std::int32_t client)
    : client_(client), tables_(std::array{std::cref(tables777())}),
      content_(tables_, labels, protocolVersions::kV26_3, {protocolVersions::kV26_3}) {
    content_.reshape([this](const Component& component, std::int32_t sourceId) {
        return reshaped(component, sourceId, tables_, false);
    });
    content_.reshapeBiomes(ChunkRewriter::Biomes::BlocksToCells);
}

bool Step26_3::clientbound(ProtocolState state, MutablePacket& packet) {
    const std::int32_t id = packet.nativeId();
    if (state == ProtocolState::Login) {
        if (id == protocol::login::LoginFinishedPacket::kId && !packet.body.empty()) {
            packet.body.pop_back();
        }
        return true;
    }
    if (state == ProtocolState::Configuration) {
        if (id == play::CommandsPacket::kConfigurationId) {
            return false;
        }
        if (id == kConfigurationTransfer) {
            io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
            io::ByteBuffer output;
            copyString(input, output);
            copyVarInt(input, output);
            packet.body = output.toVector();
            return true;
        }
        return content_.clientbound(state, packet);
    }
    if (state != ProtocolState::Play) {
        return true;
    }
    switch (id) {
    case play::CommandsPacket::kId:
        if (client_ == protocolVersions::kV26_3) {
            io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
            if (const auto commands = play::CommandsPacket::read(input)) {
                packet.body = olderCommands::write(*commands, client_, [](const std::string&) { return false; });
            }
        }
        return true;
    case play::GameEventPacket::kId:
        return true;
    case play::AddEntityMotionPacket::kId: {
        // 26.3 can only set a velocity, so the impulse becomes the velocity.
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const auto motion = play::AddEntityMotionPacket::read(input);
        if (!motion) {
            return false;
        }
        io::ByteBuffer output;
        play::SetEntityMotionPacket{motion->entityId, motion->x, motion->y, motion->z}.write(output);
        packet.body = output.toVector();
        packet.id = play::SetEntityMotionPacket::kId;
        packet.becomes(play::SetEntityMotionPacket::kId);
        return true;
    }
    case play::ExplodePacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const auto explode = play::ExplodePacket::read(input);
        if (!explode) {
            return false;
        }
        Explode777 older{.x = explode->x,
                         .y = explode->y,
                         .z = explode->z,
                         .radius = explode->radius,
                         .blockCount = explode->blockCount};
        older.particleId = explode->particleId ? tables_.particleType.map(*explode->particleId) : kExplosionParticle;
        older.sound = explode->sound.value_or(std::string{kSilence});
        older.playSound = explode->sound.has_value();
        for (play::ExplosionParticle particle : explode->blockParticles) {
            particle.particleId = tables_.particleType.map(particle.particleId);
            if (particle.particleId != IdMap::kNone) {
                older.blockParticles.push_back(particle);
            }
        }
        io::ByteBuffer output;
        older.write(output);
        packet.body = output.toVector();
        return true;
    }
    case play::EntityPositionSyncPacket::kId:
        positionSync(packet, false);
        return true;
    case kMoveEntityPos:
    case kMoveEntityPosRot:
        moveEntity(packet, false);
        return true;
    case play::LoginPlayPacket::kId:
        static_cast<void>(content_.clientbound(state, packet));
        joinOrRespawn(packet, true, false);
        return true;
    case play::RespawnPacket::kId:
        joinOrRespawn(packet, false, false);
        return true;
    case play::TransferPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        io::ByteBuffer output;
        copyString(input, output);
        copyVarInt(input, output);
        packet.body = output.toVector();
        return true;
    }
    case play::LevelParticlesPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const std::int32_t type = protocol::varInt::read(input);
        const std::int32_t mapped = tables_.particleType.map(type);
        if (input.failed() || mapped == IdMap::kNone) {
            return false;
        }
        std::optional<play::ParticleOptions> options;
        const Shape shape = nativeParticles::shape26_4(type);
        if (shape != Shape::None) {
            options = play::ParticleOptions::read(input, shape);
            if (type == kCurrentDown || type == kBubbleColumnUp) {
                options.reset();
            }
            renumberOptions(options, tables_);
        }
        io::ByteBuffer output;
        protocol::varInt::write(output, mapped);
        if (options) {
            options->write(output);
        }
        output.writeBytes(input.readable());
        packet.body = output.toVector();
        return true;
    }
    case play::SpawnEntityPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        if (const auto spawned = play::SpawnEntityPacket::read(input)) {
            const std::int32_t type = spawned->entityType;
            if (type == kZombieVillagerType || type == kFrostbiteType ||
                std::ranges::find(kFrostbiteConvertingTypes, type) != kFrostbiteConvertingTypes.end()) {
                kinds_[spawned->entityId] = type;
            } else {
                kinds_.erase(spawned->entityId);
            }
        }
        return content_.clientbound(state, packet);
    }
    case play::RemoveEntitiesPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        if (const auto gone = play::RemoveEntitiesPacket::read(input)) {
            for (const std::int32_t removed : gone->entityIds) {
                kinds_.erase(removed);
            }
        }
        return content_.clientbound(state, packet);
    }
    case play::SetEntityDataPacket::kId:
        entityData(
            packet, tables_, &nativeParticles::shape26_4, [this](const auto& held) { return content_.stack(held); },
            [this](std::int32_t block) { return content_.blockState(block); }, &kinds_);
        return true;
    default:
        return content_.clientbound(state, packet);
    }
}

bool Step26_3::serverbound(ProtocolState state, MutablePacket& packet) {
    if (state != ProtocolState::Play) {
        return true;
    }
    if (packet.nativeId() == gameRules::kSetGameRuleId) {
        auto body = gameRules::numbered(packet.body);
        if (body.has_value()) {
            packet.body = *std::move(body);
        }
        return body.has_value();
    }
    if (packet.nativeId() == play::ServerboundContainerClickPacket::kId) {
        return renumberClickItems(packet.body, tables_.item, &tables_.dataComponentType);
    }
    if (packet.nativeId() != play::ServerboundSetCreativeModeSlotPacket::kId) {
        return true;
    }
    std::optional<play::ServerboundSetCreativeModeSlotPacket> creative;
    {
        const play::ComponentLayoutScope older{true};
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        creative = play::ServerboundSetCreativeModeSlotPacket::read(input);
    }
    if (!creative) {
        return false;
    }
    if (creative->item && creative->item->count > 0) {
        play::WireItemStack& item = *creative->item;
        item.itemId = tables_.item.unmap(item.itemId);
        if (item.itemId == IdMap::kNone) {
            return false;
        }
        const VersionTables up = invertedTables(tables777(), protocolVersions::kNative);
        const ComposedTables upward{std::array{std::cref(up)}};
        std::vector<Component> components;
        for (const Component& component : item.components) {
            const std::int32_t native = upward.dataComponentType.map(component.id());
            if (const auto moved = reshaped(component, native, upward, true); moved && native != IdMap::kNone) {
                io::ByteBuffer payload;
                moved->writePayload(payload);
                components.emplace_back(native, Component::Raw{payload.toVector()});
            }
        }
        item.components = std::move(components);
        for (std::int32_t& removed : item.removedComponents) {
            removed = upward.dataComponentType.map(removed);
        }
    }
    io::ByteBuffer output;
    creative->write(output);
    packet.body = output.toVector();
    return true;
}

Step26_4::Step26_4()
    : up_(invertedTables(tables777(), protocolVersions::kNative)), tables_(std::array{std::cref(up_)}),
      content_(tables_, nullptr, protocolVersions::kV26_3, {}) {
    content_.reshape([this](const Component& component, std::int32_t sourceId) {
        return reshaped(component, sourceId, tables_, true);
    });
    content_.reshapeBiomes(ChunkRewriter::Biomes::CellsToBlocks);
}

bool Step26_4::clientbound(ProtocolState state, MutablePacket& packet) {
    // Nothing renumbered these: the id is what says which packet this is.
    const std::int32_t id = packet.id;
    packet.becomes(id);
    if (state == ProtocolState::Login) {
        if (id == protocol::login::LoginFinishedPacket::kId) {
            packet.body.push_back(0);
        }
        return true;
    }
    if (state == ProtocolState::Configuration) {
        if (id == kConfigurationTransfer) {
            packet.body.push_back(0);
            return true;
        }
        return content_.clientbound(state, packet);
    }
    if (state != ProtocolState::Play) {
        return true;
    }
    const play::ComponentLayoutScope older{true};
    switch (id) {
    case play::CommandsPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        if (const auto commands = commands777::CommandsPacket::read(input)) {
            io::ByteBuffer output;
            olderCommands::from26_3(*commands).write(output);
            packet.body = output.toVector();
        }
        return true;
    }
    case play::GameEventPacket::kId:
        return true;
    case play::ExplodePacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const auto explode = Explode777::read(input);
        if (!explode) {
            return false;
        }
        play::ExplodePacket newer{.x = explode->x,
                                  .y = explode->y,
                                  .z = explode->z,
                                  .radius = explode->radius,
                                  .blockCount = explode->blockCount};
        if (const std::int32_t particle = tables_.particleType.map(explode->particleId); particle != IdMap::kNone) {
            newer.particleId = particle;
        }
        if (explode->playSound) {
            newer.sound = explode->sound;
        }
        for (play::ExplosionParticle particle : explode->blockParticles) {
            particle.particleId = tables_.particleType.map(particle.particleId);
            if (particle.particleId != IdMap::kNone) {
                newer.blockParticles.push_back(particle);
            }
        }
        io::ByteBuffer output;
        newer.write(output);
        packet.body = output.toVector();
        if (explode->knockbackX && player_ >= 0) {
            io::ByteBuffer motion;
            play::AddEntityMotionPacket{player_, *explode->knockbackX, explode->knockbackY, explode->knockbackZ}.write(
                motion);
            packet.extras.emplace_back(play::AddEntityMotionPacket::kId, motion.toVector());
        }
        return true;
    }
    case play::EntityPositionSyncPacket::kId:
        positionSync(packet, true);
        return true;
    case kMoveEntityPos:
    case kMoveEntityPosRot:
        moveEntity(packet, true);
        return true;
    case play::LoginPlayPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        player_ = input.readInt();
        joinOrRespawn(packet, true, true);
        return true;
    }
    case play::RespawnPacket::kId:
        joinOrRespawn(packet, false, true);
        return true;
    case play::TransferPacket::kId:
        packet.body.push_back(0);
        return true;
    case play::LevelParticlesPacket::kId: {
        io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
        const std::int32_t type = protocol::varInt::read(input);
        const std::int32_t mapped = tables_.particleType.map(type);
        if (input.failed() || mapped == IdMap::kNone) {
            return false;
        }
        std::optional<play::ParticleOptions> options;
        if (const Shape shape = nativeParticles::shapeOf(type); shape != Shape::None) {
            options = play::ParticleOptions::read(input, shape);
            renumberOptions(options, tables_);
        } else if (mapped == kCurrentDown || mapped == kBubbleColumnUp) {
            options = play::ParticleOptions{play::ParticleOptions::Number{0.0F}};
        }
        io::ByteBuffer output;
        protocol::varInt::write(output, mapped);
        if (options) {
            options->write(output);
        }
        output.writeBytes(input.readable());
        packet.body = output.toVector();
        return true;
    }
    case play::SetEntityDataPacket::kId:
        entityData(
            packet, tables_, &nativeParticles::shapeOf, [this](const auto& held) { return content_.stack(held); },
            [this](std::int32_t block) { return content_.blockState(block); });
        return true;
    default:
        return content_.clientbound(state, packet);
    }
}

bool Step26_4::serverbound(ProtocolState state, MutablePacket& packet) {
    packet.becomes(packet.id);
    if (state != ProtocolState::Play) {
        return !(state == ProtocolState::Login && packet.id == protocol::login::kOptionsAppliedId);
    }
    if (packet.id == gameRules::kSetGameRuleId) {
        auto body = gameRules::named(packet.body);
        if (!body.has_value()) {
            return false;
        }
        packet.body = *std::move(body);
    }
    // The client's ids are renumbered down to what a 26.3 server knows.
    return content_.serverbound(state, packet);
}

} // namespace basalt::wire::multiversion::java
