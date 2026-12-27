#include "PackJson.hpp"
#include "Slicing.hpp"
#include "Steps.hpp"
#include "Tables.hpp"

#include <algorithm>
#include <array>
#include <ranges>
#include <set>

namespace basalt::wire::packs {
namespace {

const std::string kTextures = "assets/minecraft/textures/";

void cut(Context& context, const char* table, const std::string& folder, bool keep) {
    if (const json::Value* atlas = sliceTables().find(table)) {
        sliceAtlas(context, *atlas, kTextures + folder, keep);
    }
}

void join(Context& context, const char* table, const std::string& folder) {
    if (const json::Value* atlas = sliceTables().find(table)) {
        composeAtlas(context, *atlas, kTextures + folder);
    }
}

void renameTextures(Context& context, const char* version, bool up) {
    Renames textures;
    for (const char* kind : {"block", "item"}) {
        Renames renames = renamesOf(json::object(renameTables().find(kind)).find(version));
        if (!up) {
            renames = inverted(renames);
        }
        const std::string models = "assets/minecraft/models/" + std::string{kind} + "/";
        for (const auto& [from, to] : renames) {
            move(context.pack, models + from + ".json", models + to + ".json");
            textures.emplace(std::string{kind} + "/" + from, std::string{kind} + "/" + to);
        }
    }
    moveTextures(context.pack, textures);
}

void followMoves(Context& context, std::int32_t from, std::int32_t to) {
    const bool up = to > from;
    const auto apply = [&](const json::Value& row) {
        const json::Array& parts = json::array(&row);
        const auto format = parts.size() == 2 ? json::number(parts.data()) : std::nullopt;
        if (!format || *format <= std::min(from, to) || *format > std::max(from, to)) {
            return;
        }
        const Renames moves = renamesOf(&parts[1]);
        moveTextures(context.pack, up ? moves : inverted(moves));
    };
    if (up) {
        std::ranges::for_each(textureMoves(), apply);
    } else {
        std::ranges::for_each(textureMoves() | std::views::reverse, apply);
    }
}

// Format 4 is shared by 1.13 and 1.14, so the 1.14 files are added next to the old ones.
void addVillageNames(Context& context) {
    cut(context, "particles", "particle/", true);
    cut(context, "paintings", "painting/", true);
    cut(context, "mob_effect", "", true);
    for (const char* kind : {"block", "item"}) {
        const std::string folder = kTextures + kind + "/";
        for (const auto& [from, to] : renamesOf(json::object(renameTables().find(kind)).find("1_14"))) {
            copy(context.pack, folder + from + ".png", folder + to + ".png");
        }
    }
}

struct Path {
    const char* before;
    const char* after;
};

constexpr std::array<Path, 16> kEquipment{{
    {"models/armor/chainmail_layer_1", "entity/equipment/humanoid/chainmail"},
    {"models/armor/chainmail_layer_2", "entity/equipment/humanoid_leggings/chainmail"},
    {"models/armor/diamond_layer_1", "entity/equipment/humanoid/diamond"},
    {"models/armor/diamond_layer_2", "entity/equipment/humanoid_leggings/diamond"},
    {"models/armor/gold_layer_1", "entity/equipment/humanoid/gold"},
    {"models/armor/gold_layer_2", "entity/equipment/humanoid_leggings/gold"},
    {"models/armor/iron_layer_1", "entity/equipment/humanoid/iron"},
    {"models/armor/iron_layer_2", "entity/equipment/humanoid_leggings/iron"},
    {"models/armor/netherite_layer_1", "entity/equipment/humanoid/netherite"},
    {"models/armor/netherite_layer_2", "entity/equipment/humanoid_leggings/netherite"},
    {"models/armor/leather_layer_1", "entity/equipment/humanoid/leather"},
    {"models/armor/leather_layer_2", "entity/equipment/humanoid_leggings/leather"},
    {"models/armor/leather_layer_1_overlay", "entity/equipment/humanoid/leather_overlay"},
    {"models/armor/leather_layer_2_overlay", "entity/equipment/humanoid_leggings/leather_overlay"},
    {"models/armor/turtle_layer_1", "entity/equipment/humanoid/turtle_scute"},
    {"entity/elytra", "entity/equipment/wings/elytra"},
}};

constexpr std::array<Path, 2> kCelestial{
    {{"environment/sun", "environment/celestial/sun"}, {"environment/end_flash", "environment/celestial/end_flash"}}};

void relocate(Context& context, std::span<const Path> paths, bool up) {
    for (const Path& path : paths) {
        for (const char* suffix : {".png", ".png.mcmeta"}) {
            move(context.pack, kTextures + (up ? path.before : path.after) + suffix,
                 kTextures + (up ? path.after : path.before) + suffix);
        }
    }
}

// Since 1.19.3 only listed folders reach the atlas, so a pack's own texture folders must be listed.
void listTextureFolders(Context& context, std::int32_t to) {
    constexpr std::array<std::string_view, 15> kKnown{"block", "item",     "entity",   "gui",         "particle",
                                                      "misc",  "font",     "painting", "models",      "mob_effect",
                                                      "map",   "colormap", "effect",   "environment", "trims"};
    std::set<std::string> folders;
    for (const std::string& space : namespaces(context.pack)) {
        const std::string prefix = "assets/" + space + "/textures/";
        for (const std::string& name : namesUnder(context.pack, prefix)) {
            const std::size_t slash = name.find('/', prefix.size());
            if (slash != std::string::npos) {
                std::string folder = name.substr(prefix.size(), slash - prefix.size());
                if (std::ranges::find(kKnown, folder) == kKnown.end()) {
                    folders.insert(std::move(folder));
                }
            }
        }
    }
    if (folders.empty()) {
        return;
    }
    std::vector<std::string> atlases{"assets/minecraft/atlases/blocks.json"};
    if (to >= 75) {
        atlases.emplace_back("assets/minecraft/atlases/items.json");
    }
    for (const std::string& atlas : atlases) {
        json::Array sources;
        if (const auto file = context.pack.files.find(atlas); file != context.pack.files.end()) {
            if (const auto parsed = json::parse(file->second)) {
                sources = json::array(json::object(&*parsed).find("sources"));
            }
        }
        for (const std::string& folder : folders) {
            const json::Value source = json::obj(json::make({{"type", json::str("directory")},
                                                             {"source", json::str(folder)},
                                                             {"prefix", json::str(folder + "/")}}));
            if (std::ranges::find(sources, source) == sources.end()) {
                sources.push_back(source);
            }
        }
        context.pack.files.insert_or_assign(
            atlas, json::dump(json::obj(json::make({{"sources", json::arr(std::move(sources))}}))));
    }
}

void upward(Context& context, std::int32_t from, std::int32_t to) {
    const auto crosses = [&](std::int32_t format) { return from < format && to >= format; };
    if (crosses(3)) {
        lowercasePaths(context);
    }
    if (crosses(4)) {
        flatten(context);
        addVillageNames(context);
    }
    if (crosses(5)) {
        if (from >= 4) {
            addVillageNames(context);
        }
        splitChests(context);
    }
    if (crosses(7)) {
        renameTextures(context, "1_17", true);
    }
    if (crosses(9)) {
        renameTextures(context, "1_19", true);
    }
    if (crosses(18)) {
        for (const json::Value& atlas : json::array(sliceTables().find("gui"))) {
            sliceAtlas(context, atlas, kTextures + "gui/", false);
        }
    }
    if (crosses(22)) {
        renameTextures(context, "1_20_3", true);
    }
    if (crosses(32)) {
        cut(context, "map_icons", "map/", false);
    }
    if (crosses(42)) {
        relocate(context, kEquipment, true);
    }
    if (crosses(46)) {
        upgradeItemModels(context);
    }
    if (crosses(75)) {
        relocate(context, kCelestial, true);
        cut(context, "moon_phases", "environment/", false);
    }
    if (crosses(12) || crosses(75)) {
        listTextureFolders(context, to);
    }
}

void downward(Context& context, std::int32_t from, std::int32_t to) {
    const auto crosses = [&](std::int32_t format) { return to < format && from >= format; };
    if (crosses(75)) {
        relocate(context, kCelestial, false);
        join(context, "moon_phases", "environment/");
    }
    if (crosses(46)) {
        downgradeItemModels(context);
    }
    if (crosses(42)) {
        relocate(context, kEquipment, false);
    }
    if (crosses(32)) {
        join(context, "map_icons", "map/");
    }
    if (crosses(22)) {
        renameTextures(context, "1_20_3", false);
    }
    if (crosses(18)) {
        for (const json::Value& atlas : json::array(sliceTables().find("gui"))) {
            composeAtlas(context, atlas, kTextures + "gui/");
        }
    }
    if (crosses(9)) {
        renameTextures(context, "1_19", false);
    }
    if (crosses(7)) {
        renameTextures(context, "1_17", false);
    }
    if (crosses(5)) {
        joinChests(context);
    }
    if (crosses(4)) {
        join(context, "particles", "particle/");
        join(context, "paintings", "painting/");
        join(context, "mob_effect", "");
        renameTextures(context, "1_14", false);
        unflatten(context, to);
    }
}

} // namespace

void convertLayout(Context& context, std::int32_t from, std::int32_t to) {
    if (from == to) {
        return;
    }
    for (const std::string& space : namespaces(context.pack)) {
        const std::string shaders = "assets/" + space + "/shaders/";
        if (hasUnder(context.pack, shaders)) {
            erasePrefix(context.pack, shaders);
            context.note("shaders are written for one version and were left out of the others");
        }
    }
    if (to > from) {
        upward(context, from, to);
        followMoves(context, from, to);
    } else {
        followMoves(context, from, to);
        downward(context, from, to);
    }
}

} // namespace basalt::wire::packs
