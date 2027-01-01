#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace basalt::wire::java {
/// Where an entry goes, given its name without a leading slash; empty leaves it out.
using TarPlacement = std::function<std::filesystem::path(std::string_view name)>;

/// Unpacks a tar without its first path component, or as `place` says; an entry that leaves `target` is an error.
[[nodiscard]] std::expected<void, std::string>
unpackTar(std::span<const std::uint8_t> tar, const std::filesystem::path& target, const TarPlacement& place = {});

/// `name` without its first component, or empty when it is unsafe or has nothing left.
[[nodiscard]] std::filesystem::path strippedEntry(const std::string& name);
} // namespace basalt::wire::java
