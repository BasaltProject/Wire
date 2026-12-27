#include <basalt/wire/holder/Link.hpp>

#include <algorithm>
#include <cstddef>

namespace basalt::wire::holder {
namespace {

constexpr std::size_t kMessageHeader = 6;
constexpr std::size_t kMaxMessage = std::size_t{64} * 1024;
constexpr std::size_t kMaxFrame = (std::size_t{1} << 21) - 1;

void putLength(std::vector<std::uint8_t>& into, std::size_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        into.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

[[nodiscard]] std::size_t takeLength(std::span<const std::uint8_t> bytes) {
    std::size_t value = 0;
    for (const std::uint8_t byte : bytes.first(4)) {
        value = (value << 8) | byte;
    }
    return value;
}

[[nodiscard]] std::vector<std::uint8_t> message(MessageKind kind, std::span<const std::uint8_t> payload) {
    std::vector<std::uint8_t> made{0, static_cast<std::uint8_t>(kind)};
    putLength(made, payload.size());
    made.insert(made.end(), payload.begin(), payload.end());
    return made;
}

} // namespace

std::vector<std::uint8_t> encodeKeys(const Keys& keys) {
    std::vector<std::uint8_t> payload;
    for (const auto* part : {&keys.inboundKey, &keys.inboundIv, &keys.outboundKey, &keys.outboundIv}) {
        payload.insert(payload.end(), part->begin(), part->end());
    }
    return message(MessageKind::Keys, payload);
}

std::vector<std::uint8_t> encodeHold(const Hold& hold) {
    std::vector<std::uint8_t> payload;
    for (const auto* part :
         {&hold.reconfigure, &hold.acknowledged, &hold.keepAlive, &hold.keepAliveReply, &hold.resume}) {
        putLength(payload, part->size());
        payload.insert(payload.end(), part->begin(), part->end());
    }
    return message(MessageKind::Hold, payload);
}

std::vector<std::uint8_t> encodeRelease() { return message(MessageKind::Release, {}); }

std::optional<Unit> nextUnit(std::span<const std::uint8_t> stream) {
    if (stream.empty()) {
        return std::nullopt;
    }
    if (stream[0] == 0) {
        if (stream.size() < kMessageHeader) {
            return std::nullopt;
        }
        const std::size_t length = takeLength(stream.subspan(2));
        if (length > kMaxMessage) {
            return Unit{};
        }
        if (stream.size() < kMessageHeader + length) {
            return std::nullopt;
        }
        return Unit{.size = kMessageHeader + length,
                    .message = Message{.kind = static_cast<MessageKind>(stream[1]),
                                       .payload = stream.subspan(kMessageHeader, length)}};
    }
    std::size_t length = 0;
    for (std::size_t index = 0; index < 3; index++) {
        if (index >= stream.size()) {
            return std::nullopt;
        }
        length |= static_cast<std::size_t>(stream[index] & 0x7F) << (7 * index);
        if ((stream[index] & 0x80) == 0) {
            const std::size_t size = index + 1 + length;
            if (length > kMaxFrame) {
                return Unit{};
            }
            return stream.size() < size ? std::nullopt : std::optional<Unit>{Unit{.size = size, .message = {}}};
        }
    }
    return Unit{};
}

std::optional<Keys> decodeKeys(std::span<const std::uint8_t> payload) {
    Keys keys;
    if (payload.size() != 64) {
        return std::nullopt;
    }
    std::size_t at = 0;
    for (auto* part : {&keys.inboundKey, &keys.inboundIv, &keys.outboundKey, &keys.outboundIv}) {
        std::ranges::copy(payload.subspan(at, part->size()), part->begin());
        at += part->size();
    }
    return keys;
}

std::optional<Hold> decodeHold(std::span<const std::uint8_t> payload) {
    Hold hold;
    for (auto* part : {&hold.reconfigure, &hold.acknowledged, &hold.keepAlive, &hold.keepAliveReply, &hold.resume}) {
        if (payload.size() < 4 || payload.size() - 4 < takeLength(payload)) {
            return std::nullopt;
        }
        const std::size_t length = takeLength(payload);
        part->assign(payload.begin() + 4, payload.begin() + 4 + static_cast<std::ptrdiff_t>(length));
        payload = payload.subspan(4 + length);
    }
    return payload.empty() ? std::optional<Hold>{std::move(hold)} : std::nullopt;
}

} // namespace basalt::wire::holder
