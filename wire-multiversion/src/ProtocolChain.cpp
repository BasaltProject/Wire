#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/multiversion/ProtocolChain.hpp>
#include <basalt/wire/multiversion/java/RegistryMembers.hpp>
#include <basalt/wire/nbt/NbtTag.hpp>
#include <basalt/wire/protocol/configuration/ConfigurationPackets.hpp>
#include <basalt/wire/protocol/play/ItemComponent.hpp>

#include <algorithm>
#include <cstdint>
#include <tuple>

namespace basalt::wire::multiversion {
namespace {

using Carried = std::vector<std::pair<std::int32_t, std::vector<std::uint8_t>>>;

std::optional<nbt::NbtTag> withoutAttributes(const std::optional<nbt::NbtTag>& value,
                                             const RegistryRemovals& removals) {
    if (removals.attributes.empty() || !value) {
        return value;
    }
    const auto* element = value->get<nbt::NbtCompound>();
    if (element == nullptr) {
        return value;
    }
    const nbt::NbtCompound* attributes = element->getCompound("attributes");
    if (attributes == nullptr) {
        return value;
    }

    bool anyUnknown = false;
    for (const std::string& name : attributes->names()) {
        if (removals.attributes.contains(name)) {
            anyUnknown = true;
            break;
        }
    }
    if (!anyUnknown) {
        return value;
    }

    nbt::NbtCompound kept;
    for (std::size_t i = 0; i < attributes->size(); ++i) {
        if (!removals.attributes.contains(attributes->names()[i])) {
            kept.set(attributes->names()[i], attributes->values()[i]);
        }
    }
    nbt::NbtCompound rewritten = *element;
    rewritten.set("attributes", nbt::NbtTag::ofCompound(std::move(kept)));
    return nbt::NbtTag::ofCompound(std::move(rewritten));
}

[[nodiscard]] nbt::NbtTag withoutUnknownMembers(const nbt::NbtTag& value, const std::string& registryId,
                                                std::int32_t older, bool& changed) {
    const nbt::NbtCompound* element = value.get<nbt::NbtCompound>();
    if (element == nullptr) {
        return value;
    }

    nbt::NbtCompound kept;
    for (std::size_t index = 0; index < element->size(); ++index) {
        const std::string& name = element->names()[index];
        if (!java::versionHasMember(older, registryId, name)) {
            changed = true;
            continue;
        }
        const nbt::NbtTag& member = element->values()[index];
        const nbt::NbtCompound* inner = member.get<nbt::NbtCompound>();
        if (inner == nullptr) {
            kept.set(name, member);
            continue;
        }

        nbt::NbtCompound keptInner;
        for (std::size_t innerIndex = 0; innerIndex < inner->size(); ++innerIndex) {
            const std::string path = name + "." + inner->names()[innerIndex];
            if (!java::versionHasMember(older, registryId, path)) {
                changed = true;
                continue;
            }
            keptInner.set(inner->names()[innerIndex], inner->values()[innerIndex]);
        }
        kept.set(name, nbt::NbtTag::ofCompound(std::move(keptInner)));
    }
    return nbt::NbtTag::ofCompound(std::move(kept));
}

void stripUnknownMembers(protocol::ProtocolState state, MutablePacket& packet, const ProtocolLink& link) {
    if (state != protocol::ProtocolState::Configuration ||
        packet.nativeId() != protocol::configuration::RegistryDataPacket::kId) {
        return;
    }
    if (java::registryMembersOf(link.older()).empty()) {
        return;
    }

    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const auto data = protocol::configuration::RegistryDataPacket::read(input);
    if (!data) {
        return;
    }

    bool changed = false;
    protocol::configuration::RegistryDataPacket kept;
    kept.registryId = data->registryId;
    kept.entries.reserve(data->entries.size());
    for (const protocol::configuration::RegistryEntry& entry : data->entries) {
        if (!entry.value.has_value()) {
            kept.entries.push_back(entry);
            continue;
        }
        kept.entries.push_back(protocol::configuration::RegistryEntry{
            entry.key, withoutUnknownMembers(*entry.value, data->registryId, link.older(), changed)});
    }
    if (!changed) {
        return;
    }

    io::ByteBuffer output;
    kept.write(output);
    packet.body = output.toVector();
}

/// Takes out of a registry packet what this link's older side cannot read.
bool stripRegistry(protocol::ProtocolState state, MutablePacket& packet, const ProtocolLink& link) {
    if (state != protocol::ProtocolState::Configuration ||
        packet.nativeId() != protocol::configuration::RegistryDataPacket::kId) {
        return true;
    }
    const RegistryRemovals& removals = link.registryRemovals();
    if (removals.empty()) {
        return true;
    }

    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const auto data = protocol::configuration::RegistryDataPacket::read(input);
    if (!data) {
        return true;
    }
    if (removals.entries.contains(data->registryId + "/*")) {
        return false;
    }

    protocol::configuration::RegistryDataPacket kept;
    kept.registryId = data->registryId;
    kept.entries.reserve(data->entries.size());
    for (const protocol::configuration::RegistryEntry& entry : data->entries) {
        if (removals.entries.contains(data->registryId + "/" + entry.key)) {
            continue;
        }
        kept.entries.push_back(
            protocol::configuration::RegistryEntry{entry.key, withoutAttributes(entry.value, removals)});
    }

    if (kept.entries.size() == data->entries.size() && removals.attributes.empty()) {
        return true;
    }
    io::ByteBuffer output;
    kept.write(output);
    packet.body = output.toVector();
    return true;
}

void renumberCarried(Carried& carried, protocol::ProtocolState state, const ProtocolLink& link) {
    if (carried.empty()) {
        return;
    }
    std::size_t kept = 0;
    for (std::size_t index = 0; index < carried.size(); ++index) {
        const std::int32_t mapped = link.packets().toOlder(state, carried[index].first);
        if (mapped == PacketIdMap::kDropped) {
            continue;
        }
        carried[kept].first = mapped;
        if (kept != index) {
            carried[kept].second = std::move(carried[index].second);
        }
        ++kept;
    }
    carried.resize(kept);
}

} // namespace

void MutablePacket::reset(std::int32_t newId, std::int32_t newNativeId, std::vector<std::uint8_t> newBody) {
    id = newId;
    nativeId_ = newNativeId;
    body = std::move(newBody);
    idOverridden_ = false;
    spawn = Spawn::kObject;
    extras.clear();
    forwarded.clear();
    continued.clear();
}

bool MutablePacket::takeOverride() noexcept {
    if (!idOverridden_) {
        return false;
    }
    idOverridden_ = false;
    return true;
}

const RegistryRemovals& ProtocolLink::registryRemovals() const {
    static const RegistryRemovals none;
    return none;
}

std::size_t ProtocolChain::linksUpTo(std::int32_t version) const noexcept {
    std::size_t count = 0;
    while (count < links_.size() && links_[count].get().older() <= version) {
        ++count;
    }
    return count;
}

void ProtocolChain::clientbound(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                                const Emit& emit) const {
    clientboundFrom(0, state, id, body, emit);
}

void ProtocolChain::clientboundFrom(std::size_t first, protocol::ProtocolState state, std::int32_t id,
                                    std::span<const std::uint8_t> body, const Emit& emit) const {
    using protocol::play::ComponentLayoutScope;
    if (edge_ == nullptr || first != 0) {
        const ComponentLayoutScope older{edge_ != nullptr};
        clientboundAt(first, links_.size(), state, id, id, body, nativeEmit(emit));
        return;
    }
    if (stepwise_) {
        // Climbing: the links make a 26.3 packet, the edge makes it this build's.
        const Emit through = [&](std::int32_t madeId, std::span<const std::uint8_t> madeBody) {
            throughEdge(true, state, madeId, madeBody, emit);
        };
        const ComponentLayoutScope older{true};
        clientboundAt(first, links_.size(), state, id, id, body, through);
        return;
    }
    throughEdge(true, state, id, body, [&](std::int32_t madeId, std::span<const std::uint8_t> madeBody) {
        const ComponentLayoutScope older{true};
        clientboundAt(0, links_.size(), state, madeId, madeId, madeBody, nativeEmit(emit));
    });
}

ProtocolChain::Emit ProtocolChain::nativeEmit(const Emit& emit) {
    return [&emit](std::int32_t id, std::span<const std::uint8_t> body) {
        const protocol::play::ComponentLayoutScope native{false};
        emit(id, body);
    };
}

void ProtocolChain::throughEdge(bool toClient, protocol::ProtocolState state, std::int32_t id,
                                std::span<const std::uint8_t> body, const Emit& emit) const {
    MutablePacket packet;
    packet.reset(id, id, std::vector<std::uint8_t>{body.begin(), body.end()});
    {
        const protocol::play::ComponentLayoutScope native{false};
        if (!(toClient ? edge_->clientbound(state, packet) : edge_->serverbound(state, packet))) {
            return;
        }
    }
    emit(packet.id, packet.body);
    for (const auto& [extraId, extraBody] : packet.extras) {
        emit(extraId, extraBody);
    }
}

void ProtocolChain::clientboundUpTo(std::size_t last, protocol::ProtocolState state, std::int32_t id,
                                    std::span<const std::uint8_t> body, const Emit& emit) const {
    clientboundAt(0, std::min(last, links_.size()), state, id, id, body, emit);
}

void ProtocolChain::clientboundAt(std::size_t first, std::size_t last, protocol::ProtocolState state, std::int32_t id,
                                  std::int32_t nativeId, std::span<const std::uint8_t> body, const Emit& emit,
                                  bool resumed, MutablePacket::Spawn spawn) const {
    MutablePacket packet;
    Carried carried;
    packet.reset(id, nativeId, std::vector<std::uint8_t>{body.begin(), body.end()});
    packet.spawn = spawn;
    std::vector<std::tuple<std::size_t, std::int32_t, std::vector<std::uint8_t>>> later;
    std::vector<std::pair<std::size_t, MutablePacket::Continued>> continued;

    if (first == 0 && !resumed && last == links_.size() && content_ != nullptr &&
        !content_->clientbound(state, packet)) {
        return;
    }
    for (MutablePacket::Continued& next : packet.continued) {
        continued.emplace_back(first, std::move(next));
    }
    packet.continued.clear();
    if (!packet.extras.empty()) {
        carried.insert(carried.end(), std::make_move_iterator(packet.extras.begin()),
                       std::make_move_iterator(packet.extras.end()));
        packet.extras.clear();
    }

    std::int32_t current = packet.id;
    bool dropped = false;
    for (std::size_t index = first; index < last; ++index) {
        ProtocolLink& link = links_[index];
        if (!dropped && !stripRegistry(state, packet, link)) {
            dropped = true;
        }
        if (!dropped && !link.clientbound(state, packet)) {
            dropped = true;
        }
        for (auto& [forwardedId, forwardedBody] : packet.forwarded) {
            later.emplace_back(index + 1, forwardedId, std::move(forwardedBody));
        }
        packet.forwarded.clear();
        for (MutablePacket::Continued& next : packet.continued) {
            continued.emplace_back(index + 1, std::move(next));
        }
        packet.continued.clear();
        if (!dropped) {
            stripUnknownMembers(state, packet, link);
        }
        renumberCarried(carried, state, link);
        if (!packet.extras.empty()) {
            carried.insert(carried.end(), std::make_move_iterator(packet.extras.begin()),
                           std::make_move_iterator(packet.extras.end()));
            packet.extras.clear();
        }
        if (dropped) {
            continue;
        }

        if (packet.takeOverride()) {
            current = packet.id;
            continue;
        }
        const std::int32_t mapped = link.packets().toOlder(state, current);
        if (mapped == PacketIdMap::kDropped) {
            dropped = true;
        } else {
            current = mapped;
            packet.id = current;
        }
    }

    if (!dropped && tail_ != nullptr && last == links_.size()) {
        packet.id = current;
        dropped = !tail_->clientbound(state, packet);
        current = packet.id;
    }

    if (!dropped) {
        emit(current, packet.body);
        // The client's edge may follow a packet with others, already in the client's numbering.
        for (const auto& [extraId, extraBody] : packet.extras) {
            emit(extraId, extraBody);
        }
    }
    for (const auto& [extraId, extraBody] : carried) {
        emit(extraId, extraBody);
    }
    for (const auto& [from, laterId, laterBody] : later) {
        clientboundAt(from, last, state, laterId, laterId, laterBody, emit);
    }
    for (const auto& [from, next] : continued) {
        clientboundAt(from, last, state, next.id, next.nativeId, next.body, emit, true, next.spawn);
    }
}

void ProtocolChain::serverbound(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                                const Emit& emit) const {
    using protocol::play::ComponentLayoutScope;
    if (edge_ == nullptr) {
        serverboundLinks(state, id, body, emit);
        return;
    }
    if (stepwise_) {
        throughEdge(false, state, id, body, [&](std::int32_t madeId, std::span<const std::uint8_t> madeBody) {
            const ComponentLayoutScope older{true};
            serverboundLinks(state, madeId, madeBody, nativeEmit(emit));
        });
        return;
    }
    const Emit through = [&](std::int32_t madeId, std::span<const std::uint8_t> madeBody) {
        throughEdge(false, state, madeId, madeBody, emit);
    };
    const ComponentLayoutScope older{true};
    serverboundLinks(state, id, body, through);
}

void ProtocolChain::serverboundLinks(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                                     const Emit& emit) const {
    std::vector<std::uint8_t> shaped;
    if (tail_ != nullptr) {
        MutablePacket first;
        first.reset(id, id, std::vector<std::uint8_t>{body.begin(), body.end()});
        if (!tail_->serverbound(state, first)) {
            return;
        }
        shaped = std::move(first.body);
        id = first.id;
        body = shaped;
    }
    if (stepwise_) {
        serverboundStepwise(state, links_.size(), id, body, emit);
        return;
    }
    std::int32_t current = id;
    for (auto link = links_.rbegin(); link != links_.rend(); ++link) {
        std::int32_t mapped = link->get().packets().toNative(state, current);
        if (mapped == PacketIdMap::kDropped) {
            // A packet the link's newer side has no id for, which the link may rebuild as one of that side's.
            MutablePacket foreign;
            foreign.reset(current, current, std::vector<std::uint8_t>{body.begin(), body.end()});
            if (!link->get().serverboundForeign(state, foreign)) {
                return;
            }
            mapped = foreign.id;
            shaped = std::move(foreign.body);
            body = shaped;
        }
        current = mapped;
    }

    MutablePacket packet;
    packet.reset(current, current, std::vector<std::uint8_t>{body.begin(), body.end()});
    serverboundThrough(state, 0, packet, emit);
}

void ProtocolChain::serverboundThrough(protocol::ProtocolState state, std::size_t from, MutablePacket& packet,
                                       const Emit& emit) const {
    // A link's extras still cross the links after it, so a newer link can pair them as its own client would send.
    std::vector<std::pair<std::size_t, std::pair<std::int32_t, std::vector<std::uint8_t>>>> later;
    bool kept = true;
    for (std::size_t step = from; step < links_.size() && kept; ++step) {
        kept = links_[links_.size() - 1 - step].get().serverbound(state, packet);
        for (auto& extra : packet.extras) {
            later.emplace_back(step + 1, std::move(extra));
        }
        packet.extras.clear();
    }
    if (kept && (content_ == nullptr || content_->serverbound(state, packet))) {
        emit(packet.id, packet.body);
    }
    for (auto& [next, extra] : later) {
        MutablePacket more;
        more.reset(extra.first, extra.first, std::move(extra.second));
        serverboundThrough(state, next, more, emit);
    }
}

void ProtocolChain::serverboundStepwise(protocol::ProtocolState state, std::size_t remaining, std::int32_t id,
                                        std::span<const std::uint8_t> body, const Emit& emit) const {
    if (remaining == 0) {
        emit(id, body);
        return;
    }
    ProtocolLink& link = links_[remaining - 1];
    MutablePacket packet;
    packet.reset(id, id, std::vector<std::uint8_t>{body.begin(), body.end()});
    if (link.serverboundForeign(state, packet)) {
        const std::int32_t own = packet.id;
        packet.reset(own, own, std::move(packet.body));
    } else {
        const std::int32_t mapped = link.packets().toNative(state, id);
        if (mapped == PacketIdMap::kDropped) {
            return;
        }
        packet.reset(mapped, mapped, std::move(packet.body));
    }
    if (!link.serverbound(state, packet)) {
        return;
    }
    serverboundStepwise(state, remaining - 1, packet.id, packet.body, emit);
    for (const auto& [extraId, extraBody] : packet.extras) {
        serverboundStepwise(state, remaining - 1, extraId, extraBody, emit);
    }
}

namespace {
[[nodiscard]] std::int32_t opaqueId(std::int32_t id) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(ProtocolChain::kOpaqueBase) +
                                     static_cast<std::uint32_t>(id));
}
} // namespace

std::int32_t ProtocolChain::clientboundIdToNative(protocol::ProtocolState state, std::int32_t id) const {
    std::int32_t current = id;
    for (auto link = links_.rbegin(); link != links_.rend(); ++link) {
        const std::int32_t mapped = link->get().packets().clientboundToNative(state, current);
        if (mapped == PacketIdMap::kDropped) {
            return opaqueId(id);
        }
        current = mapped;
    }
    return current;
}

std::int32_t ProtocolChain::clientboundIdFromNative(protocol::ProtocolState state, std::int32_t id) const {
    if (id >= kOpaqueBase) {
        return id - kOpaqueBase;
    }
    std::int32_t current = id;
    for (const ProtocolLink& link : links_) {
        current = link.packets().toOlder(state, current);
        if (current == PacketIdMap::kDropped) {
            return PacketIdMap::kDropped;
        }
    }
    return current;
}

std::int32_t ProtocolChain::serverboundIdToNative(protocol::ProtocolState state, std::int32_t id) const {
    std::int32_t current = id;
    for (auto link = links_.rbegin(); link != links_.rend(); ++link) {
        const std::int32_t mapped = link->get().packets().toNative(state, current);
        if (mapped == PacketIdMap::kDropped) {
            return opaqueId(id);
        }
        current = mapped;
    }
    return current;
}

std::int32_t ProtocolChain::serverboundIdFromNative(protocol::ProtocolState state, std::int32_t id) const {
    if (id >= kOpaqueBase) {
        return id - kOpaqueBase;
    }
    std::int32_t current = id;
    for (const ProtocolLink& link : links_) {
        current = link.packets().serverboundToOlder(state, current);
        if (current == PacketIdMap::kDropped) {
            return PacketIdMap::kDropped;
        }
    }
    return current;
}

} // namespace basalt::wire::multiversion
