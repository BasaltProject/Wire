#include "PackJson.hpp"
#include "Steps.hpp"

#include <algorithm>

namespace basalt::wire::packs {
namespace {

const std::string kModels = "assets/minecraft/models/item/";
const std::string kItems = "assets/minecraft/items/";

json::Value modelOf(const std::string& model) {
    return json::obj(json::make({{"type", json::str("minecraft:model")}, {"model", json::str(model)}}));
}

std::string plain(const std::string& id) { return id.starts_with("minecraft:") ? id.substr(10) : id; }

std::optional<json::Value> load(const PackArchive& pack, const std::string& name) {
    const auto file = pack.files.find(name);
    return file == pack.files.end() ? std::nullopt : json::parse(file->second);
}

struct Entry {
    double threshold;
    std::string model;
};

/// The name of the plain model a new style definition shows, or empty when it is something else.
std::string simpleModel(const json::Value* definition) {
    const json::Object& map = json::object(definition);
    return plain(json::string(map.find("type"))) == "model" ? json::string(map.find("model")) : std::string{};
}

void writeModel(Context& context, const std::string& item, const std::string& fallback, json::Array overrides) {
    const std::string name = kModels + item + ".json";
    json::Object model;
    if (const auto existing = load(context.pack, name)) {
        model = json::object(&*existing);
    } else if (!fallback.empty() && plain(fallback) != "item/" + item) {
        model.set("parent", json::str(fallback));
    } else {
        model.set("parent", json::str("minecraft:item/generated"));
        model.set("textures", json::obj(json::make({{"layer0", json::str("minecraft:item/" + item)}})));
        context.note("older clients draw " + item + " as a flat item: the pack does not include its vanilla model");
    }
    if (!overrides.empty()) {
        model.set("overrides", json::arr(std::move(overrides)));
    }
    context.pack.files.insert_or_assign(name, json::dump(json::obj(std::move(model))));
}

void upgrade(Context& context, const std::string& name, const std::string& item) {
    const auto parsed = load(context.pack, name);
    if (!parsed) {
        return;
    }
    std::vector<Entry> entries;
    for (const json::Value& value : json::array(json::object(&*parsed).find("overrides"))) {
        const json::Object& entry = json::object(&value);
        const json::Object& predicate = json::object(entry.find("predicate"));
        const auto data = json::number(predicate.find("custom_model_data"));
        std::string model = json::string(entry.find("model"));
        if (data && predicate.size() == 1 && !model.empty()) {
            entries.push_back({*data, std::move(model)});
        } else {
            context.note("only custom_model_data item overrides carry over to 1.21.4 and newer: " + item);
        }
    }
    const std::string definition = kItems + item + ".json";
    if (entries.empty() || context.pack.files.contains(definition)) {
        return;
    }
    std::ranges::stable_sort(entries, {}, &Entry::threshold);
    json::Array list;
    for (const Entry& entry : entries) {
        list.push_back(
            json::obj(json::make({{"threshold", json::Value::of(entry.threshold)}, {"model", modelOf(entry.model)}})));
    }
    const json::Object dispatch = json::make({{"type", json::str("minecraft:range_dispatch")},
                                              {"property", json::str("minecraft:custom_model_data")},
                                              {"entries", json::arr(std::move(list))},
                                              {"fallback", modelOf("minecraft:item/" + item)}});
    context.pack.files.insert_or_assign(definition,
                                        json::dump(json::obj(json::make({{"model", json::obj(dispatch)}}))));
}

void downgrade(Context& context, const std::string& name, const std::string& item) {
    const auto parsed = load(context.pack, name);
    if (!parsed) {
        return;
    }
    const json::Object& model = json::object(json::object(&*parsed).find("model"));
    const std::string type = plain(json::string(model.find("type")));
    if (type == "model") {
        const std::string target = json::string(model.find("model"));
        if (!target.empty() && plain(target) != "item/" + item) {
            writeModel(context, item, target, {});
        }
        return;
    }
    if (type != "range_dispatch" || plain(json::string(model.find("property"))) != "custom_model_data" ||
        json::number(model.find("index")).value_or(0) != 0) {
        context.note("this item model definition has no equivalent before 1.21.4: " + item);
        return;
    }
    const double scale = json::number(model.find("scale")).value_or(1);
    std::vector<Entry> entries;
    for (const json::Value& value : json::array(model.find("entries"))) {
        const json::Object& entry = json::object(&value);
        std::string target = simpleModel(entry.find("model"));
        const auto threshold = json::number(entry.find("threshold"));
        if (threshold && !target.empty() && scale > 0) {
            entries.push_back({*threshold / scale, std::move(target)});
        } else {
            context.note("a nested item model has no equivalent before 1.21.4: " + item);
        }
    }
    std::ranges::stable_sort(entries, {}, &Entry::threshold);
    json::Array overrides;
    for (const Entry& entry : entries) {
        const json::Object predicate =
            json::make({{"custom_model_data", json::num(static_cast<std::int64_t>(entry.threshold))}});
        overrides.push_back(
            json::obj(json::make({{"predicate", json::obj(predicate)}, {"model", json::str(entry.model)}})));
    }
    writeModel(context, item, simpleModel(model.find("fallback")), std::move(overrides));
}

void forEachItem(Context& context, const std::string& folder,
                 void (*convert)(Context&, const std::string&, const std::string&)) {
    for (const std::string& name : namesUnder(context.pack, folder)) {
        const std::string rest = name.substr(folder.size());
        if (rest.ends_with(".json") && rest.find('/') == std::string::npos) {
            convert(context, name, rest.substr(0, rest.size() - 5));
        }
    }
}

} // namespace

void upgradeItemModels(Context& context) { forEachItem(context, kModels, upgrade); }

void downgradeItemModels(Context& context) {
    forEachItem(context, kItems, downgrade);
    erasePrefix(context.pack, kItems);
    for (const std::string& space : namespaces(context.pack)) {
        if (space != "minecraft" && hasUnder(context.pack, "assets/" + space + "/items/")) {
            context.note("items selected by item_model cannot be shown to clients older than 1.21.4");
        }
    }
}

} // namespace basalt::wire::packs
