#include <basalt/wire/multiversion/java/Link107.hpp>
#include <basalt/wire/protocol/VarInt.hpp>
#include <basalt/wire/protocol/play/EntityPackets.hpp>
#include <basalt/wire/protocol/play/PlayPackets.hpp>

#include <cstdint>

namespace basalt::wire::multiversion::java {

bool Link107::clientbound(protocol::ProtocolState state, MutablePacket& packet) {
    if (state != protocol::ProtocolState::Play || packet.nativeId() != protocol::play::LoginPlayPacket::kId) {
        return true;
    }
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int32_t entityId = input.readInt();
    const std::uint8_t gamemode = input.readByte();
    const std::int32_t dimension = input.readInt();
    encode(packet, [&](io::ByteBuffer& output) {
        output.writeInt(entityId);
        output.writeByte(gamemode);
        output.writeByte(static_cast<std::uint8_t>(dimension));
        output.writeBytes(input.readable());
    });
    return true;
}

bool Link108::clientbound(protocol::ProtocolState state, MutablePacket& packet) {
    if (state != protocol::ProtocolState::Play || packet.nativeId() != protocol::play::SetPassengersPacket::kId) {
        return true;
    }
    io::ByteBuffer input = io::ByteBuffer::wrap(packet.body);
    const std::int32_t vehicle = protocol::varInt::read(input);
    const std::int32_t count = protocol::varInt::read(input);
    encode(packet, [&](io::ByteBuffer& output) {
        protocol::varInt::write(output, vehicle);
        protocol::varInt::write(output, count);
        for (std::int32_t i = 0; i < count && !input.failed(); ++i) {
            // parity: a VarInt padded to five bytes reads as the same number.
            auto id = static_cast<std::uint32_t>(protocol::varInt::read(input));
            for (int byte = 0; byte < 4; ++byte, id >>= 7U) {
                output.writeByte(static_cast<std::uint8_t>((id & 0x7FU) | 0x80U));
            }
            output.writeByte(static_cast<std::uint8_t>(id));
        }
    });
    return true;
}

} // namespace basalt::wire::multiversion::java
