#include <basalt/wire/multiversion/java/Explode777.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>

#include <cstdint>

namespace basalt::wire::multiversion::java {

using protocol::readBoolean;
using protocol::readCollectionSize;
using protocol::readString;
using protocol::writeBoolean;
using protocol::writeString;
namespace varInt = protocol::varInt;

void Explode777::write(io::ByteBuffer& buffer) const {
    buffer.writeDouble(x);
    buffer.writeDouble(y);
    buffer.writeDouble(z);
    buffer.writeFloat(radius);
    // parity: a plain int here, not a varint, because the codec is ByteBufCodecs.INT.
    buffer.writeInt(blockCount);

    writeBoolean(buffer, knockbackX.has_value());
    if (knockbackX) {
        buffer.writeDouble(*knockbackX);
        buffer.writeDouble(knockbackY);
        buffer.writeDouble(knockbackZ);
    }

    varInt::write(buffer, particleId);
    varInt::write(buffer, 0);
    writeString(buffer, sound);
    writeBoolean(buffer, false);

    varInt::write(buffer, static_cast<std::int32_t>(blockParticles.size()));
    for (const protocol::play::ExplosionParticle& particle : blockParticles) {
        varInt::write(buffer, particle.particleId);
        buffer.writeFloat(particle.scaling);
        buffer.writeFloat(particle.speed);
        varInt::write(buffer, particle.weight);
    }
    writeBoolean(buffer, playSound);
}

std::optional<Explode777> Explode777::read(io::ByteBuffer& buffer) {
    Explode777 packet;
    packet.x = buffer.readDouble();
    packet.y = buffer.readDouble();
    packet.z = buffer.readDouble();
    packet.radius = buffer.readFloat();
    packet.blockCount = buffer.readInt();

    if (readBoolean(buffer)) {
        packet.knockbackX = buffer.readDouble();
        packet.knockbackY = buffer.readDouble();
        packet.knockbackZ = buffer.readDouble();
    }

    packet.particleId = varInt::read(buffer);
    static_cast<void>(varInt::read(buffer));
    packet.sound = readString(buffer);
    static_cast<void>(readBoolean(buffer));

    const std::int32_t count = readCollectionSize(buffer, 10);
    packet.blockParticles.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count && !buffer.failed(); ++i) {
        packet.blockParticles.push_back(protocol::play::ExplosionParticle{varInt::read(buffer), buffer.readFloat(),
                                                                          buffer.readFloat(), varInt::read(buffer)});
    }
    packet.playSound = buffer.readableBytes() == 0 || readBoolean(buffer);
    return buffer.failed() ? std::nullopt : std::optional{std::move(packet)};
}

} // namespace basalt::wire::multiversion::java
