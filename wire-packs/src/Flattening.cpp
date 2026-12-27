#include "PackJson.hpp"
#include "Steps.hpp"

#include <algorithm>
#include <cctype>
#include <functional>

namespace basalt::wire::packs {
namespace {

std::string lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

using Rewrite = std::function<json::Value(std::string_view key, const std::string& value)>;

json::Value rewrite(const json::Value& value, std::string_view key, const Rewrite& leaf) {
    if (const auto* text = value.get<std::string>()) {
        return leaf(key, *text);
    }
    if (value.get<json::Array>() != nullptr) {
        json::Array out;
        for (const json::Value& entry : json::array(&value)) {
            out.push_back(rewrite(entry, key, leaf));
        }
        return json::arr(std::move(out));
    }
    if (const auto* map = value.get<json::Object>()) {
        json::Object out;
        for (std::size_t i = 0; i < map->size(); ++i) {
            const std::string& name = map->names()[i];
            // The members of `textures` are named by the pack, so their strings count as texture references.
            out.set(name, rewrite(map->values()[i], key == "textures" ? key : std::string_view{name}, leaf));
        }
        return json::obj(std::move(out));
    }
    return value;
}

void rewriteJson(PackArchive& pack, const std::string& folder, const Rewrite& leaf) {
    for (const std::string& name : namesUnder(pack, folder)) {
        if (!name.ends_with(".json")) {
            continue;
        }
        if (const auto parsed = json::parse(pack.files.at(name))) {
            pack.files.insert_or_assign(name, json::dump(rewrite(*parsed, "", leaf)));
        }
    }
}

// All names move at once, since the renames chain: grass to grass_block while tall_grass takes grass.
void renameStems(PackArchive& pack, const std::string& folder, const Renames& renames) {
    std::map<std::string, std::vector<std::uint8_t>> moved;
    for (const std::string& name : namesUnder(pack, folder)) {
        const std::string rest = name.substr(folder.size());
        const std::size_t dot = rest.find('.');
        const auto found = renames.find(rest.substr(0, dot));
        if (found == renames.end() || rest.find('/') != std::string::npos) {
            continue;
        }
        auto node = pack.files.extract(name);
        moved.insert_or_assign(folder + found->second + (dot == std::string::npos ? "" : rest.substr(dot)),
                               std::move(node.mapped()));
    }
    for (auto& [name, data] : moved) {
        pack.files.insert_or_assign(name, std::move(data));
    }
}

std::string renamed(const Renames& renames, const std::string& name) {
    const auto found = renames.find(name);
    return found == renames.end() ? name : found->second;
}

std::size_t pathStart(const std::string& id) {
    const std::size_t colon = id.find(':');
    return colon == std::string::npos ? 0 : colon + 1;
}

/// Maps `[namespace:]<from><name>` to `[namespace:]<to><new name>`.
std::optional<std::string> moveReference(const std::string& value, std::string_view from, std::string_view to,
                                         const Renames& renames) {
    const std::size_t start = pathStart(value);
    if (!std::string_view{value}.substr(start).starts_with(from)) {
        return std::nullopt;
    }
    const std::string name = value.substr(start + from.size());
    const bool vanilla = start == 0 || value.starts_with("minecraft:");
    return value.substr(0, start) + std::string{to} + (vanilla ? renamed(renames, name) : name);
}

void rewriteReferences(PackArchive& pack, bool up, const Renames& blocks, const Renames& items) {
    const std::string_view blockFrom = up ? "blocks/" : "block/";
    const std::string_view blockTo = up ? "block/" : "blocks/";
    const std::string_view itemFrom = up ? "items/" : "item/";
    const std::string_view itemTo = up ? "item/" : "items/";
    for (const std::string& space : namespaces(pack)) {
        rewriteJson(pack, "assets/" + space + "/models/", [&](std::string_view key, const std::string& value) {
            std::optional<std::string> moved;
            if (key == "textures" || key == "texture") {
                moved = moveReference(value, blockFrom, blockTo, blocks);
                if (!moved) {
                    moved = moveReference(value, itemFrom, itemTo, items);
                }
            } else if (key == "parent" || key == "model") {
                moved = moveReference(value, "block/", "block/", blocks);
                if (!moved && value != "item/generated" && value != "item/handheld") {
                    moved = moveReference(value, "item/", "item/", items);
                }
            }
            return json::str(moved ? std::move(*moved) : value);
        });
        // Before 1.13 a block state names its model without the `block/` folder.
        rewriteJson(pack, "assets/" + space + "/blockstates/", [&](std::string_view key, const std::string& value) {
            if (key != "model") {
                return json::str(value);
            }
            const std::size_t start = pathStart(value);
            const std::string name = value.substr(start);
            if (up) {
                return json::str(value.substr(0, start) + "block/" + renamed(blocks, name));
            }
            return name.starts_with("block/") ? json::str(value.substr(0, start) + renamed(blocks, name.substr(6)))
                                              : json::str(value);
        });
    }
}

void renameDefaultVariant(PackArchive& pack, std::string_view from, std::string_view to) {
    for (const std::string& name : namesUnder(pack, "assets/minecraft/blockstates/")) {
        const auto parsed = json::parse(pack.files.at(name));
        if (!parsed) {
            continue;
        }
        json::Object root = json::object(&*parsed);
        const json::Object& variants = json::object(root.find("variants"));
        if (const json::Value* variant = variants.find(from)) {
            json::Object edited = json::without(variants, from);
            edited.set(to, *variant);
            root.set("variants", json::obj(std::move(edited)));
            pack.files.insert_or_assign(name, json::dump(json::obj(std::move(root))));
        }
    }
}

json::Object readLines(const std::vector<std::uint8_t>& bytes) {
    json::Object out;
    const std::string text{bytes.begin(), bytes.end()};
    for (std::size_t start = text.starts_with("\xEF\xBB\xBF") ? 3 : 0; start < text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string line = text.substr(start, end - start);
        start = end + 1;
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        const std::size_t equals = line.find('=');
        if (equals != std::string::npos && !line.starts_with('#')) {
            out.set(line.substr(0, equals), json::str(line.substr(equals + 1)));
        }
    }
    return out;
}

void upgradeLanguages(PackArchive& pack) {
    const Renames keys = renamesOf(langTables().find("1_13"));
    const Renames later = renamesOf(langTables().find("1_14"));
    for (const std::string& space : namespaces(pack)) {
        const std::string folder = "assets/" + space + "/lang/";
        for (const std::string& name : namesUnder(pack, folder)) {
            if (!name.ends_with(".lang")) {
                continue;
            }
            const json::Object lines = readLines(pack.files.at(name));
            json::Object out;
            for (std::size_t i = 0; i < lines.size(); ++i) {
                out.set(renamed(later, renamed(keys, lines.names()[i])), lines.values()[i]);
            }
            const std::string stem = lower(name.substr(folder.size(), name.size() - folder.size() - 5));
            pack.files.erase(name);
            pack.files.insert_or_assign(folder + stem + ".json", json::dump(json::obj(std::move(out))));
        }
    }
}

void downgradeLanguages(PackArchive& pack, std::int32_t to) {
    const Renames keys = inverted(renamesOf(langTables().find("1_13")));
    for (const std::string& space : namespaces(pack)) {
        const std::string folder = "assets/" + space + "/lang/";
        for (const std::string& name : namesUnder(pack, folder)) {
            if (!name.ends_with(".json")) {
                continue;
            }
            const auto parsed = json::parse(pack.files.at(name));
            if (!parsed) {
                continue;
            }
            const json::Object& map = json::object(&*parsed);
            std::string text;
            for (std::size_t i = 0; i < map.size(); ++i) {
                text += renamed(keys, map.names()[i]) + '=';
                for (const char c : json::string(&map.values()[i])) {
                    text += c == '\n' ? ' ' : c;
                }
                text += '\n';
            }
            std::string stem = name.substr(folder.size(), name.size() - folder.size() - 5);
            // Before 1.11 the region part of a language code is upper case.
            if (const std::size_t underscore = stem.find('_'); to < 3 && underscore != std::string::npos) {
                for (std::size_t i = underscore; i < stem.size(); ++i) {
                    stem[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(stem[i])));
                }
            }
            pack.files.erase(name);
            pack.files.insert_or_assign(folder + stem + ".lang", std::vector<std::uint8_t>{text.begin(), text.end()});
        }
    }
}

const std::string kRoot = "assets/minecraft/";

void renameVanilla(PackArchive& pack, const Renames& blocks, const Renames& items, const Renames& entities) {
    renameStems(pack, kRoot + "textures/block/", blocks);
    renameStems(pack, kRoot + "textures/item/", items);
    renameStems(pack, kRoot + "models/block/", blocks);
    renameStems(pack, kRoot + "models/item/", items);
    renameStems(pack, kRoot + "blockstates/", blocks);
    renameStems(pack, kRoot + "textures/entity/", entities);
}

Renames flatteningRenames(const char* kind) { return renamesOf(json::object(renameTables().find(kind)).find("1_13")); }

} // namespace

void moveTextures(PackArchive& pack, const Renames& moves) {
    std::map<std::string, std::vector<std::uint8_t>> moved;
    for (const auto& [from, to] : moves) {
        for (const char* suffix : {".png", ".png.mcmeta"}) {
            auto node = pack.files.extract(kRoot + "textures/" + from + suffix);
            if (!node.empty()) {
                moved.insert_or_assign(kRoot + "textures/" + to + suffix, std::move(node.mapped()));
            }
        }
    }
    for (auto& [name, data] : moved) {
        pack.files.insert_or_assign(name, std::move(data));
    }
    for (const std::string& space : namespaces(pack)) {
        rewriteJson(pack, "assets/" + space + "/models/", [&](std::string_view key, const std::string& value) {
            if (key == "textures" || key == "texture") {
                const std::size_t start = pathStart(value);
                if (start == 0 || value.starts_with("minecraft:")) {
                    if (const auto found = moves.find(value.substr(start)); found != moves.end()) {
                        return json::str(value.substr(0, start) + found->second);
                    }
                }
            }
            return json::str(value);
        });
    }
}

void lowercasePaths(Context& context) {
    for (const std::string& name : namesUnder(context.pack, "assets/")) {
        move(context.pack, name, lower(name));
    }
    for (const std::string& space : namespaces(context.pack)) {
        for (const char* kind : {"models/", "blockstates/"}) {
            rewriteJson(
                context.pack, "assets/" + space + "/" + kind, [](std::string_view key, const std::string& value) {
                    const bool reference = key == "textures" || key == "texture" || key == "parent" || key == "model";
                    return json::str(reference ? lower(value) : value);
                });
        }
    }
}

void flatten(Context& context) {
    PackArchive& pack = context.pack;
    const Renames blocks = flatteningRenames("block");
    const Renames items = flatteningRenames("item");
    movePrefix(pack, kRoot + "mcpatcher/", kRoot + "optifine/");
    for (const std::string& space : namespaces(pack)) {
        const std::string assets = "assets/" + space + "/";
        movePrefix(pack, assets + "textures/blocks/", assets + "textures/block/");
        movePrefix(pack, assets + "textures/items/", assets + "textures/item/");
        movePrefix(pack, assets + "models/blocks/", assets + "models/block/");
    }
    rewriteReferences(pack, true, blocks, items);
    renameVanilla(pack, blocks, items, renamesOf(renameTables().find("entity")));
    renameDefaultVariant(pack, "normal", "");
    upgradeLanguages(pack);
}

void unflatten(Context& context, std::int32_t to) {
    PackArchive& pack = context.pack;
    const Renames blocks = inverted(flatteningRenames("block"));
    const Renames items = inverted(flatteningRenames("item"));
    rewriteReferences(pack, false, blocks, items);
    renameVanilla(pack, blocks, items, inverted(renamesOf(renameTables().find("entity"))));
    for (const std::string& space : namespaces(pack)) {
        const std::string assets = "assets/" + space + "/";
        movePrefix(pack, assets + "textures/block/", assets + "textures/blocks/");
        movePrefix(pack, assets + "textures/item/", assets + "textures/items/");
    }
    renameDefaultVariant(pack, "", "normal");
    downgradeLanguages(pack, to);
    if (hasUnder(pack, kRoot + "blockstates/")) {
        context.note("block states that depend on 1.13 properties are not rewritten for 1.12 and older clients");
    }
}

} // namespace basalt::wire::packs
