#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace basalt::wire::packs {

enum class Edition { Java, Bedrock };

struct PackArchive {
    std::map<std::string, std::vector<std::uint8_t>> files;
};

/// Strips a single top folder; refuses traversal names and archives over the size limits.
[[nodiscard]] std::expected<PackArchive, std::string> readArchive(std::vector<std::uint8_t> zipBytes);

/// The same entries always give the same bytes.
[[nodiscard]] std::vector<std::uint8_t> writeArchive(const PackArchive& pack);

struct PackInfo {
    Edition edition = Edition::Java;
    /// The newest Java format the pack declares; zero for Bedrock.
    std::int32_t packFormat = 0;
    std::string name;
    std::string description;
    std::string uuid;
    std::array<std::int32_t, 3> version{1, 0, 0};
};

[[nodiscard]] std::optional<PackInfo> inspect(const PackArchive& pack);

/// True when a Java pack already declares `packFormat`, so its own bytes can be sent as they are.
[[nodiscard]] bool supportsJavaFormat(const PackArchive& pack, std::int32_t packFormat);

struct Conversion {
    PackArchive pack;
    /// What could not be converted, one line each.
    std::vector<std::string> notes;
};

/// The resource pack format of a client protocol, from 47 (1.8) on.
[[nodiscard]] std::int32_t javaPackFormat(std::int32_t protocolVersion);

/// `source` may be a Java pack of any version or a Bedrock pack.
[[nodiscard]] Conversion toJava(const PackArchive& source, std::int32_t packFormat);

struct BedrockTarget {
    std::string name;
    std::string uuid;
    std::string moduleUuid;
    std::array<std::int32_t, 3> version{1, 0, 0};
};

/// A Bedrock source keeps its files and only takes the identity of `target`, when it names one.
[[nodiscard]] Conversion toBedrock(const PackArchive& source, const BedrockTarget& target);

/// Java packs already converted to one format; the first has the highest priority.
[[nodiscard]] Conversion mergeJava(std::span<const PackArchive> packs);

} // namespace basalt::wire::packs
