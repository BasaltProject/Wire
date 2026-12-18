#pragma once

#include <basalt/wire/common/Uuid.hpp>
#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/protocol/login/LoginPackets.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::multiversion::loginShapes {

/// Writes the login start a backend of this protocol expects, which before 1.20.2 is not always name and uuid.
void writeLoginStart(io::ByteBuffer& out, std::int32_t protocol, std::string_view name, const common::Uuid& id);

/// Reads a login success of any protocol before 1.20.2 and writes it back in the native numbering and shape.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> loginFinishedToNative(std::int32_t protocol,
                                                                             std::span<const std::uint8_t> body);

/// The profile key a 1.19 to 1.19.2 client announces, signed by Mojang.
struct ClientProfileKey {
    std::int64_t expiresAt = 0;
    std::vector<std::uint8_t> publicKey;
    std::vector<std::uint8_t> signature;
};

struct ClientLoginStart {
    std::string name;
    std::optional<ClientProfileKey> key;
    std::optional<common::Uuid> profileId;
};

/// What such a client sends back instead of the encrypted challenge: its signature over challenge and salt.
struct ChallengeSignature {
    std::int64_t salt = 0;
    std::vector<std::uint8_t> signature;
};

/// A login start sent by a client of this protocol; the whole packet must be well formed.
[[nodiscard]] std::optional<ClientLoginStart> readClientLoginStart(std::int32_t protocol, io::ByteBuffer& in);

/// The signature in an encryption response; nothing when it carries the challenge instead.
[[nodiscard]] std::optional<ChallengeSignature> readChallengeSignature(std::int32_t protocol, io::ByteBuffer& in);

/// The player name from a login start sent by a client of this protocol; the rest of the packet must be well formed.
[[nodiscard]] std::optional<std::string> readClientLoginName(std::int32_t protocol, io::ByteBuffer& in);

/// Writes the encryption request a client of this protocol can read.
void writeEncryptionRequest(io::ByteBuffer& out, std::int32_t protocol, const protocol::login::HelloPacket& hello);

/// Reads an encryption response; the signed variant of 1.19 to 1.19.2 comes back with an empty challenge.
[[nodiscard]] std::optional<protocol::login::KeyPacket> readEncryptionResponse(std::int32_t protocol,
                                                                               io::ByteBuffer& in);

/// Writes the login success a client older than 1.20.2 can read.
void writeLoginSuccess(io::ByteBuffer& out, std::int32_t protocol,
                       const protocol::login::LoginFinishedPacket& finished);

/// Whether a client of this version may answer the encryption request with a signature.
[[nodiscard]] bool signsChallenge(std::int32_t protocol) noexcept;

/// Up to 1.12.1 keepalive ids are varints; afterwards they are longs.
[[nodiscard]] bool keepAliveIsVarInt(std::int32_t protocol) noexcept;

} // namespace basalt::wire::multiversion::loginShapes
