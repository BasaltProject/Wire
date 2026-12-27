#include "Context.hpp"
#include "PackJson.hpp"
#include "PackMeta.hpp"

#include <algorithm>
#include <ranges>

namespace basalt::wire::packs {
namespace {

using Bytes = std::vector<std::uint8_t>;

json::Array joined(const json::Array& first, const json::Array& second) {
    json::Array out = first;
    for (const json::Value& value : second) {
        if (std::ranges::find(out, value) == out.end()) {
            out.push_back(value);
        }
    }
    return out;
}

json::Object overlayObject(json::Object lower, const json::Object& higher) {
    for (std::size_t i = 0; i < higher.size(); ++i) {
        lower.set(higher.names()[i], higher.values()[i]);
    }
    return lower;
}

json::Object mergeSounds(json::Object lower, const json::Object& higher) {
    for (std::size_t i = 0; i < higher.size(); ++i) {
        const std::string& event = higher.names()[i];
        json::Object mine = json::object(&higher.values()[i]);
        const json::Value* theirs = lower.find(event);
        const json::Value* replace = mine.find("replace");
        const bool replaces = replace != nullptr && replace->get<bool>() != nullptr && *replace->get<bool>();
        if (theirs != nullptr && !replaces) {
            mine.set("sounds", json::arr(joined(json::array(json::object(theirs).find("sounds")),
                                                json::array(mine.find("sounds")))));
        }
        lower.set(event, json::obj(std::move(mine)));
    }
    return lower;
}

// The game keeps the last override that matches, so they go in ascending order and a tie favours the higher pack.
json::Array mergeRanges(const json::Array& lower, const json::Array& higher, double (*key)(const json::Value&)) {
    std::map<double, json::Value> byKey;
    for (const json::Array* list : {&lower, &higher}) {
        for (const json::Value& value : *list) {
            byKey.insert_or_assign(key(value), value);
        }
    }
    json::Array out;
    for (auto& value : byKey | std::views::values) {
        out.push_back(std::move(value));
    }
    return out;
}

double overrideKey(const json::Value& value) {
    const json::Object& predicate = json::object(json::object(&value).find("predicate"));
    return json::number(predicate.find("custom_model_data")).value_or(-1);
}

double thresholdKey(const json::Value& value) {
    return json::number(json::object(&value).find("threshold")).value_or(0);
}

json::Object mergeItemModel(const json::Object& lower, json::Object higher) {
    const json::Array& theirs = json::array(lower.find("overrides"));
    if (!theirs.empty()) {
        higher.set("overrides", json::arr(mergeRanges(theirs, json::array(higher.find("overrides")), overrideKey)));
    }
    return higher;
}

json::Object mergeItemDefinition(const json::Object& lower, json::Object higher) {
    const json::Object& theirs = json::object(lower.find("model"));
    json::Object mine = json::object(higher.find("model"));
    if (theirs.find("entries") != nullptr && mine.find("entries") != nullptr &&
        json::string(theirs.find("property")) == json::string(mine.find("property"))) {
        mine.set("entries", json::arr(mergeRanges(json::array(theirs.find("entries")),
                                                  json::array(mine.find("entries")), thresholdKey)));
        higher.set("model", json::obj(std::move(mine)));
    }
    return higher;
}

bool inFolder(std::string_view name, std::string_view folder) {
    const std::size_t space = name.find('/', 7);
    return name.starts_with("assets/") && space != std::string_view::npos && name.substr(space + 1).starts_with(folder);
}

std::optional<json::Object> mergeJson(const std::string& name, const json::Object& lower, const json::Object& higher) {
    if (inFolder(name, "lang/")) {
        return overlayObject(lower, higher);
    }
    if (inFolder(name, "sounds.json")) {
        return mergeSounds(lower, higher);
    }
    if (inFolder(name, "atlases/")) {
        json::Object out = higher;
        out.set("sources", json::arr(joined(json::array(lower.find("sources")), json::array(higher.find("sources")))));
        return out;
    }
    if (inFolder(name, "font/")) {
        json::Object out = higher;
        out.set("providers",
                json::arr(joined(json::array(higher.find("providers")), json::array(lower.find("providers")))));
        return out;
    }
    if (inFolder(name, "models/item/")) {
        return mergeItemModel(lower, higher);
    }
    if (inFolder(name, "items/")) {
        return mergeItemDefinition(lower, higher);
    }
    return std::nullopt;
}

Bytes mergeLines(const Bytes& lower, const Bytes& higher) {
    // A later line wins when a language file repeats a key.
    Bytes out = lower;
    out.push_back('\n');
    out.insert(out.end(), higher.begin(), higher.end());
    return out;
}

void add(PackArchive& into, const std::string& name, Bytes data) {
    const auto found = into.files.find(name);
    if (found == into.files.end()) {
        into.files.emplace(name, std::move(data));
        return;
    }
    if (name.ends_with(".lang")) {
        found->second = mergeLines(found->second, data);
        return;
    }
    if (name.ends_with(".json")) {
        const auto lower = json::parse(found->second);
        const auto higher = json::parse(data);
        if (lower && higher) {
            if (auto merged = mergeJson(name, json::object(&*lower), json::object(&*higher))) {
                found->second = json::dump(json::obj(std::move(*merged)));
                return;
            }
        }
    }
    found->second = std::move(data);
}

} // namespace

Conversion mergeJava(std::span<const PackArchive> packs) {
    Conversion result;
    // The merged pack declares what every one of them declares.
    FormatRange common{0, kLatestFormat};
    for (const PackArchive& pack : packs) {
        if (const auto meta = readMeta(pack); meta && meta->formats.max > 0) {
            common = {std::max(common.min, meta->formats.min), std::min(common.max, meta->formats.max)};
        }
    }
    if (common.min > common.max) {
        result.notes.emplace_back("the packs were made for different versions and were merged as they are");
        common.max = common.min;
    }
    for (const PackArchive& original : packs | std::views::reverse) {
        PackArchive pack = original;
        if (const auto meta = readMeta(pack)) {
            applyOverlays(pack, *meta,
                          std::clamp(common.min, meta->formats.min, std::max(meta->formats.min, meta->formats.max)));
        }
        for (auto& [name, data] : pack.files) {
            add(result.pack, name, std::move(data));
        }
    }
    if (const auto meta = packs.empty() ? std::nullopt : readMeta(packs.front())) {
        writeMeta(result.pack, *meta, common.min == 0 ? meta->formats : common);
    }
    return result;
}

} // namespace basalt::wire::packs
