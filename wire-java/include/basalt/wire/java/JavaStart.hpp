#pragma once

#include <basalt/wire/common/JavaChoice.hpp>
#include <basalt/wire/common/logging/Logger.hpp>
#include <basalt/wire/java/JavaMachine.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::java {
inline constexpr std::string_view kDefaultJavaCache = ".basalt/java";

struct ShimFiles {
    std::string libjvm;
    std::string bootClasspath;
};

struct JavaStartRequest {
    common::JavaChoice choice;
    std::filesystem::path cache{kDefaultJavaCache};
    std::vector<std::string> classpath;
    /// Options the product itself needs on HotSpot.
    std::vector<std::string> hotspotOptions;
    /// The last resort; without it a failure to start HotSpot is final.
    std::optional<ShimFiles> shim;
};

/// Starts the best Java machine available: an installed one, then the portable one, then Shim.
[[nodiscard]] std::expected<std::unique_ptr<JavaMachine>, std::string> startJava(const JavaStartRequest& request,
                                                                                 const common::Logger& logger);
} // namespace basalt::wire::java
