#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace basalt::wire::holder {

/// Both directions of the client's cipher, which the holder applies instead of the process it holds for.
struct Keys {
    std::array<std::uint8_t, 16> inboundKey{};
    std::array<std::uint8_t, 16> inboundIv{};
    std::array<std::uint8_t, 16> outboundKey{};
    std::array<std::uint8_t, 16> outboundIv{};
};

/// What it takes to carry one client over to a new process; every frame is whole and unencrypted.
struct Hold {
    std::vector<std::uint8_t> reconfigure;
    std::vector<std::uint8_t> acknowledged;
    std::vector<std::uint8_t> keepAlive;
    std::vector<std::uint8_t> keepAliveReply;
    std::vector<std::uint8_t> resume;
};

// A frame of length zero never occurs in the protocol, so it escapes these from the relayed stream.
[[nodiscard]] std::vector<std::uint8_t> encodeKeys(const Keys& keys);
[[nodiscard]] std::vector<std::uint8_t> encodeHold(const Hold& hold);
[[nodiscard]] std::vector<std::uint8_t> encodeRelease();

enum class MessageKind : std::uint8_t { Keys = 1, Hold = 2, Release = 3 };

struct Message {
    MessageKind kind = MessageKind::Release;
    std::span<const std::uint8_t> payload;
};

struct Unit {
    std::size_t size = 0;
    std::optional<Message> message;
};

/// The next whole frame or message at the front of a stream, or nothing until more arrives; size 0 means malformed.
[[nodiscard]] std::optional<Unit> nextUnit(std::span<const std::uint8_t> stream);

[[nodiscard]] std::optional<Keys> decodeKeys(std::span<const std::uint8_t> payload);
[[nodiscard]] std::optional<Hold> decodeHold(std::span<const std::uint8_t> payload);

} // namespace basalt::wire::holder
