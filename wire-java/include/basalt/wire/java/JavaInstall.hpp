#pragma once

#include <basalt/wire/common/logging/Logger.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::java {
/// The Java release the plugin layers are compiled for and tested on.
inline constexpr int kJavaFeature = 25;

struct JavaInstall {
    std::filesystem::path home;
    std::filesystem::path libjvm;
    std::string version;
    std::string vendor;
};

/// Reads the `release` file of a Java home; the error says why this machine cannot be used here.
[[nodiscard]] std::expected<JavaInstall, std::string> inspectJavaHome(const std::filesystem::path& home);

/// Every usable Java of this computer, in the order to try them.
[[nodiscard]] std::vector<JavaInstall> findInstalledJava();

/// The portable Java under `cache`, downloaded and checked against its published checksum when missing.
[[nodiscard]] std::expected<JavaInstall, std::string> portableJava(const std::filesystem::path& cache,
                                                                   const common::Logger& logger);
} // namespace basalt::wire::java
