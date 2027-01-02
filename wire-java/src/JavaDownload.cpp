#include "JavaSource.hpp"

#include <basalt/wire/auth/HttpsClient.hpp>
#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/io/ZipReader.hpp>
#include <basalt/wire/java/JavaInstall.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <system_error>

namespace basalt::wire::java {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kMaxArchiveBytes = 256UL * 1024UL * 1024UL;
constexpr int kMaxRedirects = 5;

[[nodiscard]] std::expected<void, std::string> unpackZip(std::vector<std::uint8_t> bytes, const fs::path& target) {
    const auto zip = io::ZipReader::open(std::move(bytes));
    if (!zip.has_value()) {
        return std::unexpected(std::string{"the archive is damaged"});
    }
    for (const std::string& name : zip->entryNames()) {
        if (name.ends_with('/')) {
            continue;
        }
        const fs::path relative = strippedEntry(name);
        const auto content = zip->read(name);
        if (relative.empty() || !content.has_value()) {
            return std::unexpected("the archive has an unusable entry: " + name);
        }
        const fs::path path = target / relative;
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        if (!io::fileIO::writeBytes(path.string(), *content)) {
            return std::unexpected("could not write " + path.string());
        }
    }
    return {};
}

[[nodiscard]] std::optional<JavaInstall> unpackedJava(const fs::path& cache, const std::string& prefix) {
    std::error_code error;
    std::vector<fs::path> folders;
    for (fs::directory_iterator it{cache, error}; !error && it != fs::directory_iterator{}; it.increment(error)) {
        const std::string name = it->path().filename().string();
        if (name.starts_with(prefix) && !name.ends_with(".part")) {
            folders.push_back(it->path());
        }
    }
    std::ranges::sort(folders, std::greater{});
    for (const fs::path& folder : folders) {
        if (auto install = inspectJavaHome(folder); install.has_value()) {
            return std::move(*install);
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::expected<void, std::string> unpack(std::vector<std::uint8_t> bytes, const JavaArchive& archive,
                                                      const fs::path& target) {
    if (archive.name.ends_with(".zip")) {
        return unpackZip(std::move(bytes), target);
    }
    const auto tar = tarOf(bytes);
    if (!tar.has_value()) {
        return std::unexpected(tar.error());
    }
    return unpackTar(*tar, target, archive.place);
}

[[nodiscard]] bool understood(const JavaRelease& release) {
    const bool plain = std::ranges::all_of(release.version, [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '+' ||
               c == '-' || c == '_';
    });
    return plain && !release.version.empty() && std::ranges::all_of(release.archives, [](const JavaArchive& archive) {
               return archive.link.starts_with("https://") && archive.checksum.size() >= 64;
           });
}
} // namespace

std::expected<std::vector<std::uint8_t>, std::string> fetch(std::string url, std::size_t maxBytes) {
    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        auto answer = auth::httpsGet(url, maxBytes);
        if (!answer.has_value()) {
            return std::unexpected("could not download " + url + ": " + answer.error().message);
        }
        if (answer->ok()) {
            return std::move(answer->body);
        }
        if (answer->status < 300 || answer->status >= 400 || !answer->location.starts_with("https://")) {
            return std::unexpected(std::format("could not download {}: HTTP {}", url, answer->status));
        }
        url = std::move(answer->location);
    }
    return std::unexpected("too many redirects from " + url);
}

std::expected<JavaInstall, std::string> portableJava(const fs::path& cache, const common::Logger& logger) {
    const JavaPublisher publisher = javaPublisher();
    if (publisher.latest == nullptr) {
        return std::unexpected(std::string{"there is no portable Java for this system"});
    }
    if (std::optional<JavaInstall> ready = unpackedJava(cache, publisher.folderPrefix)) {
        return std::move(*ready);
    }
    const std::expected<JavaRelease, std::string> release = publisher.latest();
    if (!release.has_value()) {
        return std::unexpected(release.error());
    }
    if (!understood(*release)) {
        return std::unexpected(publisher.name + " gave an answer that could not be understood");
    }
    std::int64_t size = 0;
    for (const JavaArchive& archive : release->archives) {
        size += archive.size;
    }
    logger.info([&] {
        return std::format("Downloading Java {} from {} ({} MB, once)...", release->version, publisher.name,
                           size / 1024 / 1024);
    });
    const fs::path folder = cache / (publisher.folderPrefix + release->version);
    const fs::path partial = fs::path{folder}.concat(".part");
    std::error_code error;
    fs::remove_all(partial, error);
    fs::create_directories(partial, error);
    for (const JavaArchive& archive : release->archives) {
        std::expected<std::vector<std::uint8_t>, std::string> bytes = fetch(archive.link, kMaxArchiveBytes);
        std::string failure;
        if (!bytes.has_value()) {
            failure = bytes.error();
        } else if (!matchesChecksum(*bytes, archive.checksum)) {
            failure = "the checksum of " + archive.name + " does not match the published one";
        } else if (const auto unpacked = unpack(std::move(*bytes), archive, partial); !unpacked.has_value()) {
            failure = archive.name + ": " + unpacked.error();
        }
        if (!failure.empty()) {
            fs::remove_all(partial, error);
            return std::unexpected(failure);
        }
    }
    if (release->finish != nullptr) {
        if (const auto finished = release->finish(partial); !finished.has_value()) {
            return std::unexpected(finished.error());
        }
    }
    fs::remove_all(folder, error);
    fs::rename(partial, folder, error);
    if (error) {
        return std::unexpected("could not move " + partial.string() + " into place");
    }
    return inspectJavaHome(folder);
}
} // namespace basalt::wire::java
