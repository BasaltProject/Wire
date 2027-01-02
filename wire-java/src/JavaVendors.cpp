#include "JavaSource.hpp"

#include <basalt/wire/common/json/Json.hpp>
#include <basalt/wire/java/JavaInstall.hpp>

#include <format>

namespace basalt::wire::java {
namespace {
#if defined(_WIN32)
constexpr std::string_view kSystem = "windows";
#elif defined(__APPLE__)
constexpr std::string_view kSystem = "mac";
#elif defined(__GLIBC__)
constexpr std::string_view kSystem = "linux";
#else
constexpr std::string_view kSystem = "alpine-linux";
#endif

#if defined(__x86_64__) || defined(_M_X64)
constexpr std::string_view kArchitecture = "x64";
#else
constexpr std::string_view kArchitecture = "aarch64";
#endif

constexpr std::size_t kMaxAnswer = 1024UL * 1024UL;

[[nodiscard]] const common::JsonValue* member(const common::JsonValue* value, std::string_view key) {
    const auto* object = value == nullptr ? nullptr : value->get<common::JsonObject>();
    return object == nullptr ? nullptr : object->find(key);
}

[[nodiscard]] std::string textMember(const common::JsonValue* value, std::string_view key) {
    const common::JsonValue* found = member(value, key);
    const auto* text = found == nullptr ? nullptr : found->get<std::string>();
    return text == nullptr ? std::string{} : *text;
}

[[nodiscard]] std::int64_t numberMember(const common::JsonValue* value, std::string_view key) {
    const common::JsonValue* found = member(value, key);
    const auto* number = found == nullptr ? nullptr : found->get<std::int64_t>();
    return number == nullptr ? 0 : *number;
}

[[nodiscard]] std::expected<common::JsonValue, std::string> fetchJson(const std::string& url) {
    const auto body = fetch(url, kMaxAnswer);
    if (!body.has_value()) {
        return std::unexpected(body.error());
    }
    auto parsed = common::parseJson({reinterpret_cast<const char*>(body->data()), body->size()});
    if (!parsed.has_value()) {
        return std::unexpected(url + " gave an answer that could not be understood");
    }
    return std::move(*parsed);
}

[[nodiscard]] const common::JsonValue* firstOf(const common::JsonValue& answer) {
    const auto* list = answer.get<std::vector<common::JsonValue>>();
    return list == nullptr || list->empty() ? nullptr : &list->front();
}
} // namespace

std::expected<JavaRelease, std::string> latestTemurin() {
    const auto answer = fetchJson(std::format("https://api.adoptium.net/v3/assets/latest/{}/hotspot?architecture={}&"
                                              "image_type=jre&os={}&vendor=eclipse",
                                              kJavaFeature, kArchitecture, kSystem));
    if (!answer.has_value()) {
        return std::unexpected(answer.error());
    }
    const common::JsonValue* release = firstOf(*answer);
    if (release == nullptr) {
        return std::unexpected(
            std::format("Eclipse Temurin has no Java {} for {} {}", kJavaFeature, kSystem, kArchitecture));
    }
    const common::JsonValue* package = member(member(release, "binary"), "package");
    return JavaRelease{.version = textMember(member(release, "version"), "openjdk_version"),
                       .archives = {{.name = textMember(package, "name"),
                                     .link = textMember(package, "link"),
                                     .checksum = textMember(package, "checksum"),
                                     .size = numberMember(package, "size"),
                                     .place = {}}}};
}

std::expected<JavaRelease, std::string> latestZulu() {
    constexpr std::string_view kPackages = "https://api.azul.com/metadata/v1/zulu/packages/";
    const auto listed = fetchJson(std::format("{}?java_version={}&os=windows&arch=aarch64&latest=true&"
                                              "release_status=ga&java_package_type=jre&archive_type=zip&"
                                              "javafx_bundled=false&crac_supported=false&availability_types=CA",
                                              kPackages, kJavaFeature));
    if (!listed.has_value()) {
        return std::unexpected(listed.error());
    }
    const std::string id = textMember(firstOf(*listed), "package_uuid");
    if (id.empty()) {
        return std::unexpected(std::format("Azul Zulu has no Java {} for this system", kJavaFeature));
    }
    const auto package = fetchJson(std::string{kPackages} + id);
    if (!package.has_value()) {
        return std::unexpected(package.error());
    }
    std::string version;
    if (const common::JsonValue* parts = member(&*package, "java_version")) {
        if (const auto* numbers = parts->get<std::vector<common::JsonValue>>()) {
            for (const common::JsonValue& part : *numbers) {
                const auto* number = part.get<std::int64_t>();
                version += (version.empty() ? "" : ".") + std::to_string(number == nullptr ? 0 : *number);
            }
        }
    }
    return JavaRelease{.version = version,
                       .archives = {{.name = textMember(&*package, "name"),
                                     .link = textMember(&*package, "download_url"),
                                     .checksum = textMember(&*package, "sha256_hash"),
                                     .size = numberMember(&*package, "size"),
                                     .place = {}}}};
}

JavaPublisher javaPublisher() {
#if defined(__ANDROID__)
    return {.name = "Termux", .folderPrefix = "termux-", .latest = latestTermux};
#elif defined(__FreeBSD__)
    // Libraries of one major release are not meant for another, so an upgraded system fetches its own
    return {.name = "the FreeBSD packages", .folderPrefix = "freebsd" + freeBsdMajor() + "-", .latest = latestFreeBsd};
#elif defined(_WIN32) && (defined(__aarch64__) || defined(_M_ARM64))
    return {.name = "Azul Zulu", .folderPrefix = "zulu-", .latest = latestZulu};
#elif defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
    return {.name = "Eclipse Temurin", .folderPrefix = "temurin-", .latest = latestTemurin};
#else
    return {};
#endif
}
} // namespace basalt::wire::java
