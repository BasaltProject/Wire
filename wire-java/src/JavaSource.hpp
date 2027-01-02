#pragma once

#include "Tar.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::java {
/// Where the libraries that a Java expects from its system go, inside its `lib` folder.
inline constexpr std::string_view kBundledFolder = "bundled";

struct JavaArchive {
    std::string name;
    std::string link;
    /// A SHA-256 in hexadecimal, or the BLAKE2b of the FreeBSD packages as they write it ("2$...").
    std::string checksum;
    std::int64_t size = 0;
    /// Left empty for an archive that holds just a Java home in one folder.
    TarPlacement place;
};

struct JavaRelease {
    std::string version;
    std::vector<JavaArchive> archives;
    /// What is left to do in the unpacked home, if anything.
    std::expected<void, std::string> (*finish)(const std::filesystem::path& home) = nullptr;
};

/// Who publishes a portable Java for this system.
struct JavaPublisher {
    std::string name;
    std::string folderPrefix;
    std::expected<JavaRelease, std::string> (*latest)() = nullptr;
};

/// The publisher for this system; `latest` is null when nobody has one.
[[nodiscard]] JavaPublisher javaPublisher();

[[nodiscard]] std::expected<JavaRelease, std::string> latestTemurin();
[[nodiscard]] std::expected<JavaRelease, std::string> latestZulu();
[[nodiscard]] std::expected<JavaRelease, std::string> latestFreeBsd();
[[nodiscard]] std::expected<JavaRelease, std::string> latestTermux();

/// The major release of the FreeBSD this runs on, which names its package repository.
[[nodiscard]] std::string freeBsdMajor();

[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> fetch(std::string url, std::size_t maxBytes);

[[nodiscard]] bool matchesChecksum(std::span<const std::uint8_t> bytes, std::string_view checksum);

/// The tar inside a gzip, zstd or xz file or a Debian package, told apart by their first bytes.
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> tarOf(std::span<const std::uint8_t> archive);

/// Makes the libraries of a Termux Java look for each other inside `home`.
[[nodiscard]] std::expected<void, std::string> searchBesideJava(const std::filesystem::path& home);

/// Lets the libraries of a Java find `libjvm` by its name, which only musl needs help with.
[[nodiscard]] std::expected<void, std::string> nameLibjvm(const std::filesystem::path& libjvm);
} // namespace basalt::wire::java
