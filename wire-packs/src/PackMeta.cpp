#include "PackMeta.hpp"

#include "Context.hpp"

#include <algorithm>
#include <array>

namespace basalt::wire::packs {
namespace {

std::optional<std::int32_t> major(const json::Value* value) {
    if (value != nullptr && value->get<json::Array>() != nullptr) {
        const json::Array& parts = json::array(value);
        value = parts.empty() ? nullptr : &parts.front();
    }
    const auto found = json::number(value);
    return found && *found >= 0 && *found < 1'000'000 ? std::optional{static_cast<std::int32_t>(*found)} : std::nullopt;
}

std::optional<FormatRange> inclusive(const json::Value* value) {
    if (value == nullptr) {
        return std::nullopt;
    }
    std::optional<std::int32_t> low;
    std::optional<std::int32_t> high;
    if (const auto* list = value->get<json::Array>()) {
        if (!list->empty()) {
            low = major(&list->front());
            high = major(&list->back());
        }
    } else if (value->get<json::Object>() != nullptr) {
        low = major(json::object(value).find("min_inclusive"));
        high = major(json::object(value).find("max_inclusive"));
    } else {
        low = high = major(value);
    }
    return low && high ? std::optional{FormatRange{*low, *high}} : std::nullopt;
}

std::optional<FormatRange> bounds(const json::Object& section) {
    const auto low = major(section.find("min_format"));
    const auto high = major(section.find("max_format"));
    return low && high ? std::optional{FormatRange{*low, *high}} : std::nullopt;
}

} // namespace

std::optional<PackMeta> readMeta(const PackArchive& pack) {
    const auto file = pack.files.find("pack.mcmeta");
    if (file == pack.files.end()) {
        return std::nullopt;
    }
    const auto parsed = json::parse(file->second);
    if (!parsed || parsed->get<json::Object>() == nullptr) {
        return std::nullopt;
    }
    PackMeta meta;
    meta.root = json::object(&*parsed);
    const json::Object& section = json::object(meta.root.find("pack"));
    if (const auto* description = section.find("description")) {
        meta.description = *description;
    }
    if (const auto range = bounds(section)) {
        meta.formats = *range;
        meta.bounded = true;
    } else if (const auto supported = inclusive(section.find("supported_formats"))) {
        meta.formats = *supported;
    } else if (const auto single = major(section.find("pack_format"))) {
        meta.formats = {*single, *single};
    }
    for (const json::Value& entry : json::array(json::object(meta.root.find("overlays")).find("entries"))) {
        const json::Object& overlay = json::object(&entry);
        const std::string directory = json::string(overlay.find("directory"));
        auto range = bounds(overlay);
        if (!range) {
            range = inclusive(overlay.find("formats"));
        }
        const bool safe = !directory.empty() && directory.find('/') == std::string::npos && directory != "assets";
        if (safe && range) {
            meta.overlays.push_back({directory, *range});
        }
    }
    return meta;
}

std::int32_t sourceFormat(const PackArchive& pack, const PackMeta& meta, std::int32_t target) {
    // Packs that declare a wide range usually keep the layout of one end; the folders say which.
    const bool preFlattening =
        hasUnder(pack, "assets/minecraft/textures/blocks/") || hasUnder(pack, "assets/minecraft/textures/items/");
    if (preFlattening && (meta.formats.max == 0 || meta.formats.min >= 4)) {
        return 3;
    }
    if (meta.formats.max == 0) {
        return target;
    }
    return std::clamp(target, meta.formats.min, std::max(meta.formats.min, meta.formats.max));
}

void applyOverlays(PackArchive& pack, const PackMeta& meta, std::int32_t format) {
    for (const Overlay& overlay : meta.overlays) {
        if (overlay.formats.contains(format)) {
            movePrefix(pack, overlay.directory + "/assets/", "assets/");
        }
    }
    for (const Overlay& overlay : meta.overlays) {
        erasePrefix(pack, overlay.directory + "/");
    }
}

void writeMeta(PackArchive& pack, const PackMeta& meta, FormatRange formats) {
    json::Object section;
    section.set("pack_format", json::num(formats.min));
    if (formats.max > kLastSingleNumber) {
        section.set("min_format", json::num(formats.min));
        section.set("max_format", json::num(formats.max));
    }
    if (formats.min <= kLastSingleNumber && formats.max > formats.min) {
        section.set("supported_formats", json::arr({json::num(formats.min), json::num(formats.max)}));
    }
    section.set("description", meta.description.isNull() ? json::str("") : meta.description);
    json::Object root = json::without(json::without(meta.root, "overlays"), "pack");
    root.set("pack", json::obj(std::move(section)));
    pack.files.insert_or_assign("pack.mcmeta", json::dump(json::obj(std::move(root))));
}

std::int32_t javaPackFormat(std::int32_t protocolVersion) {
    struct Step {
        std::int32_t protocol, format;
    };

    constexpr std::array<Step, 26> kSteps{{{47, 1},   {107, 2},  {315, 3},  {393, 4},  {573, 5},  {751, 6},  {755, 7},
                                           {757, 8},  {759, 9},  {761, 12}, {762, 13}, {763, 15}, {764, 18}, {765, 22},
                                           {766, 32}, {767, 34}, {768, 42}, {769, 46}, {770, 55}, {771, 63}, {772, 64},
                                           {773, 69}, {774, 75}, {775, 84}, {776, 88}, {777, 97}}};
    if (protocolVersion >= 778) {
        return kLatestFormat;
    }
    std::int32_t format = 1;
    for (const Step& step : kSteps) {
        if (protocolVersion >= step.protocol) {
            format = step.format;
        }
    }
    return format;
}

} // namespace basalt::wire::packs
