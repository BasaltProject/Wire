#include <basalt/wire/multiversion/java/Link775.hpp>
#include <basalt/wire/multiversion/java/LoginFields.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>
#include <basalt/wire/protocol/login/LoginPackets.hpp>
#include <basalt/wire/protocol/play/PlayPackets.hpp>
#include <basalt/wire/protocol/play/UiPackets.hpp>
#include <basalt/wire/text/ComponentNbt.hpp>

#include <cstdint>

namespace basalt::wire::multiversion::java {

namespace {

/// parity: before 26.2 the flags, rules and a ChatFormatting colour sat between the display name and the prefix.
void toOlderTeam(MutablePacket& packet) {
    using Team = protocol::play::SetPlayerTeamPacket;
    constexpr std::int32_t kNoColor = 21;
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const auto team = Team::read(input);
    if (!team.has_value() || !team->parameters.has_value()) {
        return;
    }
    const Team::Parameters& parameters = *team->parameters;
    io::ByteBuffer output;
    const auto text = [&](const text::Component& component) {
        protocol::writeAnonymousNbt(output, text::componentNbt::serialize(component));
    };
    protocol::writeString(output, team->teamName);
    output.writeByte(team->method);
    text(parameters.displayName);
    output.writeByte(parameters.options());
    protocol::varInt::write(output, static_cast<std::int32_t>(parameters.nameTagVisibility));
    protocol::varInt::write(output, static_cast<std::int32_t>(parameters.collisionRule));
    protocol::varInt::write(output, parameters.color ? static_cast<std::int32_t>(*parameters.color) : kNoColor);
    text(parameters.prefix);
    text(parameters.suffix);
    if (team->method == Team::kMethodAdd) {
        protocol::varInt::write(output, static_cast<std::int32_t>(team->members.size()));
        for (const std::string& member : team->members) {
            protocol::writeString(output, member);
        }
    }
    packet.body = output.toVector();
}

} // namespace

bool Link775::clientbound(protocol::ProtocolState state, MutablePacket& packet) {
    if (state == protocol::ProtocolState::Play && packet.nativeId() == protocol::play::LoginPlayPacket::kId) {
        const LoginFields login = decode(packet, [](io::ByteBuffer& in) { return LoginFields::read(in, true, true); });
        encode(packet, [&](io::ByteBuffer& out) { login.write(out, false, true); });
        return true;
    }
    if (state == protocol::ProtocolState::Play && packet.nativeId() == protocol::play::SetPlayerTeamPacket::kId) {
        toOlderTeam(packet);
        return true;
    }
    if (state != protocol::ProtocolState::Login || packet.nativeId() != protocol::login::LoginFinishedPacket::kId) {
        return true;
    }
    rewrite(packet, [](io::ByteBuffer& input, io::ByteBuffer& output) {
        output.writeLong(input.readLong());
        output.writeLong(input.readLong());
        protocol::writeString(output, protocol::readString(input, 16));
        const std::int32_t properties = protocol::varInt::read(input);
        protocol::varInt::write(output, properties);
        for (std::int32_t i = 0; i < properties && !input.failed(); ++i) {
            protocol::writeString(output, protocol::readString(input));
            protocol::writeString(output, protocol::readString(input));
            const std::uint8_t signed_ = input.readByte();
            output.writeByte(signed_);
            if (signed_ != 0) {
                protocol::writeString(output, protocol::readString(input));
            }
        }
    });
    return true;
}

} // namespace basalt::wire::multiversion::java
