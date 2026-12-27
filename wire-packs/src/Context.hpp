#pragma once

#include <basalt/wire/packs/Pack.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace basalt::wire::packs {

struct Context {
    PackArchive& pack;
    std::vector<std::string>& notes;

    void note(std::string text) {
        if (std::ranges::find(notes, text) == notes.end()) {
            notes.push_back(std::move(text));
        }
    }
};

[[nodiscard]] inline std::vector<std::string> namesUnder(const PackArchive& pack, std::string_view prefix) {
    std::vector<std::string> names;
    for (auto entry = pack.files.lower_bound(std::string{prefix});
         entry != pack.files.end() && entry->first.starts_with(prefix); ++entry) {
        names.push_back(entry->first);
    }
    return names;
}

[[nodiscard]] inline bool hasUnder(const PackArchive& pack, const std::string& prefix) {
    const auto first = pack.files.lower_bound(prefix);
    return first != pack.files.end() && first->first.starts_with(prefix);
}

[[nodiscard]] inline std::vector<std::string> namespaces(const PackArchive& pack) {
    std::vector<std::string> found;
    for (const std::string& name : namesUnder(pack, "assets/")) {
        const std::size_t end = name.find('/', 7);
        if (end != std::string::npos && (found.empty() || found.back() != name.substr(7, end - 7))) {
            found.push_back(name.substr(7, end - 7));
        }
    }
    return found;
}

/// Moves one entry, replacing whatever was at `to`.
inline void move(PackArchive& pack, const std::string& from, const std::string& to) {
    auto node = pack.files.extract(from);
    if (node.empty()) {
        return;
    }
    pack.files.insert_or_assign(to, std::move(node.mapped()));
}

inline void copy(PackArchive& pack, const std::string& from, const std::string& to) {
    const auto found = pack.files.find(from);
    if (found != pack.files.end() && !pack.files.contains(to)) {
        pack.files.emplace(to, found->second);
    }
}

inline void movePrefix(PackArchive& pack, std::string_view from, std::string_view to) {
    for (const std::string& name : namesUnder(pack, from)) {
        move(pack, name, std::string{to} + name.substr(from.size()));
    }
}

inline void erasePrefix(PackArchive& pack, std::string_view prefix) {
    for (const std::string& name : namesUnder(pack, prefix)) {
        pack.files.erase(name);
    }
}

} // namespace basalt::wire::packs
