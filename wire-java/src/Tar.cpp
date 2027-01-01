#include "Tar.hpp"

#include <basalt/wire/io/FileIO.hpp>

#include <algorithm>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace basalt::wire::java {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kBlock = 512;

[[nodiscard]] std::string textField(std::span<const std::uint8_t> field) {
    return {field.begin(), std::ranges::find(field, std::uint8_t{0})};
}

[[nodiscard]] std::optional<std::uint64_t> octalField(std::span<const std::uint8_t> field) {
    std::uint64_t value = 0;
    for (const std::uint8_t digit : field) {
        if (digit == ' ' || digit == 0) {
            continue;
        }
        if (digit < '0' || digit > '7') {
            return std::nullopt;
        }
        value = value * 8 + (digit - '0');
    }
    return value;
}

[[nodiscard]] std::string paxValue(std::string_view records, std::string_view key) {
    const std::string mark = " " + std::string{key} + "=";
    const std::size_t start = records.find(mark);
    if (start == std::string_view::npos) {
        return {};
    }
    const std::size_t from = start + mark.size();
    return std::string{records.substr(from, records.find('\n', from) - from)};
}

[[nodiscard]] bool staysInside(const fs::path& relative) {
    return !relative.empty() && !relative.has_root_path() && *relative.begin() != "..";
}

[[nodiscard]] fs::path placedEntry(const std::string& name, const TarPlacement& place) {
    const std::string clean = fs::path{name}.lexically_normal().relative_path().generic_string();
    return place(clean).lexically_normal();
}
} // namespace

fs::path strippedEntry(const std::string& name) {
    const fs::path whole{name};
    fs::path rest;
    bool first = true;
    for (const fs::path& part : whole.lexically_normal()) {
        if (first && part == ".") {
            continue;
        }
        if (!first) {
            rest /= part;
        }
        first = false;
    }
    const bool climbs = std::ranges::any_of(whole, [](const fs::path& part) { return part == ".."; });
    return climbs || whole.has_root_path() || !staysInside(rest) ? fs::path{} : rest;
}

std::expected<void, std::string> unpackTar(std::span<const std::uint8_t> tar, const fs::path& target,
                                           const TarPlacement& place) {
    std::string longName;
    std::string longLink;
    std::vector<std::pair<fs::path, fs::path>> links;
    std::error_code error;
    while (tar.size() >= kBlock && tar[0] != 0) {
        const std::span<const std::uint8_t> header = tar.first(kBlock);
        const std::optional<std::uint64_t> size = octalField(header.subspan(124, 12));
        const std::uint64_t mode = octalField(header.subspan(100, 8)).value_or(0644);
        const char type = static_cast<char>(header[156]);
        tar = tar.subspan(kBlock);
        if (!size.has_value() || *size > tar.size()) {
            return std::unexpected(std::string{"the archive is damaged"});
        }
        const std::span<const std::uint8_t> body = tar.first(static_cast<std::size_t>(*size));
        tar = tar.subspan(std::min<std::size_t>((body.size() + kBlock - 1) / kBlock * kBlock, tar.size()));
        if (type == 'L') {
            longName = textField(body);
            continue;
        }
        if (type == 'K') {
            longLink = textField(body);
            continue;
        }
        if (type == 'x') {
            const std::string_view records{reinterpret_cast<const char*>(body.data()), body.size()};
            longName = paxValue(records, "path");
            longLink = paxValue(records, "linkpath");
            continue;
        }
        if (type == 'g') {
            continue;
        }
        std::string name = std::exchange(longName, {});
        std::string link = std::exchange(longLink, {});
        if (name.empty()) {
            const std::string prefix = textField(header.subspan(345, 155));
            name = (prefix.empty() ? "" : prefix + "/") + textField(header.first(100));
        }
        if (link.empty()) {
            link = textField(header.subspan(157, 100));
        }
        const fs::path relative = place ? placedEntry(name, place) : strippedEntry(name);
        if (relative.empty()) {
            if (type == '5' || place) {
                continue;
            }
        }
        if (!staysInside(relative)) {
            return std::unexpected("the archive has an unsafe entry: " + name);
        }
        const fs::path path = target / relative;
        if (type == '5') {
            fs::create_directories(path, error);
            continue;
        }
        fs::create_directories(path.parent_path(), error);
        if (type == '2') {
            if (!staysInside((relative.parent_path() / link).lexically_normal()) || fs::path{link}.has_root_path()) {
                if (place) {
                    continue;
                }
                return std::unexpected("the archive has an unsafe link: " + name);
            }
            links.emplace_back(path, link);
            continue;
        }
        if (type != '0' && type != 0) {
            return std::unexpected("the archive has an unsupported entry: " + name);
        }
        if (!io::fileIO::writeBytes(path.string(), body)) {
            return std::unexpected("could not write " + path.string());
        }
        fs::permissions(path, static_cast<fs::perms>(mode & 0755), fs::perm_options::replace, error);
    }
    // Made last, so no file is ever written through a link of the archive
    for (const auto& [path, link] : links) {
        fs::create_symlink(link, path, error);
        if (error) {
            return std::unexpected("could not link " + path.string());
        }
    }
    return {};
}
} // namespace basalt::wire::java
