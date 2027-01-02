#include "JavaSource.hpp"

#include <basalt/wire/common/json/Json.hpp>
#include <basalt/wire/io/Compression.hpp>
#include <basalt/wire/java/JavaInstall.hpp>

#include <algorithm>
#include <charconv>
#include <format>
#include <functional>
#include <optional>

#ifdef __FreeBSD__
#include <sys/utsname.h>
#endif

// The systems whose Java only comes in their own package repositories, split from the libraries it links to.
namespace basalt::wire::java {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kMaxIndex = 64UL * 1024UL * 1024UL;
constexpr std::string_view kTermux = "https://packages.termux.dev/apt/termux-main/";
constexpr std::string_view kTermuxPrefix = "data/data/com.termux/files/usr/";

struct Package {
    std::string name;
    std::string version;
    std::string link;
    std::string checksum;
    std::int64_t size = 0;
    std::vector<std::string> needs;
};

using Lookup = std::function<std::optional<Package>(std::string_view)>;

[[nodiscard]] std::expected<std::vector<Package>, std::string>
withNeeds(std::vector<std::string> names, const Lookup& find, bool (*skipped)(std::string_view)) {
    std::vector<Package> packages;
    for (std::size_t index = 0; index < names.size(); ++index) {
        std::optional<Package> package = find(names[index]);
        if (!package.has_value()) {
            return std::unexpected("the package index has no " + names[index]);
        }
        for (const std::string& need : package->needs) {
            if (!skipped(need) && std::ranges::find(names, need) == names.end()) {
                names.push_back(need);
            }
        }
        packages.push_back(std::move(*package));
    }
    return packages;
}

[[nodiscard]] bool isLibrary(std::string_view name) {
    return !name.contains('/') && (name.ends_with(".so") || name.contains(".so."));
}

[[nodiscard]] TarPlacement librariesOf(std::string folder) {
    return [folder = std::move(folder)](std::string_view name) -> fs::path {
        if (!name.starts_with(folder) || !isLibrary(name.substr(folder.size()))) {
            return {};
        }
        return fs::path{"lib"} / kBundledFolder / name.substr(folder.size());
    };
}

[[nodiscard]] JavaRelease releaseOf(std::vector<Package> packages,
                                    const std::function<TarPlacement(const Package&)>& place) {
    JavaRelease release{.version = packages.front().version, .archives = {}};
    for (Package& package : packages) {
        TarPlacement placement = place(package);
        release.archives.push_back({.name = std::move(package.name),
                                    .link = std::move(package.link),
                                    .checksum = std::move(package.checksum),
                                    .size = package.size,
                                    .place = std::move(placement)});
    }
    return release;
}

[[nodiscard]] std::string freeBsdPlatform() {
#if defined(__x86_64__)
    constexpr std::string_view kArchitecture = "amd64";
#else
    constexpr std::string_view kArchitecture = "aarch64";
#endif
    return std::format("FreeBSD:{}:{}", freeBsdMajor(), kArchitecture);
}

[[nodiscard]] std::optional<Package> freeBsdPackage(std::string_view index, std::string_view name,
                                                    const std::string& repository) {
    const std::string start = std::format("{{\"name\":\"{}\",", name);
    std::size_t at = index.starts_with(start) ? 0 : index.find("\n" + start);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    at += index[at] == '\n' ? 1 : 0;
    const auto parsed = common::parseJson(index.substr(at, index.find('\n', at) - at));
    const auto* entry = parsed.has_value() ? parsed->get<common::JsonObject>() : nullptr;
    if (entry == nullptr) {
        return std::nullopt;
    }
    const auto text = [entry](std::string_view key) {
        const common::JsonValue* value = entry->find(key);
        const auto* found = value == nullptr ? nullptr : value->get<std::string>();
        return found == nullptr ? std::string{} : *found;
    };
    Package package{.name = std::string{name},
                    .version = text("version"),
                    .link = repository + text("repopath"),
                    .checksum = text("sum"),
                    .size = 0,
                    .needs = {}};
    if (const common::JsonValue* size = entry->find("pkgsize"); size != nullptr && size->get<std::int64_t>()) {
        package.size = *size->get<std::int64_t>();
    }
    if (const common::JsonValue* needs = entry->find("deps"); needs != nullptr) {
        if (const auto* table = needs->get<common::JsonObject>()) {
            package.needs = table->names();
        }
    }
    return package;
}

[[nodiscard]] std::optional<Package> termuxPackage(std::string_view index, std::string_view name) {
    const std::string start = std::format("Package: {}\n", name);
    std::size_t at = index.starts_with(start) ? 0 : index.find("\n" + start);
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    at += index[at] == '\n' ? 1 : 0;
    const std::string_view entry = index.substr(at, index.find("\n\n", at) - at);
    const auto field = [entry](std::string_view key) -> std::string_view {
        const std::string mark = std::format("\n{}: ", key);
        const std::size_t from = entry.find(mark);
        return from == std::string_view::npos
                   ? std::string_view{}
                   : entry.substr(from + mark.size(), entry.find('\n', from + 1) - from - mark.size());
    };
    Package package{.name = std::string{name},
                    .version = std::string{field("Version")},
                    .link = std::string{kTermux} + std::string{field("Filename")},
                    .checksum = std::string{field("SHA256")},
                    .size = 0,
                    .needs = {}};
    const std::string_view size = field("Size");
    std::from_chars(size.data(), size.data() + size.size(), package.size);
    std::string_view needs = field("Depends");
    while (!needs.empty()) {
        const std::size_t end = std::min(needs.find(", "), needs.size());
        const std::string_view need = needs.substr(0, end);
        package.needs.emplace_back(need.substr(0, need.find(' ')));
        needs.remove_prefix(std::min(end + 2, needs.size()));
    }
    return package;
}

// Tools of the packages that Java never loads
[[nodiscard]] bool skippedOnFreeBsd(std::string_view name) {
    return name.starts_with("py") || name == "javavmwrapper" || name == "indexinfo";
}

// Sound, which a server has no use for; the X11 libraries stay, because the fonts link to them
[[nodiscard]] bool skippedOnTermux(std::string_view name) {
    return name == "alsa-plugins" || name == "ca-certificates";
}

[[nodiscard]] TarPlacement termuxPlacement(const Package& package) {
    if (package.name == "ca-certificates-java") {
        return [](std::string_view name) -> fs::path {
            return name == std::string{kTermuxPrefix} + "etc/tls/certs/java/cacerts" ? fs::path{"lib/security/cacerts"}
                                                                                     : fs::path{};
        };
    }
    if (!package.name.starts_with("openjdk-")) {
        return librariesOf(std::string{kTermuxPrefix} + "lib/");
    }
    return [home = std::format("{}lib/jvm/java-{}-openjdk/", kTermuxPrefix, kJavaFeature)](
               std::string_view name) -> fs::path {
        if (!name.starts_with(home)) {
            return {};
        }
        name.remove_prefix(home.size());
        const bool unused = name.starts_with("jmods/") || name.starts_with("include/") || name.starts_with("man/") ||
                            name.starts_with("demo/") || name == "lib/src.zip" || name == "lib/security/cacerts";
        return unused ? fs::path{} : fs::path{name};
    };
}
} // namespace

std::string freeBsdMajor() {
#ifdef __FreeBSD__
    utsname system{};
    uname(&system);
    const std::string_view release{system.release};
    return std::string{release.substr(0, release.find('.'))};
#else
    return "14";
#endif
}

std::expected<JavaRelease, std::string> latestFreeBsd() {
    const std::string repository = "https://pkg.freebsd.org/" + freeBsdPlatform() + "/latest/";
    const auto packed = fetch(repository + "packagesite.pkg", kMaxIndex);
    if (!packed.has_value()) {
        return std::unexpected(packed.error());
    }
    const auto tar = tarOf(*packed);
    if (!tar.has_value()) {
        return std::unexpected("packagesite.pkg: " + tar.error());
    }
    const std::string java = std::format("openjdk{}-jre-headless", kJavaFeature);
    const std::string_view index{reinterpret_cast<const char*>(tar->data()), tar->size()};
    auto packages = withNeeds(
        {java}, [&](std::string_view name) { return freeBsdPackage(index, name, repository); }, skippedOnFreeBsd);
    if (!packages.has_value()) {
        return std::unexpected(packages.error());
    }
    return releaseOf(std::move(*packages), [&java](const Package& package) -> TarPlacement {
        if (package.name != java) {
            return librariesOf("usr/local/lib/");
        }
        return [home = "usr/local/" + java + "/"](std::string_view name) -> fs::path {
            return name.starts_with(home) ? fs::path{name.substr(home.size())} : fs::path{};
        };
    });
}

std::expected<JavaRelease, std::string> latestTermux() {
#if defined(__x86_64__)
    constexpr std::string_view kArchitecture = "x86_64";
#else
    constexpr std::string_view kArchitecture = "aarch64";
#endif
    const auto packed =
        fetch(std::format("{}dists/stable/main/binary-{}/Packages.gz", kTermux, kArchitecture), kMaxIndex);
    if (!packed.has_value()) {
        return std::unexpected(packed.error());
    }
    const auto text = io::gzip::decompress(*packed);
    if (!text.has_value()) {
        return std::unexpected(std::string{"the package index of Termux is damaged"});
    }
    const std::string_view index{reinterpret_cast<const char*>(text->data()), text->size()};
    const std::string java = std::format("openjdk-{}", kJavaFeature);
    auto packages = withNeeds(
        {java, java + "-x", "libc++"}, [index](std::string_view name) { return termuxPackage(index, name); },
        skippedOnTermux);
    if (!packages.has_value()) {
        return std::unexpected(packages.error());
    }
    JavaRelease release = releaseOf(std::move(*packages), termuxPlacement);
    release.finish = searchBesideJava;
    return release;
}
} // namespace basalt::wire::java
