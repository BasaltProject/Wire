#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::common {
/// What the configuration says about the Java that plugins run on; products built without Java read it too.
struct JavaChoice {
    /// "auto", "system", "download", "shim", or the absolute path of a Java home.
    std::string runtime = "auto";
    /// The operator's own machine options, such as -Xmx4G; only HotSpot takes them.
    std::vector<std::string> options;

    friend bool operator==(const JavaChoice&, const JavaChoice&) = default;

    [[nodiscard]] static bool isNamed(std::string_view runtime) {
        return runtime == "auto" || runtime == "system" || runtime == "download" || runtime == "shim";
    }

    [[nodiscard]] static bool isValid(std::string_view runtime) {
        return isNamed(runtime) || std::filesystem::path{runtime}.is_absolute();
    }
};
} // namespace basalt::wire::common
