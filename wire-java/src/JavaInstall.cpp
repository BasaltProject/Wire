#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/java/JavaInstall.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <optional>
#include <system_error>

namespace basalt::wire::java {
namespace {
namespace fs = std::filesystem;

#if defined(_WIN32)
constexpr std::string_view kLibjvm = "bin/server/jvm.dll";
constexpr std::string_view kLauncher = "java.exe";
constexpr char kPathSeparator = ';';
#elif defined(__APPLE__)
constexpr std::string_view kLibjvm = "lib/server/libjvm.dylib";
constexpr std::string_view kLauncher = "java";
constexpr char kPathSeparator = ':';
#else
constexpr std::string_view kLibjvm = "lib/server/libjvm.so";
constexpr std::string_view kLauncher = "java";
constexpr char kPathSeparator = ':';
#endif

#if defined(__x86_64__) || defined(_M_X64)
constexpr std::array<std::string_view, 2> kArchitectures{"x86_64", "amd64"};
#else
constexpr std::array<std::string_view, 2> kArchitectures{"aarch64", "arm64"};
#endif

#if defined(__linux__) && !defined(__ANDROID__)
#ifdef __GLIBC__
constexpr std::string_view kLibc = "gnu";
#else
constexpr std::string_view kLibc = "musl";
#endif
#else
constexpr std::string_view kLibc;
#endif

// What plugins expect of a server's Java; a trimmed runtime without them would fail later and worse
constexpr std::array<std::string_view, 8> kModules{"java.desktop",    "java.instrument", "java.logging",
                                                   "java.management", "java.naming",     "java.net.http",
                                                   "java.sql",        "jdk.unsupported"};

[[nodiscard]] std::string releaseValue(std::string_view release, std::string_view key) {
    std::size_t start = 0;
    while (start < release.size()) {
        const std::size_t end = std::min(release.find('\n', start), release.size());
        std::string_view line = release.substr(start, end - start);
        start = end + 1;
        if (!line.starts_with(key) || line.size() <= key.size() || line[key.size()] != '=') {
            continue;
        }
        line.remove_prefix(key.size() + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == '"')) {
            line.remove_suffix(1);
        }
        if (!line.empty() && line.front() == '"') {
            line.remove_prefix(1);
        }
        return std::string{line};
    }
    return {};
}

[[nodiscard]] std::optional<fs::path> environmentPath(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr || *value == '\0' ? std::nullopt : std::optional{fs::path{value}};
}

void addChildren(std::vector<fs::path>& homes, const fs::path& folder) {
    std::error_code error;
    std::vector<fs::path> children;
    for (fs::directory_iterator it{folder, error}; !error && it != fs::directory_iterator{}; it.increment(error)) {
        children.push_back(it->path());
    }
    std::ranges::sort(children);
    homes.insert(homes.end(), children.begin(), children.end());
}

[[nodiscard]] std::vector<fs::path> candidateHomes() {
    std::vector<fs::path> homes;
    if (const auto home = environmentPath("JAVA_HOME")) {
        homes.push_back(*home);
    }
    if (const char* path = std::getenv("PATH"); path != nullptr) {
        std::string_view rest{path};
        while (!rest.empty()) {
            const std::size_t end = std::min(rest.find(kPathSeparator), rest.size());
            const fs::path launcher = fs::path{rest.substr(0, end)} / kLauncher;
            rest.remove_prefix(std::min(end + 1, rest.size()));
            std::error_code error;
            const fs::path real = fs::canonical(launcher, error);
            if (!error) {
                homes.push_back(real.parent_path().parent_path());
            }
        }
    }
#if defined(_WIN32)
    for (const char* variable : {"ProgramFiles", "LOCALAPPDATA"}) {
        if (const auto root = environmentPath(variable)) {
            for (const char* vendor : {"Eclipse Adoptium", "Java", "Microsoft", "Zulu", "Amazon Corretto", "BellSoft",
                                       "Programs/Eclipse Adoptium"}) {
                addChildren(homes, *root / vendor);
            }
        }
    }
#else
    const std::optional<fs::path> user = environmentPath("HOME");
#if defined(__APPLE__)
    addChildren(homes, "/Library/Java/JavaVirtualMachines");
    if (user.has_value()) {
        addChildren(homes, *user / "Library/Java/JavaVirtualMachines");
    }
    for (const char* prefix : {"/opt/homebrew/opt", "/usr/local/opt"}) {
        for (const char* formula : {"openjdk", "openjdk@25"}) {
            homes.push_back(fs::path{prefix} / formula / "libexec/openjdk.jdk");
        }
    }
#else
    for (const char* folder : {"/usr/lib/jvm", "/usr/java", "/opt/java", "/opt"}) {
        addChildren(homes, folder);
    }
    homes.emplace_back("/usr/local/openjdk25");
    if (const auto prefix = environmentPath("PREFIX")) {
        addChildren(homes, *prefix / "lib/jvm");
    }
#endif
    if (user.has_value()) {
        addChildren(homes, *user / ".sdkman/candidates/java");
        addChildren(homes, *user / ".jdks");
    }
#endif
    return homes;
}
} // namespace

std::expected<JavaInstall, std::string> inspectJavaHome(const fs::path& given) {
    std::error_code error;
    fs::path home = fs::canonical(given, error);
    if (error) {
        return std::unexpected(given.string() + " does not exist");
    }
    if (fs::is_directory(home / "Contents/Home", error)) {
        home /= "Contents/Home";
    }
    const std::optional<std::string> release = io::fileIO::readText((home / "release").string());
    if (!release.has_value()) {
        return std::unexpected(home.string() + " has no release file, so it is not a Java home");
    }
    JavaInstall install{.home = home,
                        .libjvm = (home / kLibjvm).make_preferred(),
                        .version = releaseValue(*release, "JAVA_VERSION"),
                        .vendor = releaseValue(*release, "IMPLEMENTOR")};
    int feature = 0;
    std::from_chars(install.version.data(), install.version.data() + install.version.size(), feature);
    if (feature != kJavaFeature) {
        return std::unexpected(home.string() + " is Java " + install.version + ", and Java " +
                               std::to_string(kJavaFeature) + " is needed");
    }
    const std::string architecture = releaseValue(*release, "OS_ARCH");
    if (!architecture.empty() && std::ranges::find(kArchitectures, architecture) == kArchitectures.end()) {
        return std::unexpected(home.string() + " is built for " + architecture);
    }
    const std::string libc = releaseValue(*release, "LIBC");
    if (!libc.empty() && !kLibc.empty() && libc != kLibc && libc != "default") {
        return std::unexpected(home.string() + " is built for the " + libc + " C library");
    }
    if (const std::string variant = releaseValue(*release, "JVM_VARIANT"); !variant.empty() && variant != "Hotspot") {
        return std::unexpected(home.string() + " runs on " + variant + " instead of HotSpot");
    }
    if (const std::string listed = releaseValue(*release, "MODULES"); !listed.empty()) {
        const std::string modules = " " + listed + " ";
        for (const std::string_view needed : kModules) {
            if (!modules.contains(" " + std::string{needed} + " ")) {
                return std::unexpected(home.string() + " lacks the module " + std::string{needed});
            }
        }
    }
    if (!fs::is_regular_file(install.libjvm, error)) {
        return std::unexpected(install.libjvm.string() + " does not exist");
    }
    return install;
}

std::vector<JavaInstall> findInstalledJava() {
    std::vector<JavaInstall> found;
    for (const fs::path& home : candidateHomes()) {
        std::expected<JavaInstall, std::string> install = inspectJavaHome(home);
        if (install.has_value() && std::ranges::none_of(found, [&install](const JavaInstall& other) {
                return other.libjvm == install->libjvm;
            })) {
            found.push_back(std::move(*install));
        }
    }
    return found;
}
} // namespace basalt::wire::java
