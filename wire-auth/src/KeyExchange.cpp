#include <basalt/wire/auth/KeyExchange.hpp>
#include <basalt/wire/auth/SessionKeyPair.hpp>

#include <algorithm>
#include <basalt_mbedtls_threads.h>
#include <mbedtls/md.h>
#include <monocypher.h>

namespace basalt::wire::auth {
namespace {

constexpr std::array<std::uint8_t, 12> kDerPrefix = {0x30, 0x2a, 0x30, 0x05, 0x06, 0x03,
                                                     0x2b, 0x65, 0x6e, 0x03, 0x21, 0x00};
constexpr std::array<std::uint64_t, 3> kSalt = {3195254534265565831ULL, 8302438179253405948ULL, 6794457759077931664ULL};
constexpr char kSeparator = '+';
constexpr std::string_view kBase32Hex = "0123456789ABCDEFGHIJKLMNOPQRSTUV";

using Digest = std::array<std::uint8_t, 32>;
using Bytes = std::vector<std::uint8_t>;

template <typename Range>
void append(Bytes& into, const Range& range) {
    for (const auto byte : range) {
        into.push_back(static_cast<std::uint8_t>(byte));
    }
}

void appendBigEndian(Bytes& into, std::uint64_t value, int width) {
    for (int shift = (width - 1) * 8; shift >= 0; shift -= 8) {
        into.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::optional<Digest> hmac(std::span<const std::uint8_t> key, std::span<const std::uint8_t> data) {
    basalt_mbedtls_threading_init();
    Digest digest{};
    const mbedtls_md_info_t* sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (sha256 == nullptr ||
        mbedtls_md_hmac(sha256, key.data(), key.size(), data.data(), data.size(), digest.data()) != 0) {
        return std::nullopt;
    }
    return digest;
}

/// HKDF-Expand for at most one block.
std::optional<Digest> expand(const Digest& pseudoRandomKey, std::string_view label, std::string_view params) {
    Bytes info;
    append(info, label);
    append(info, params);
    info.push_back(1);
    return hmac(pseudoRandomKey, info);
}

/// parity: StreamCryptoUtils.IVGenerator, java.util.Random seeded with Arrays.hashCode of the signature.
void streamVectors(const Digest& signature, StreamSecret& first, StreamSecret& second) {
    constexpr std::uint64_t kMultiplier = 0x5DEECE66DULL;
    constexpr std::uint64_t kMask = (1ULL << 48) - 1;
    std::uint32_t hash = 1;
    for (const std::uint8_t byte : signature) {
        hash = hash * 31U + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(byte)));
    }
    auto seed =
        (static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(hash))) ^ kMultiplier) & kMask;
    for (StreamSecret* secret : {&first, &second}) {
        for (std::size_t i = 0; i < secret->iv.size(); i += 4) {
            seed = (seed * kMultiplier + 0xB) & kMask;
            auto word = static_cast<std::uint32_t>(seed >> 16);
            for (std::size_t byte = 0; byte < 4; ++byte, word >>= 8) {
                secret->iv[i + byte] = static_cast<std::uint8_t>(word);
            }
        }
    }
}

std::string base32(std::span<const std::uint8_t> bytes) {
    std::string text;
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const std::uint8_t byte : bytes) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            text.push_back(kBase32Hex[(buffer >> bits) & 31]);
        }
    }
    return text;
}

std::optional<ExchangeResult> complete(const std::array<std::uint8_t, 32>& ownPrivate,
                                       std::span<const std::uint8_t> peerDer, std::span<const std::uint8_t> serverDer,
                                       std::span<const std::uint8_t> clientDer, const ExchangeContext& context) {
    if (peerDer.size() != kDerPrefix.size() + 32 || !std::ranges::equal(peerDer.first(kDerPrefix.size()), kDerPrefix)) {
        return std::nullopt;
    }
    Digest shared{};
    crypto_x25519(shared.data(), ownPrivate.data(), peerDer.data() + kDerPrefix.size());
    // A low order point agrees on zero whatever the private key is.
    if (std::ranges::all_of(shared, [](std::uint8_t byte) { return byte == 0; })) {
        return std::nullopt;
    }

    Bytes salt;
    appendBigEndian(salt, static_cast<std::uint64_t>(context.salt), 8);
    for (const std::uint64_t part : kSalt) {
        appendBigEndian(salt, part, 8);
    }
    const auto pseudoRandomKey = hmac(salt, shared);
    crypto_wipe(shared.data(), shared.size());
    if (!pseudoRandomKey) {
        return std::nullopt;
    }

    std::string peers = "a=";
    peers.append(context.serverName).append(";b=").append(context.clientName);
    const std::string connection = peers + ";protocol=" + std::to_string(context.protocol);
    const auto serverToClient = expand(*pseudoRandomKey, "a_to_b;", connection);
    const auto clientToServer = expand(*pseudoRandomKey, "b_to_a;", connection);
    const auto authenticate = expand(*pseudoRandomKey, "authenticate;", peers);
    const auto verify = expand(*pseudoRandomKey, "verify;", peers);
    if (!serverToClient || !clientToServer || !authenticate || !verify) {
        return std::nullopt;
    }

    Bytes transcript;
    appendBigEndian(transcript, static_cast<std::uint32_t>(context.protocol), 4);
    transcript.push_back(kSeparator);
    appendBigEndian(transcript, static_cast<std::uint64_t>(context.salt), 8);
    transcript.push_back(kSeparator);
    transcript.push_back(context.authenticate ? 1 : 2);
    transcript.push_back(kSeparator);
    append(transcript, context.serverName);
    transcript.push_back(kSeparator);
    append(transcript, serverDer);
    transcript.push_back(kSeparator);
    append(transcript, context.clientName);
    transcript.push_back(kSeparator);
    append(transcript, clientDer);

    Bytes keys;
    append(keys, serverDer);
    keys.push_back(kSeparator);
    append(keys, clientDer);

    const auto signature = hmac(*verify, transcript);
    const auto digest = hmac(*authenticate, keys);
    if (!signature || !digest) {
        return std::nullopt;
    }
    ExchangeResult result;
    result.signature = *signature;
    result.sessionHash = base32(std::span{*digest}.first(25));
    std::ranges::copy(std::span{*serverToClient}.first(16), result.serverToClient.key.begin());
    std::ranges::copy(std::span{*clientToServer}.first(16), result.clientToServer.key.begin());
    streamVectors(*signature, result.serverToClient, result.clientToServer);
    return result;
}

} // namespace

std::optional<KeyExchange> KeyExchange::generate() {
    std::array<std::uint8_t, 32> privateKey{};
    if (!randomBytes(privateKey)) {
        return std::nullopt;
    }
    return fromPrivate(privateKey);
}

KeyExchange KeyExchange::fromPrivate(const std::array<std::uint8_t, 32>& privateKey) {
    KeyExchange exchange;
    exchange.private_ = privateKey;
    std::ranges::copy(kDerPrefix, exchange.publicDer_.begin());
    crypto_x25519_public_key(exchange.publicDer_.data() + kDerPrefix.size(), exchange.private_.data());
    return exchange;
}

KeyExchange::~KeyExchange() { crypto_wipe(private_.data(), private_.size()); }

std::optional<ExchangeResult> KeyExchange::asServer(std::span<const std::uint8_t> clientKeyDer,
                                                    const ExchangeContext& context) const {
    return complete(private_, clientKeyDer, publicDer_, clientKeyDer, context);
}

std::optional<ExchangeResult> KeyExchange::asClient(std::span<const std::uint8_t> serverKeyDer,
                                                    const ExchangeContext& context) const {
    return complete(private_, serverKeyDer, serverKeyDer, publicDer_, context);
}

bool sameSignature(std::span<const std::uint8_t, 32> left, std::span<const std::uint8_t, 32> right) noexcept {
    return crypto_verify32(left.data(), right.data()) == 0;
}

} // namespace basalt::wire::auth
