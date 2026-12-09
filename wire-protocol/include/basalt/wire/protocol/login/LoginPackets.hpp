#pragma once

#include <basalt/wire/common/Uuid.hpp>
#include <basalt/wire/io/ByteBuffer.hpp>
#include <basalt/wire/text/Component.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace basalt::wire::protocol::login {

/// parity: ServerboundHelloPacket. Used for both.
struct LoginStartPacket {
    static constexpr std::int32_t kId = 0;
    static constexpr std::int32_t kMaxNameLength = 16;

    std::string name;
    common::Uuid profileId;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<LoginStartPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const LoginStartPacket&, const LoginStartPacket&) = default;
};

/// parity: ClientboundHelloPacket of 26.3 and older, the RSA exchange their clients still use.
struct HelloPacket {
    static constexpr std::int32_t kId = 1;
    static constexpr std::int32_t kMaxServerIdLength = 20;

    std::string serverId;
    std::vector<std::uint8_t> publicKey;
    std::vector<std::uint8_t> challenge;
    bool shouldAuthenticate = true;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<HelloPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const HelloPacket&, const HelloPacket&) = default;
};

/// parity: ServerboundKeyPacket of 26.3 and older.
struct KeyPacket {
    static constexpr std::int32_t kId = 1;

    std::vector<std::uint8_t> encryptedSecret;
    std::vector<std::uint8_t> encryptedChallenge;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<KeyPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const KeyPacket&, const KeyPacket&) = default;
};

/// parity: ClientboundKeyPacket.
struct ExchangeKeyPacket {
    static constexpr std::int32_t kId = 1;
    static constexpr std::int32_t kMaxServerIdLength = 20;

    std::int64_t salt = 0;
    std::string serverId;
    /// X.509 DER encoded X25519 public key.
    std::vector<std::uint8_t> publicKey;
    bool shouldAuthenticate = true;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<ExchangeKeyPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const ExchangeKeyPacket&, const ExchangeKeyPacket&) = default;
};

/// parity: ServerboundKeyPacket.
struct ExchangeReplyPacket {
    static constexpr std::int32_t kId = 1;
    static constexpr std::size_t kSignatureLength = 32;

    std::vector<std::uint8_t> publicKey;
    std::array<std::uint8_t, kSignatureLength> signature{};

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<ExchangeReplyPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const ExchangeReplyPacket&, const ExchangeReplyPacket&) = default;
};

namespace connectionOption {
inline constexpr std::uint8_t kEncryption = 1;
inline constexpr std::uint8_t kCompression = 2;
} // namespace connectionOption

/// parity: ClientboundApplyOptionsPacket.
struct ApplyOptionsPacket {
    static constexpr std::int32_t kId = 6;

    std::uint8_t options = 0;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<ApplyOptionsPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const ApplyOptionsPacket&, const ApplyOptionsPacket&) = default;
};

inline constexpr std::int32_t kOptionsAppliedId = 5;

/// parity: ClientboundSetupCompressionPacket.
struct LoginCompressionPacket {
    static constexpr std::int32_t kId = 3;

    std::int32_t threshold = -1;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<LoginCompressionPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const LoginCompressionPacket&, const LoginCompressionPacket&) = default;
};

struct GameProfileProperty {
    std::string name;
    std::string value;
    std::optional<std::string> signature;

    friend bool operator==(const GameProfileProperty&, const GameProfileProperty&) = default;
};

struct GameProfile {
    common::Uuid id;
    std::string name;
    std::vector<GameProfileProperty> properties;

    friend bool operator==(const GameProfile&, const GameProfile&) = default;
};

/// parity: ClientboundLoginFinishedPacket.
struct LoginFinishedPacket {
    static constexpr std::int32_t kId = 2;

    GameProfile gameProfile;
    common::Uuid sessionId;
    std::uint8_t options = 0;

    void write(io::ByteBuffer& buffer) const;
    [[nodiscard]] static std::optional<LoginFinishedPacket> read(io::ByteBuffer& buffer);

    friend bool operator==(const LoginFinishedPacket&, const LoginFinishedPacket&) = default;
};

inline constexpr std::int32_t kLoginAcknowledgedId = 3;

struct LoginDisconnectPacket {
    static constexpr std::int32_t kId = 0;

    text::Component reason;

    void write(io::ByteBuffer& buffer) const;
};

} // namespace basalt::wire::protocol::login
