#include <basalt/wire/multiversion/LoginShapes.hpp>
#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/protocol/ProtocolBuffer.hpp>
#include <basalt/wire/protocol/VarInt.hpp>

#include <array>
#include <cstdlib>

namespace basalt::wire::multiversion::loginShapes {
namespace {

namespace versions = protocolVersions;

std::optional<common::Uuid> parseDashedUuid(std::string_view text) {
    if (text.size() != 36)
        return std::nullopt;
    std::array<std::uint8_t, 16> bytes{};
    std::size_t index = 0;
    int pending = -1;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-')
                return std::nullopt;
            continue;
        }
        int digit = -1;
        if (c >= '0' && c <= '9')
            digit = c - '0';
        else if (c >= 'a' && c <= 'f')
            digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            digit = c - 'A' + 10;
        if (digit < 0)
            return std::nullopt;
        if (pending < 0) {
            pending = digit;
        } else {
            bytes[index++] = static_cast<std::uint8_t>(pending * 16 + digit);
            pending = -1;
        }
    }
    std::uint64_t high = 0;
    std::uint64_t low = 0;
    for (std::size_t i = 0; i < 8; ++i)
        high = (high << 8) | bytes[i];
    for (std::size_t i = 8; i < 16; ++i)
        low = (low << 8) | bytes[i];
    return common::Uuid{high, low};
}

} // namespace

void writeLoginStart(io::ByteBuffer& out, std::int32_t protocol, std::string_view name, const common::Uuid& id) {
    protocol::writeString(out, name);
    if (protocol < versions::kV1_19)
        return;
    if (protocol <= versions::kV1_19_1) {
        protocol::writeBoolean(out, false);
        if (protocol == versions::kV1_19_1) {
            protocol::writeBoolean(out, true);
            protocol::writeUuid(out, id);
        }
        return;
    }
    if (protocol < versions::kV1_20_2) {
        protocol::writeBoolean(out, true);
        protocol::writeUuid(out, id);
        return;
    }
    protocol::writeUuid(out, id);
}

std::optional<std::vector<std::uint8_t>> loginFinishedToNative(std::int32_t protocol,
                                                               std::span<const std::uint8_t> body) {
    io::ByteBuffer in;
    in.writeBytes(body);
    io::ByteBuffer out;
    if (protocol < versions::kV1_16) {
        const auto text = protocol::readString(in, 36);
        const auto id = parseDashedUuid(text);
        if (in.failed() || !id)
            return std::nullopt;
        protocol::writeUuid(out, *id);
        out.writeBytes(in.readable());
        protocol::varInt::write(out, 0);
    } else {
        const auto id = protocol::readUuid(in);
        if (in.failed())
            return std::nullopt;
        protocol::writeUuid(out, id);
        out.writeBytes(in.readable());
        if (protocol < versions::kV1_19)
            protocol::varInt::write(out, 0);
    }
    // The session uuid and the connection options, which no older version sends.
    for (int i = 0; i < 17; ++i)
        out.writeByte(0);
    const auto bytes = out.readable();
    return std::vector<std::uint8_t>{bytes.begin(), bytes.end()};
}

std::optional<ClientLoginStart> readClientLoginStart(std::int32_t protocol, io::ByteBuffer& in) {
    ClientLoginStart start;
    start.name = protocol::readString(in, protocol::login::LoginStartPacket::kMaxNameLength);
    if (in.failed())
        return std::nullopt;
    const auto readKey = [&] {
        if (protocol::readBoolean(in)) {
            ClientProfileKey key;
            key.expiresAt = in.readLong();
            const auto keyBytes = protocol::varInt::read(in);
            if (keyBytes < 0 || keyBytes > 4096)
                return false;
            const auto publicKey = in.readSpan(static_cast<std::size_t>(keyBytes));
            key.publicKey.assign(publicKey.begin(), publicKey.end());
            const auto signatureBytes = protocol::varInt::read(in);
            if (signatureBytes < 0 || signatureBytes > 4096)
                return false;
            const auto signature = in.readSpan(static_cast<std::size_t>(signatureBytes));
            key.signature.assign(signature.begin(), signature.end());
            start.key = std::move(key);
        }
        return !in.failed();
    };
    const auto readOptionalUuid = [&] {
        if (protocol::readBoolean(in))
            start.profileId = protocol::readUuid(in);
    };
    if (protocol >= versions::kV1_20_2) {
        start.profileId = protocol::readUuid(in);
    } else if (protocol >= versions::kV1_19_3) {
        readOptionalUuid();
    } else if (protocol >= versions::kV1_19) {
        if (!readKey())
            return std::nullopt;
        if (protocol >= versions::kV1_19_1)
            readOptionalUuid();
    }
    if (in.failed() || in.readableBytes() != 0)
        return std::nullopt;
    return start;
}

std::optional<ChallengeSignature> readChallengeSignature(std::int32_t protocol, io::ByteBuffer& in) {
    if (!signsChallenge(protocol))
        return std::nullopt;
    (void)protocol::readByteArray(in);
    if (protocol::readBoolean(in))
        return std::nullopt;
    ChallengeSignature challenge;
    challenge.salt = in.readLong();
    challenge.signature = protocol::readByteArray(in);
    if (in.failed())
        return std::nullopt;
    return challenge;
}

std::optional<std::string> readClientLoginName(std::int32_t protocol, io::ByteBuffer& in) {
    auto start = readClientLoginStart(protocol, in);
    if (!start)
        return std::nullopt;
    return std::move(start->name);
}

void writeEncryptionRequest(io::ByteBuffer& out, std::int32_t protocol, const protocol::login::HelloPacket& hello) {
    protocol::writeString(out, hello.serverId);
    protocol::writeByteArray(out, hello.publicKey);
    protocol::writeByteArray(out, hello.challenge);
    if (protocol >= versions::kV1_20_5)
        protocol::writeBoolean(out, hello.shouldAuthenticate);
}

std::optional<protocol::login::KeyPacket> readEncryptionResponse(std::int32_t protocol, io::ByteBuffer& in) {
    protocol::login::KeyPacket key;
    key.encryptedSecret = protocol::readByteArray(in);
    const bool mayBeSigned = protocol == versions::kV1_19 || protocol == versions::kV1_19_1;
    if (mayBeSigned && !protocol::readBoolean(in)) {
        // A client holding a profile key signs the challenge instead, so none comes back.
        (void)in.readLong();
        (void)protocol::readByteArray(in);
    } else {
        key.encryptedChallenge = protocol::readByteArray(in);
    }
    if (in.failed())
        return std::nullopt;
    return key;
}

void writeLoginSuccess(io::ByteBuffer& out, std::int32_t protocol,
                       const protocol::login::LoginFinishedPacket& finished) {
    if (protocol < versions::kV1_16) {
        protocol::writeString(out, finished.gameProfile.id.toString());
        protocol::writeString(out, finished.gameProfile.name);
        return;
    }
    if (protocol < versions::kV1_19) {
        protocol::writeUuid(out, finished.gameProfile.id);
        protocol::writeString(out, finished.gameProfile.name);
        return;
    }
    io::ByteBuffer native;
    finished.write(native);
    const auto bytes = native.readable();
    out.writeBytes(bytes.first(bytes.size() - 17));
}

bool signsChallenge(std::int32_t protocol) noexcept {
    return protocol == versions::kV1_19 || protocol == versions::kV1_19_1;
}

bool keepAliveIsVarInt(std::int32_t protocol) noexcept { return protocol <= versions::kV1_12_1; }

} // namespace basalt::wire::multiversion::loginShapes
