#include "BedrockInput.hpp"
#include "Context.hpp"
#include "PackMeta.hpp"
#include "Steps.hpp"

#include <basalt/wire/packs/Pack.hpp>

#include <algorithm>

namespace basalt::wire::packs {
namespace {

// One line per problem, however many files share it.
std::vector<std::string> grouped(const std::vector<std::string>& notes) {
    constexpr std::size_t kNamed = 6;
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (const std::string& note : notes) {
        const std::size_t colon = note.rfind(": ");
        const bool listed = colon != std::string::npos && note.find(' ', colon + 2) == std::string::npos;
        const std::string head = listed ? note.substr(0, colon) : note;
        auto group = std::ranges::find(groups, head, &std::pair<std::string, std::vector<std::string>>::first);
        if (group == groups.end()) {
            group = groups.insert(groups.end(), {head, {}});
        }
        if (listed) {
            group->second.push_back(note.substr(colon + 2));
        }
    }
    std::vector<std::string> out;
    for (const auto& [head, names] : groups) {
        std::string line = head;
        for (std::size_t i = 0; i < std::min(names.size(), kNamed); ++i) {
            line += (i == 0 ? ": " : ", ") + names[i];
        }
        if (names.size() > kNamed) {
            line += " and " + std::to_string(names.size() - kNamed) + " more";
        }
        out.push_back(std::move(line));
    }
    return out;
}

} // namespace

std::optional<PackInfo> inspect(const PackArchive& pack) {
    if (const auto manifest = pack.files.find("manifest.json"); manifest != pack.files.end()) {
        const auto parsed = json::parse(manifest->second);
        const json::Object& header = json::object(parsed ? json::object(&*parsed).find("header") : nullptr);
        PackInfo info{.edition = Edition::Bedrock,
                      .name = json::string(header.find("name")),
                      .description = json::string(header.find("description")),
                      .uuid = json::string(header.find("uuid"))};
        const json::Array& version = json::array(header.find("version"));
        for (std::size_t i = 0; i < std::min<std::size_t>(version.size(), 3); ++i) {
            info.version[i] = static_cast<std::int32_t>(json::number(&version[i]).value_or(0));
        }
        return info.uuid.empty() ? std::nullopt : std::optional{info};
    }
    const auto meta = readMeta(pack);
    if (!meta && namespaces(pack).empty()) {
        return std::nullopt;
    }
    PackInfo info{.edition = Edition::Java};
    if (meta) {
        info.packFormat = meta->formats.max;
        info.description = json::plainText(&meta->description);
    }
    return info;
}

bool supportsJavaFormat(const PackArchive& pack, std::int32_t packFormat) {
    if (pack.files.contains("manifest.json")) {
        return false;
    }
    const auto meta = readMeta(pack);
    return meta && meta->supports(packFormat);
}

Conversion toJava(const PackArchive& source, std::int32_t packFormat) {
    Conversion result{source, {}};
    Context context{result.pack, result.notes};
    if (source.files.contains("manifest.json")) {
        result.pack = bedrockToJava(source, result.notes);
        const auto meta = readMeta(result.pack);
        convertLayout(context, kLatestFormat, packFormat);
        if (meta) {
            writeMeta(result.pack, *meta, {packFormat, packFormat});
        }
        return result;
    }
    auto meta = readMeta(result.pack);
    if (!meta) {
        meta.emplace();
        context.note("pack.mcmeta is missing or unreadable, so the layout was guessed from the folders");
    } else if (meta->overlays.empty() && meta->supports(packFormat)) {
        return result;
    }
    const std::int32_t from = sourceFormat(result.pack, *meta, packFormat);
    applyOverlays(result.pack, *meta, std::clamp(packFormat, meta->formats.min, meta->formats.max));
    convertLayout(context, from, packFormat);
    writeMeta(result.pack, *meta, {packFormat, packFormat});
    result.notes = grouped(result.notes);
    return result;
}

} // namespace basalt::wire::packs
