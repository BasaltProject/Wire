#pragma once

#include <basalt/wire/multiversion/VersionTables.hpp>
#include <basalt/wire/protocol/ProtocolState.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace basalt::wire::multiversion {

class MutablePacket {
public:
    std::int32_t id = 0;
    std::vector<std::uint8_t> body;

    [[nodiscard]] std::int32_t nativeId() const noexcept { return nativeId_; }

    void becomes(std::int32_t newNativeId) noexcept { nativeId_ = newNativeId; }

    void overrideId(std::int32_t newId) noexcept {
        id = newId;
        idOverridden_ = true;
    }

    [[nodiscard]] bool idOverridden() const noexcept { return idOverridden_; }

    std::vector<std::pair<std::int32_t, std::vector<std::uint8_t>>> extras;

    /// What a spawn is to the far end: before 1.19 a mob spawns apart, and some entities had a packet of their own.
    enum class Spawn : std::uint8_t { kObject, kMob, kPainting, kExperienceOrb, kLightning };
    Spawn spawn = Spawn::kObject;

    /// Like extras, but they run through the links after this one too, so they are in this link's output shape.
    std::vector<std::pair<std::int32_t, std::vector<std::uint8_t>>> forwarded;

    /// Like forwarded, but the packet keeps the native id the links after this one recognise it by.
    struct Continued {
        std::int32_t id;
        std::int32_t nativeId;
        std::vector<std::uint8_t> body;
        Spawn spawn = Spawn::kObject;
    };

    std::vector<Continued> continued;

    void reset(std::int32_t newId, std::int32_t newNativeId, std::vector<std::uint8_t> newBody);

    [[nodiscard]] bool takeOverride() noexcept;

private:
    std::int32_t nativeId_ = 0;
    bool idOverridden_ = false;
};

/// The entries and attribute keys one version added, which the version below it cannot read.
struct RegistryRemovals {
    NameSet entries{""};
    NameSet attributes{""};

    [[nodiscard]] bool empty() const { return entries.empty() && attributes.empty(); }
};

class PacketContentRewriter {
public:
    PacketContentRewriter() = default;
    PacketContentRewriter(const PacketContentRewriter&) = default;
    PacketContentRewriter(PacketContentRewriter&&) = default;
    PacketContentRewriter& operator=(const PacketContentRewriter&) = default;
    PacketContentRewriter& operator=(PacketContentRewriter&&) = default;
    virtual ~PacketContentRewriter() = default;

    [[nodiscard]] virtual bool clientbound(protocol::ProtocolState state, MutablePacket& packet) = 0;

    [[nodiscard]] virtual bool serverbound(protocol::ProtocolState state, MutablePacket& packet) = 0;
};

/// The chain renumbers out of the tables; a link only writes the bodies that changed shape.
class ProtocolLink {
public:
    ProtocolLink() = default;
    ProtocolLink(const ProtocolLink&) = default;
    ProtocolLink(ProtocolLink&&) = default;
    ProtocolLink& operator=(const ProtocolLink&) = default;
    ProtocolLink& operator=(ProtocolLink&&) = default;
    virtual ~ProtocolLink() = default;

    [[nodiscard]] virtual std::int32_t older() const = 0;

    [[nodiscard]] virtual const PacketIdTables& packets() const = 0;

    [[nodiscard]] virtual const RegistryRemovals& registryRemovals() const;

    [[nodiscard]] virtual bool clientbound(protocol::ProtocolState state, MutablePacket& packet) = 0;

    [[nodiscard]] virtual bool serverbound(protocol::ProtocolState state, MutablePacket& packet) = 0;

    /// A serverbound packet the newer side has no id for, before ids are renumbered.
    /// True when the link rewrote it as one of the newer side's, id included.
    [[nodiscard]] virtual bool serverboundForeign(protocol::ProtocolState, MutablePacket&) { return false; }
};

/// The links between what the server speaks and what one client speaks, in order.
class ProtocolChain {
public:
    using Emit = std::function<void(std::int32_t, std::span<const std::uint8_t>)>;

    /// `content` works on the server's side of the links; `tail` on the client's, outside them.
    explicit ProtocolChain(std::vector<std::reference_wrapper<ProtocolLink>> links,
                           PacketContentRewriter* content = nullptr, PacketContentRewriter* tail = nullptr,
                           bool stepwise = false)
        : links_(std::move(links)), content_(content), tail_(tail), stepwise_(stepwise) {}

    /// The step between this build and 26.3: before everything else going down, after everything else climbing.
    void edge(PacketContentRewriter* edge) noexcept { edge_ = edge; }

    [[nodiscard]] bool empty() const noexcept { return links_.empty(); }

    /// Runs a packet on its way to the client and hands the result to the emitter.
    void clientbound(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                     const Emit& emit) const;

    /// The same on the way in, oldest link first.
    void serverbound(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                     const Emit& emit) const;

    /// Ids at or above this stand for a packet the native version has no counterpart for; the body is never touched.
    static constexpr std::int32_t kOpaqueBase = 0x40000000;

    /// Id-only renumbering for a peer on this chain's version: `ToNative` reads its ids, `FromNative` writes them.
    [[nodiscard]] std::int32_t clientboundIdToNative(protocol::ProtocolState state, std::int32_t id) const;
    [[nodiscard]] std::int32_t clientboundIdFromNative(protocol::ProtocolState state, std::int32_t id) const;
    [[nodiscard]] std::int32_t serverboundIdToNative(protocol::ProtocolState state, std::int32_t id) const;
    [[nodiscard]] std::int32_t serverboundIdFromNative(protocol::ProtocolState state, std::int32_t id) const;

    /// Links whose older side is at most `version`: where a climbing chain meets that version.
    [[nodiscard]] std::size_t linksUpTo(std::int32_t version) const noexcept;

    /// Like `clientbound`, but the packet is already in the numbering after the first `first` links.
    void clientboundFrom(std::size_t first, protocol::ProtocolState state, std::int32_t id,
                         std::span<const std::uint8_t> body, const Emit& emit) const;

    /// Runs only the links before `last`, so what comes out is still in the numbering of the version they reach.
    void clientboundUpTo(std::size_t last, protocol::ProtocolState state, std::int32_t id,
                         std::span<const std::uint8_t> body, const Emit& emit) const;

private:
    std::vector<std::reference_wrapper<ProtocolLink>> links_;
    [[nodiscard]] static Emit nativeEmit(const Emit& emit);
    void throughEdge(bool toClient, protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                     const Emit& emit) const;
    void serverboundLinks(protocol::ProtocolState state, std::int32_t id, std::span<const std::uint8_t> body,
                          const Emit& emit) const;
    void clientboundAt(std::size_t first, std::size_t last, protocol::ProtocolState state, std::int32_t id,
                       std::int32_t nativeId, std::span<const std::uint8_t> body, const Emit& emit,
                       bool resumed = false, MutablePacket::Spawn spawn = MutablePacket::Spawn::kObject) const;
    void serverboundStepwise(protocol::ProtocolState state, std::size_t remaining, std::int32_t id,
                             std::span<const std::uint8_t> body, const Emit& emit) const;
    void serverboundThrough(protocol::ProtocolState state, std::size_t from, MutablePacket& packet,
                            const Emit& emit) const;

    PacketContentRewriter* content_;
    PacketContentRewriter* tail_;
    PacketContentRewriter* edge_ = nullptr;
    bool stepwise_;
};

} // namespace basalt::wire::multiversion
