#include "Tables.hpp"

#include <basalt/wire/packs/PackTables.hpp>

#include <algorithm>

namespace basalt::wire::packs {
namespace {

json::Object load(std::string_view text) {
    const auto parsed = json::parse(text);
    return parsed ? json::object(&*parsed) : json::Object{};
}

void deepMerge(json::Object& into, const json::Object& more) {
    for (std::size_t i = 0; i < more.size(); ++i) {
        const json::Value* have = into.find(more.names()[i]);
        if (have == nullptr || more.values()[i].get<json::Object>() == nullptr) {
            into.set(more.names()[i], more.values()[i]);
            continue;
        }
        json::Object merged = json::object(have);
        deepMerge(merged, json::object(&more.values()[i]));
        into.set(more.names()[i], json::obj(std::move(merged)));
    }
}

json::Object load(std::string_view first, std::string_view second) {
    json::Object table = load(first);
    deepMerge(table, load(second));
    return table;
}

using Textures = std::map<std::string, std::vector<std::string>, std::less<>>;

std::string bedrockFolder(const std::string& path) {
    const std::size_t slash = path.find('/');
    const std::string root = path.substr(0, slash);
    const std::string_view mapped = root == "block" ? "blocks" : root == "item" ? "items" : root == "gui" ? "ui" : "";
    return mapped.empty() || slash == std::string::npos ? path : std::string{mapped} + path.substr(slash);
}

// A value without a folder stays in the folder of the key it is nested in.
void flattenInto(Textures& out, const json::Value& value, const std::string& key, const std::string& parent) {
    if (const auto* map = value.get<json::Object>()) {
        for (std::size_t i = 0; i < map->size(); ++i) {
            flattenInto(out, map->values()[i], key + "/" + map->names()[i], key);
        }
        return;
    }
    const json::Array single{value};
    const json::Array& list = value.get<json::Array>() != nullptr ? json::array(&value) : single;
    const std::string root = key.substr(0, key.find('/'));
    for (const json::Value& entry : list) {
        std::string path = parent.empty() ? json::string(&entry) : parent + "/" + json::string(&entry);
        if (path.find('/') == std::string::npos) {
            path = root + "/" + path;
        }
        out[key].push_back(bedrockFolder(path));
    }
}

} // namespace

const json::Object& renameTables() {
    static const json::Object kTable = load(tables::kRenamesJson);
    return kTable;
}

const json::Object& langTables() {
    static const json::Object kTable = load(tables::kLang1Json, tables::kLang2Json);
    return kTable;
}

const json::Object& sliceTables() {
    static const json::Object kTable = load(tables::kSlicesJson);
    return kTable;
}

const json::Array& textureMoves() {
    static const json::Array kTable = [] {
        const auto parsed = json::parse(tables::kMovesJson);
        return parsed ? json::array(&*parsed) : json::Array{};
    }();
    return kTable;
}

const Textures& bedrockTextures() {
    static const Textures kTable = [] {
        Textures out;
        const json::Object map = load(tables::kBedrockTextures1Json, tables::kBedrockTextures2Json);
        for (std::size_t i = 0; i < map.size(); ++i) {
            flattenInto(out, map.values()[i], map.names()[i], "");
        }
        return out;
    }();
    return kTable;
}

const Renames& bedrockSounds() {
    static const Renames kTable = [] {
        const json::Value table = json::obj(load(tables::kBedrockSoundsJson));
        return renamesOf(&table);
    }();
    return kTable;
}

Renames renamesOf(const json::Value* table) {
    Renames out;
    const json::Object& map = json::object(table);
    for (std::size_t i = 0; i < map.size(); ++i) {
        out.emplace(map.names()[i], json::string(&map.values()[i]));
    }
    return out;
}

Renames inverted(const Renames& renames) {
    Renames out;
    for (const auto& [from, to] : renames) {
        out.emplace(to, from);
    }
    return out;
}

} // namespace basalt::wire::packs
