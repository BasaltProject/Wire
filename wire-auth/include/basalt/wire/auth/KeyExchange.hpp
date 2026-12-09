#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::auth {

/// What both peers know of a 26.4 key exchange, besides each other's public key.
struct ExchangeContext {
    std::int32_t protocol = 0;
    std::int64_t salt = 0;
    bool authenticate = true;
    std::string_view serverName = "server";
    std::string_view clientName;
};

struct StreamSecret {
    std::array<std::uint8_t, 16> key{};
    std::array<std::uint8_t, 16> iv{};
};

struct ExchangeResult {
    /// What the client sends back, and the server compares its own with.
    std::array<std::uint8_t, 32> signature{};
    /// The server id the session service is asked about.
    std::string sessionHash;
    StreamSecret serverToClient;
    StreamSecret clientToServer;
};

/// parity: SessionKeyExchange, X25519 with HKDF-SHA256; public keys travel as X.509 DER.
class KeyExchange {
public:
    [[nodiscard]] static std::optional<KeyExchange> generate();
    [[nodiscard]] static KeyExchange fromPrivate(const std::array<std::uint8_t, 32>& privateKey);

    KeyExchange(const KeyExchange&) = default;
    KeyExchange& operator=(const KeyExchange&) = default;
    KeyExchange(KeyExchange&&) noexcept = default;
    KeyExchange& operator=(KeyExchange&&) noexcept = default;
    ~KeyExchange();

    [[nodiscard]] std::span<const std::uint8_t> publicKeyDer() const noexcept { return publicDer_; }

    /// The server's half; nothing for a client key that is not an X25519 key.
    [[nodiscard]] std::optional<ExchangeResult> asServer(std::span<const std::uint8_t> clientKeyDer,
                                                         const ExchangeContext& context) const;
    [[nodiscard]] std::optional<ExchangeResult> asClient(std::span<const std::uint8_t> serverKeyDer,
                                                         const ExchangeContext& context) const;

private:
    KeyExchange() = default;

    std::array<std::uint8_t, 32> private_{};
    std::array<std::uint8_t, 44> publicDer_{};
};

/// Compares without telling by its timing where two signatures differ.
[[nodiscard]] bool sameSignature(std::span<const std::uint8_t, 32> left,
                                 std::span<const std::uint8_t, 32> right) noexcept;

} // namespace basalt::wire::auth
