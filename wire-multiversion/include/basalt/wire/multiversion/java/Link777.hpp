#pragma once

#include <basalt/wire/multiversion/ComposedTables.hpp>
#include <basalt/wire/multiversion/ProtocolChain.hpp>
#include <basalt/wire/multiversion/SubstitutionLabels.hpp>
#include <basalt/wire/multiversion/java/ContentRewriter.hpp>

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace basalt::wire::multiversion::java {

/// The step from this build to 26.3, taken before any other translator so those keep working in 26.3's terms.
class Step26_3 final : public PacketContentRewriter {
public:
    Step26_3(const SubstitutionLabels* labels, std::int32_t client);

    [[nodiscard]] bool clientbound(protocol::ProtocolState state, MutablePacket& packet) override;
    [[nodiscard]] bool serverbound(protocol::ProtocolState state, MutablePacket& packet) override;

private:
    std::int32_t client_;
    ComposedTables tables_;
    ContentRewriter content_;
    std::unordered_map<std::int32_t, std::int32_t> kinds_;
};

/// The step from a 26.3 shaped server to a client of this build, taken after every climbing link.
class Step26_4 final : public PacketContentRewriter {
public:
    Step26_4();

    [[nodiscard]] bool clientbound(protocol::ProtocolState state, MutablePacket& packet) override;
    [[nodiscard]] bool serverbound(protocol::ProtocolState state, MutablePacket& packet) override;

private:
    VersionTables up_;
    ComposedTables tables_;
    ContentRewriter content_;
    std::int32_t player_ = -1;
};

} // namespace basalt::wire::multiversion::java
