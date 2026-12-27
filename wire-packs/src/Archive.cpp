#include <basalt/wire/io/ZipReader.hpp>
#include <basalt/wire/io/ZipWriter.hpp>
#include <basalt/wire/packs/Pack.hpp>

#include <algorithm>
#include <string_view>

namespace basalt::wire::packs {
namespace {

constexpr std::size_t kMaxEntries = 60'000;
constexpr std::uint64_t kMaxEntry = 128ULL * 1024 * 1024;
constexpr std::uint64_t kMaxTotal = 768ULL * 1024 * 1024;

std::uint32_t le(const std::vector<std::uint8_t>& bytes, std::size_t at, int count) {
    std::uint32_t value = 0;
    for (int i = count - 1; i >= 0; --i) {
        value = (value << 8U) | bytes[at + static_cast<std::size_t>(i)];
    }
    return value;
}

// ZipReader inflates to whatever the directory claims, so the claims are bounded before it runs.
bool withinLimits(const std::vector<std::uint8_t>& zip) {
    if (zip.size() < 22) {
        return false;
    }
    const std::size_t floor = zip.size() > 22 + 65535 ? zip.size() - 22 - 65535 : 0;
    for (std::size_t end = zip.size() - 22 + 1; end-- > floor;) {
        if (le(zip, end, 4) != 0x06054b50) {
            continue;
        }
        const std::size_t count = le(zip, end + 10, 2);
        std::size_t at = le(zip, end + 16, 4);
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (at + 46 > zip.size() || le(zip, at, 4) != 0x02014b50) {
                return false;
            }
            const std::uint64_t size = le(zip, at + 24, 4);
            total += size;
            if (size > kMaxEntry || total > kMaxTotal) {
                return false;
            }
            at += 46U + le(zip, at + 28, 2) + le(zip, at + 30, 2) + le(zip, at + 32, 2);
        }
        return count <= kMaxEntries;
    }
    return false;
}

bool safeName(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string_view::npos ||
        name.find(':') != std::string_view::npos || name.find('\0') != std::string_view::npos) {
        return false;
    }
    for (std::size_t start = 0; start <= name.size();) {
        const std::size_t slash = std::min(name.find('/', start), name.size());
        const std::string_view part = name.substr(start, slash - start);
        if (part == ".." || part == "." || part.empty()) {
            return false;
        }
        start = slash + 1;
    }
    return true;
}

void stripTopFolder(PackArchive& pack) {
    if (pack.files.empty() || pack.files.contains("pack.mcmeta") || pack.files.contains("manifest.json")) {
        return;
    }
    const std::string& first = pack.files.begin()->first;
    const std::size_t slash = first.find('/');
    if (slash == std::string::npos) {
        return;
    }
    const std::string top = first.substr(0, slash + 1);
    const bool single =
        std::ranges::all_of(pack.files, [&](const auto& entry) { return entry.first.starts_with(top); });
    const bool rooted = pack.files.contains(top + "pack.mcmeta") || pack.files.contains(top + "manifest.json") ||
                        pack.files.lower_bound(top + "assets/") != pack.files.lower_bound(top + "assets0");
    if (!single || !rooted) {
        return;
    }
    PackArchive stripped;
    for (auto& [name, data] : pack.files) {
        stripped.files.emplace(name.substr(top.size()), std::move(data));
    }
    pack = std::move(stripped);
}

} // namespace

std::expected<PackArchive, std::string> readArchive(std::vector<std::uint8_t> zipBytes) {
    if (!withinLimits(zipBytes)) {
        return std::unexpected{"not a zip file, or larger than a resource pack may be"};
    }
    const auto zip = io::ZipReader::open(std::move(zipBytes));
    if (!zip) {
        return std::unexpected{"the zip file is damaged"};
    }
    PackArchive pack;
    for (const std::string& name : zip->entryNames()) {
        if (name.ends_with('/') || name.starts_with("__MACOSX/") || name.ends_with(".DS_Store")) {
            continue;
        }
        if (!safeName(name)) {
            return std::unexpected{"the zip file has an entry that points outside of it"};
        }
        auto data = zip->read(name);
        if (!data) {
            return std::unexpected{"an entry of the zip file cannot be read: " + name};
        }
        pack.files.insert_or_assign(name, std::move(*data));
    }
    stripTopFolder(pack);
    return pack;
}

std::vector<std::uint8_t> writeArchive(const PackArchive& pack) {
    io::ZipWriter zip;
    for (const auto& [name, data] : pack.files) {
        zip.add(name, data);
    }
    return zip.finish();
}

} // namespace basalt::wire::packs
