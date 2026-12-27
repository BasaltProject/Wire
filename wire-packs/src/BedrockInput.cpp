#include "BedrockInput.hpp"

#include "BedrockCommon.hpp"
#include "Context.hpp"
#include "Image.hpp"
#include "PackJson.hpp"
#include "PackMeta.hpp"
#include "Tables.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace basalt::wire::packs {
namespace {

const std::string kTextures = "assets/minecraft/textures/";

/// Bedrock path to the Java one that owns it, preferring the identical name.
const std::map<std::string, std::string>& javaTextures() {
    static const std::map<std::string, std::string> kTable = [] {
        std::map<std::string, std::string> out;
        for (const auto& [java, targets] : bedrockTextures()) {
            for (const std::string& target : targets) {
                const bool same = java.substr(java.rfind('/') + 1) == target.substr(target.rfind('/') + 1);
                if (same) {
                    out.insert_or_assign(target, java);
                } else {
                    out.emplace(target, java);
                }
            }
        }
        return out;
    }();
    return kTable;
}

std::string javaTexture(const std::string& bedrock) {
    const auto found = javaTextures().find(bedrock);
    if (found != javaTextures().end()) {
        return found->second;
    }
    if (bedrock.starts_with("blocks/")) {
        return "block/" + bedrock.substr(7);
    }
    if (bedrock.starts_with("items/")) {
        return "item/" + bedrock.substr(6);
    }
    return bedrock;
}

void textures(const PackArchive& bedrock, PackArchive& java) {
    for (const std::string& name : namesUnder(bedrock, "textures/")) {
        const bool targa = name.ends_with(".tga");
        if (!name.ends_with(".png") && !targa) {
            continue;
        }
        const std::string relative = name.substr(9, name.size() - 13);
        const std::string path = kTextures + javaTexture(relative) + ".png";
        if (!targa) {
            java.files.insert_or_assign(path, bedrock.files.at(name));
        } else if (const auto image = decodeTga(bedrock.files.at(name)); image && !java.files.contains(path)) {
            java.files.emplace(path, encodePng(*image));
        }
    }
}

void animations(const PackArchive& bedrock, PackArchive& java) {
    const auto file = bedrock.files.find("textures/flipbook_textures.json");
    const auto parsed = file == bedrock.files.end() ? std::nullopt : json::parse(file->second);
    if (!parsed) {
        return;
    }
    for (const json::Value& value : json::array(&*parsed)) {
        const json::Object& flipbook = json::object(&value);
        const std::string path = json::string(flipbook.find("flipbook_texture"));
        if (!path.starts_with("textures/")) {
            continue;
        }
        const std::string target = kTextures + javaTexture(path.substr(9)) + ".png";
        if (!java.files.contains(target)) {
            continue;
        }
        json::Object animation;
        if (const json::Value* ticks = flipbook.find("ticks_per_frame")) {
            animation.set("frametime", *ticks);
        }
        if (const json::Value* frames = flipbook.find("frames")) {
            animation.set("frames", *frames);
        }
        java.files.insert_or_assign(
            target + ".mcmeta", json::dump(json::obj(json::make({{"animation", json::obj(std::move(animation))}}))));
    }
}

std::string javaFormat(const std::string& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); ++i) {
        out += value[i];
        if (value[i] == '%' && i + 1 < value.size() && std::isdigit(static_cast<unsigned char>(value[i + 1])) != 0) {
            out += value[++i];
            out += "$s";
        }
    }
    return out;
}

void languages(const PackArchive& bedrock, PackArchive& java) {
    for (const std::string& name : namesUnder(bedrock, "texts/")) {
        if (!name.ends_with(".lang")) {
            continue;
        }
        std::string code = name.substr(6, name.size() - 11);
        std::ranges::transform(code, code.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::vector<std::uint8_t>& bytes = bedrock.files.at(name);
        const std::string body{bytes.begin(), bytes.end()};
        json::Object lines;
        for (std::size_t start = body.starts_with("\xEF\xBB\xBF") ? 3 : 0; start < body.size();) {
            const std::size_t end = std::min(body.find('\n', start), body.size());
            std::string line = body.substr(start, end - start);
            start = end + 1;
            // Bedrock comments follow a tab and `##`.
            line = line.substr(0, line.find("##"));
            while (!line.empty() && (line.back() == '\r' || line.back() == '\t' || line.back() == ' ')) {
                line.pop_back();
            }
            const std::size_t equals = line.find('=');
            if (equals == std::string::npos) {
                continue;
            }
            std::string key = line.substr(0, equals);
            if (key.ends_with(".name") && (key.starts_with("item.") || key.starts_with("tile."))) {
                const std::string kind = key.starts_with("tile.") ? "block" : "item";
                key = kind + ".minecraft." + key.substr(5, key.size() - 10);
            }
            lines.set(key, json::str(javaFormat(line.substr(equals + 1))));
        }
        if (!lines.empty()) {
            java.files.insert_or_assign("assets/minecraft/lang/" + code + ".json",
                                        json::dump(json::obj(std::move(lines))));
        }
    }
}

void sounds(const PackArchive& bedrock, PackArchive& java) {
    const Renames javaPaths = inverted(bedrockSounds());
    const auto javaPath = [&](const std::string& path) {
        const auto found = javaPaths.find(path);
        return found == javaPaths.end() ? path : found->second;
    };
    for (const std::string& name : namesUnder(bedrock, "sounds/")) {
        if (name.ends_with(".ogg")) {
            const std::string path = javaPath(name.substr(7, name.size() - 11));
            java.files.insert_or_assign("assets/minecraft/sounds/" + path + ".ogg", bedrock.files.at(name));
        }
    }
    const auto file = bedrock.files.find("sounds/sound_definitions.json");
    const auto parsed = file == bedrock.files.end() ? std::nullopt : json::parse(file->second);
    if (!parsed) {
        return;
    }
    const json::Object& root = json::object(&*parsed);
    const json::Value* wrapped = root.find("sound_definitions");
    const json::Object& definitions = wrapped != nullptr ? json::object(wrapped) : root;
    json::Object events;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        json::Array list;
        for (const json::Value& entry : json::array(json::object(&definitions.values()[i]).find("sounds"))) {
            const json::Object& detail = json::object(&entry);
            std::string path =
                entry.get<std::string>() != nullptr ? json::string(&entry) : json::string(detail.find("name"));
            if (!path.starts_with("sounds/")) {
                continue;
            }
            path = path.substr(7);
            if (!bedrock.files.contains("sounds/" + path + ".ogg")) {
                continue;
            }
            json::Object sound = json::make({{"name", json::str(javaPath(path))}});
            for (const char* key : {"volume", "pitch", "weight", "stream"}) {
                if (const json::Value* value = detail.find(key)) {
                    sound.set(key, *value);
                }
            }
            list.push_back(json::obj(std::move(sound)));
        }
        if (!list.empty()) {
            events.set(definitions.names()[i], json::obj(json::make({{"sounds", json::arr(std::move(list))}})));
        }
    }
    if (!events.empty()) {
        java.files.insert_or_assign("assets/minecraft/sounds.json", json::dump(json::obj(std::move(events))));
    }
}

} // namespace

PackArchive bedrockToJava(const PackArchive& source, std::vector<std::string>& notes) {
    PackArchive java;
    PackMeta meta;
    const auto info = inspect(source);
    meta.description = json::str(info ? (info->description.empty() ? info->name : info->description) : "");
    writeMeta(java, meta, {kLatestFormat, kLatestFormat});
    if (const auto icon = source.files.find("pack_icon.png"); icon != source.files.end()) {
        java.files.insert_or_assign("pack.png", icon->second);
    }
    textures(source, java);
    animations(source, java);
    languages(source, java);
    sounds(source, java);
    Context context{java, notes};
    for (const char* folder :
         {"models/", "entity/", "attachables/", "animations/", "render_controllers/", "particles/", "ui/", "font/"}) {
        if (hasUnder(source, folder)) {
            context.note(std::string{"Bedrock "} + std::string{folder, std::string_view{folder}.size() - 1} +
                         " have no Java counterpart and were left out");
        }
    }
    return java;
}

} // namespace basalt::wire::packs
