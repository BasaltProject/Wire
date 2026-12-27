#include "BedrockCommon.hpp"
#include "Context.hpp"
#include "PackJson.hpp"
#include "PackMeta.hpp"
#include "Tables.hpp"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>

namespace basalt::wire::packs {
namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes text(const std::string& value) { return {value.begin(), value.end()}; }

json::Value versionValue(const std::array<std::int32_t, 3>& version) {
    return json::arr({json::num(version[0]), json::num(version[1]), json::num(version[2])});
}

json::Value manifest(const BedrockTarget& target, const std::string& description) {
    const json::Object header = json::make({{"name", json::str(target.name)},
                                            {"description", json::str(description)},
                                            {"uuid", json::str(target.uuid)},
                                            {"version", versionValue(target.version)},
                                            {"min_engine_version", versionValue({1, 21, 0})}});
    const json::Object module = json::make({{"type", json::str("resources")},
                                            {"uuid", json::str(target.moduleUuid)},
                                            {"version", versionValue(target.version)}});
    return json::obj(json::make({{"format_version", json::num(2)},
                                 {"header", json::obj(header)},
                                 {"modules", json::arr({json::obj(module)})}}));
}

Conversion reidentify(const PackArchive& source, const BedrockTarget& target) {
    Conversion result{source, {}};
    const auto parsed = json::parse(result.pack.files.at("manifest.json"));
    if (!parsed || target.uuid.empty()) {
        return result;
    }
    json::Object root = json::object(&*parsed);
    json::Object header = json::object(root.find("header"));
    header.set("uuid", json::str(target.uuid));
    header.set("version", versionValue(target.version));
    json::Array modules = json::array(root.find("modules"));
    if (!modules.empty() && !target.moduleUuid.empty()) {
        json::Object module = json::object(&modules.front());
        module.set("uuid", json::str(target.moduleUuid));
        module.set("version", versionValue(target.version));
        modules.front() = json::obj(std::move(module));
    }
    root.set("header", json::obj(std::move(header)));
    root.set("modules", json::arr(std::move(modules)));
    result.pack.files.insert_or_assign("manifest.json", json::dump(json::obj(std::move(root))));
    return result;
}

void textures(const PackArchive& java, Context& out) {
    const std::string prefix = "assets/minecraft/textures/";
    std::set<std::string> claimed;
    bool unmappedEntity = false;
    for (const std::string& name : namesUnder(java, prefix)) {
        if (!name.ends_with(".png")) {
            continue;
        }
        const std::string relative = name.substr(prefix.size(), name.size() - prefix.size() - 4);
        const auto found = bedrockTextures().find(relative);
        if (found != bedrockTextures().end()) {
            for (const std::string& target : found->second) {
                const std::string path = "textures/" + target + ".png";
                out.pack.files.insert_or_assign(path, java.files.at(name));
                claimed.insert(path);
            }
            continue;
        }
        if (relative.starts_with("gui/")) {
            out.note("interface textures without a Bedrock counterpart were left out");
            continue;
        }
        std::string path = "textures/" + relative + ".png";
        if (relative.starts_with("block/")) {
            path = "textures/blocks/" + relative.substr(6) + ".png";
        } else if (relative.starts_with("item/")) {
            path = "textures/items/" + relative.substr(5) + ".png";
        }
        unmappedEntity = unmappedEntity || relative.starts_with("entity/");
        if (!claimed.contains(path)) {
            out.pack.files.insert_or_assign(path, java.files.at(name));
        }
    }
    if (unmappedEntity) {
        out.note("some entity textures use a different layout on Bedrock and may not show");
    }
}

void animations(const PackArchive& java, Context& out) {
    const std::string prefix = "assets/minecraft/textures/block/";
    json::Array flipbooks;
    for (const std::string& name : namesUnder(java, prefix)) {
        if (!name.ends_with(".png.mcmeta")) {
            continue;
        }
        const auto parsed = json::parse(java.files.at(name));
        const json::Value* animation = parsed ? json::object(&*parsed).find("animation") : nullptr;
        if (animation == nullptr) {
            continue;
        }
        const json::Object& settings = json::object(animation);
        const std::string stem = name.substr(prefix.size(), name.size() - prefix.size() - 11);
        const auto found = bedrockTextures().find("block/" + stem);
        const std::string path =
            "textures/" + (found != bedrockTextures().end() ? found->second.front() : "blocks/" + stem);
        const std::string file = path.substr(path.rfind('/') + 1);
        std::string tile = file;
        for (const Animated& animated : kAnimatedTiles) {
            if (animated.texture == file) {
                tile = animated.tile;
            }
        }
        const auto ticks = static_cast<std::int64_t>(json::number(settings.find("frametime")).value_or(1));
        json::Object flipbook = json::make({{"flipbook_texture", json::str(path)},
                                            {"atlas_tile", json::str(tile)},
                                            {"ticks_per_frame", json::num(std::max<std::int64_t>(1, ticks))}});
        json::Array frames;
        for (const json::Value& frame : json::array(settings.find("frames"))) {
            const auto index = frame.get<json::Object>() != nullptr ? json::number(json::object(&frame).find("index"))
                                                                    : json::number(&frame);
            if (index) {
                frames.push_back(json::num(static_cast<std::int64_t>(*index)));
            }
        }
        if (!frames.empty()) {
            flipbook.set("frames", json::arr(std::move(frames)));
        }
        flipbooks.push_back(json::obj(std::move(flipbook)));
    }
    if (!flipbooks.empty()) {
        out.pack.files.insert_or_assign("textures/flipbook_textures.json", json::dump(json::arr(std::move(flipbooks))));
    }
    if (std::ranges::any_of(namesUnder(java, "assets/minecraft/textures/item/"),
                            [](const std::string& name) { return name.ends_with(".mcmeta"); })) {
        out.note("animated item textures have no Bedrock counterpart");
    }
}

std::string languageCode(const std::string& java) {
    std::string code = java;
    if (const std::size_t underscore = code.find('_'); underscore != std::string::npos) {
        for (std::size_t i = underscore; i < code.size(); ++i) {
            code[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(code[i])));
        }
    }
    return code == "no_NO" ? "nb_NO" : code;
}

// Java writes %s, %d and %1$s where Bedrock writes %s and %1.
std::string bedrockFormat(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\n') {
            out += ' ';
            continue;
        }
        out += value[i];
        if (value[i] != '%' || i + 1 >= value.size()) {
            continue;
        }
        std::size_t end = i + 1;
        while (end < value.size() && std::isdigit(static_cast<unsigned char>(value[end])) != 0) {
            ++end;
        }
        if (end > i + 1 && end + 1 < value.size() && value[end] == '$') {
            out += value.substr(i + 1, end - i - 1);
            i = end + 1;
        } else if (value[i + 1] == 'd') {
            out += 's';
            ++i;
        }
    }
    return out;
}

void languages(const PackArchive& java, Context& out) {
    std::map<std::string, std::map<std::string, std::string>> byCode;
    for (const std::string& space : namespaces(java)) {
        const std::string folder = "assets/" + space + "/lang/";
        for (const std::string& name : namesUnder(java, folder)) {
            const auto parsed = name.ends_with(".json") ? json::parse(java.files.at(name)) : std::nullopt;
            if (!parsed) {
                continue;
            }
            auto& lines = byCode[languageCode(name.substr(folder.size(), name.size() - folder.size() - 5))];
            const json::Object& map = json::object(&*parsed);
            for (std::size_t i = 0; i < map.size(); ++i) {
                const std::string& key = map.names()[i];
                const std::string value = bedrockFormat(json::string(&map.values()[i]));
                lines.insert_or_assign(key, value);
                if (key.starts_with("item.minecraft.")) {
                    lines.insert_or_assign("item." + key.substr(15) + ".name", value);
                } else if (key.starts_with("block.minecraft.")) {
                    lines.insert_or_assign("tile." + key.substr(16) + ".name", value);
                }
            }
        }
    }
    if (byCode.empty()) {
        return;
    }
    json::Array codes;
    for (const auto& [code, lines] : byCode) {
        std::string body;
        for (const auto& [key, value] : lines) {
            body += key + '=' + value + '\n';
        }
        out.pack.files.insert_or_assign("texts/" + code + ".lang", text(body));
        codes.push_back(json::str(code));
    }
    out.pack.files.insert_or_assign("texts/languages.json", json::dump(json::arr(std::move(codes))));
    out.note("translations of game names are matched by name only, so some keep the Bedrock text");
}

std::string soundPath(const std::string& space, const std::string& path) {
    if (space != "minecraft") {
        return space + "/" + path;
    }
    const auto found = bedrockSounds().find(path);
    return found == bedrockSounds().end() ? path : found->second;
}

void sounds(const PackArchive& java, Context& out) {
    for (const std::string& space : namespaces(java)) {
        const std::string folder = "assets/" + space + "/sounds/";
        for (const std::string& name : namesUnder(java, folder)) {
            const std::string relative = name.substr(folder.size());
            if (relative.ends_with(".ogg")) {
                const std::string path = soundPath(space, relative.substr(0, relative.size() - 4));
                out.pack.files.insert_or_assign("sounds/" + path + ".ogg", java.files.at(name));
            }
        }
    }
    json::Object definitions;
    for (const std::string& space : namespaces(java)) {
        const auto file = java.files.find("assets/" + space + "/sounds.json");
        const auto parsed = file == java.files.end() ? std::nullopt : json::parse(file->second);
        if (!parsed) {
            continue;
        }
        const json::Object& events = json::object(&*parsed);
        for (std::size_t i = 0; i < events.size(); ++i) {
            json::Array list;
            for (const json::Value& entry : json::array(json::object(&events.values()[i]).find("sounds"))) {
                const json::Object& detail = json::object(&entry);
                std::string id =
                    entry.get<std::string>() != nullptr ? json::string(&entry) : json::string(detail.find("name"));
                if (id.empty() || json::string(detail.find("type")) == "event") {
                    out.note("sounds that point at another sound event were left out");
                    continue;
                }
                const std::size_t colon = id.find(':');
                const std::string from = colon == std::string::npos ? "minecraft" : id.substr(0, colon);
                id = id.substr(colon == std::string::npos ? 0 : colon + 1);
                json::Object sound = json::make({{"name", json::str("sounds/" + soundPath(from, id))}});
                for (const char* key : {"volume", "pitch", "weight", "stream"}) {
                    if (const json::Value* value = detail.find(key)) {
                        sound.set(key, *value);
                    }
                }
                list.push_back(json::obj(std::move(sound)));
            }
            if (!list.empty()) {
                const std::string event = space == "minecraft" ? events.names()[i] : space + ":" + events.names()[i];
                definitions.set(event, json::obj(json::make({{"category", json::str("neutral")},
                                                             {"sounds", json::arr(std::move(list))}})));
            }
        }
    }
    if (!definitions.empty()) {
        out.pack.files.insert_or_assign(
            "sounds/sound_definitions.json",
            json::dump(json::obj(json::make(
                {{"format_version", json::str("1.14.0")}, {"sound_definitions", json::obj(std::move(definitions))}}))));
    }
}

void report(const PackArchive& java, Context& out) {
    struct Kind {
        const char* folder;
        const char* note;
    };

    constexpr std::array<Kind, 4> kKinds{{{"models/", "custom models were not converted to Bedrock"},
                                          {"items/", "custom item models were not converted to Bedrock"},
                                          {"font/", "custom fonts were not converted to Bedrock"},
                                          {"shaders/", "shaders do not exist on Bedrock"}}};
    for (const std::string& space : namespaces(java)) {
        for (const Kind& kind : kKinds) {
            if (hasUnder(java, "assets/" + space + "/" + kind.folder)) {
                out.note(kind.note);
            }
        }
    }
}

} // namespace

Conversion toBedrock(const PackArchive& source, const BedrockTarget& target) {
    if (source.files.contains("manifest.json")) {
        return reidentify(source, target);
    }
    Conversion upgraded = toJava(source, kLatestFormat);
    const PackArchive& java = upgraded.pack;
    Conversion result{{}, std::move(upgraded.notes)};
    Context out{result.pack, result.notes};
    const auto meta = readMeta(java);
    result.pack.files.insert_or_assign(
        "manifest.json", json::dump(manifest(target, meta ? json::plainText(&meta->description) : std::string{})));
    if (const auto icon = java.files.find("pack.png"); icon != java.files.end()) {
        result.pack.files.insert_or_assign("pack_icon.png", icon->second);
    }
    textures(java, out);
    animations(java, out);
    languages(java, out);
    sounds(java, out);
    report(java, out);
    return result;
}

} // namespace basalt::wire::packs
