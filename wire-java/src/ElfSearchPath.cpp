#include "JavaSource.hpp"

#include <basalt/wire/io/FileIO.hpp>

#ifdef __ANDROID__
#include <algorithm>
#include <cstring>
#include <elf.h>
#include <fstream>
#include <optional>
#include <system_error>
#endif

namespace basalt::wire::java {
#ifdef __ANDROID__
namespace {
namespace fs = std::filesystem;

template <typename T>
[[nodiscard]] std::optional<T> readAt(std::span<const std::uint8_t> file, std::uint64_t offset) {
    if (offset > file.size() || file.size() - offset < sizeof(T)) {
        return std::nullopt;
    }
    T value;
    std::memcpy(&value, file.data() + offset, sizeof(T));
    return value;
}

[[nodiscard]] std::optional<std::uint64_t> searchPathOffset(std::span<const std::uint8_t> file) {
    const auto header = readAt<Elf64_Ehdr>(file, 0);
    if (!header.has_value() || std::memcmp(header->e_ident, ELFMAG, SELFMAG) != 0) {
        return std::nullopt;
    }
    std::vector<Elf64_Phdr> loads;
    std::optional<Elf64_Phdr> dynamic;
    for (std::uint64_t index = 0; index < header->e_phnum; ++index) {
        const auto segment = readAt<Elf64_Phdr>(file, header->e_phoff + index * sizeof(Elf64_Phdr));
        if (segment.has_value() && segment->p_type == PT_LOAD) {
            loads.push_back(*segment);
        } else if (segment.has_value() && segment->p_type == PT_DYNAMIC) {
            dynamic = segment;
        }
    }
    std::optional<std::uint64_t> strings;
    std::optional<std::uint64_t> path;
    for (std::uint64_t at = 0; dynamic.has_value() && at < dynamic->p_filesz; at += sizeof(Elf64_Dyn)) {
        const auto entry = readAt<Elf64_Dyn>(file, dynamic->p_offset + at);
        if (!entry.has_value() || entry->d_tag == DT_NULL) {
            break;
        }
        if (entry->d_tag == DT_STRTAB) {
            strings = entry->d_un.d_ptr;
        } else if (entry->d_tag == DT_RUNPATH) {
            path = entry->d_un.d_val;
        }
    }
    if (!strings.has_value() || !path.has_value()) {
        return std::nullopt;
    }
    for (const Elf64_Phdr& load : loads) {
        if (*strings >= load.p_vaddr && *strings - load.p_vaddr < load.p_filesz) {
            return load.p_offset + (*strings - load.p_vaddr) + *path;
        }
    }
    return std::nullopt;
}
} // namespace

// Termux links with the absolute folders of its own installation, and Android never searches anywhere else
std::expected<void, std::string> searchBesideJava(const fs::path& home) {
    const fs::path libraries = home / "lib";
    const fs::path bundled = libraries / kBundledFolder;
    for (const auto& [folder, search] :
         {std::pair{libraries, "$ORIGIN:$ORIGIN/bundled"},
          std::pair{libraries / "server", "$ORIGIN/..:$ORIGIN/../bundled"}, std::pair{bundled, "$ORIGIN"},
          std::pair{home / "bin", "$ORIGIN/../lib:$ORIGIN/../lib/bundled"}}) {
        std::error_code error;
        for (fs::directory_iterator it{folder, error}; !error && it != fs::directory_iterator{}; it.increment(error)) {
            if (it->is_symlink() || !it->is_regular_file()) {
                continue;
            }
            std::optional<std::vector<std::uint8_t>> file = io::fileIO::readBytes(it->path().string());
            const auto offset = file.has_value() ? searchPathOffset(*file) : std::nullopt;
            if (!offset.has_value() || *offset >= file->size()) {
                continue;
            }
            const auto from = file->begin() + static_cast<std::ptrdiff_t>(*offset);
            const auto room = static_cast<std::size_t>(std::find(from, file->end(), std::uint8_t{0}) - from);
            std::string wanted{search};
            if (room < wanted.size()) {
                return std::unexpected("no room for the search path of " + it->path().string());
            }
            wanted.resize(room, '\0');
            std::fstream out{it->path(), std::ios::binary | std::ios::in | std::ios::out};
            out.seekp(static_cast<std::streamoff>(*offset));
            out.write(wanted.data(), static_cast<std::streamsize>(wanted.size()));
            if (!out.flush()) {
                return std::unexpected("could not write " + it->path().string());
            }
        }
    }
    return {};
}
#else
std::expected<void, std::string> searchBesideJava(const std::filesystem::path& /*home*/) { return {}; }
#endif
} // namespace basalt::wire::java
