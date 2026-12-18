#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/// parity: ServerboundSetGameRulePacket, which names a rule up to 26.4 and numbers it from 26.4.1.
namespace basalt::wire::multiversion::java::gameRules {

inline constexpr std::int32_t kSetGameRuleId = 58;

/// The 26.4.1 body of a 26.4 one, leaving out rules 26.4.1 does not have; nothing when it is not well formed.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> numbered(std::span<const std::uint8_t> body);

/// The 26.4 body of a 26.4.1 one; nothing when it is not well formed.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> named(std::span<const std::uint8_t> body);

} // namespace basalt::wire::multiversion::java::gameRules
