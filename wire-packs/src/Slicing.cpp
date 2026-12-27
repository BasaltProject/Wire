#include "Slicing.hpp"

#include "Image.hpp"

#include <array>

namespace basalt::wire::packs {
namespace {

struct Region {
    std::string name;
    std::uint32_t x, y, w, h;
    std::string scaling;
    bool removed;
};

struct Atlas {
    std::string path;
    std::uint32_t width, height;
    /// An atlas the newer version no longer reads; otherwise only the cut regions are blanked.
    bool deleted;
    std::string output;
    std::vector<Region> regions;
};

Atlas atlasOf(const json::Value& table) {
    const json::Object& map = json::object(&table);
    const auto whole = [](const json::Value* value) {
        return static_cast<std::uint32_t>(json::number(value).value_or(0));
    };
    const auto set = [](const json::Value* value) {
        return value != nullptr && value->get<bool>() != nullptr && *value->get<bool>();
    };
    Atlas atlas{json::string(map.find("path")), whole(map.find("width")),         whole(map.find("height")),
                set(map.find("delete")),        json::string(map.find("output")), {}};
    for (const json::Value& entry : json::array(map.find("regions"))) {
        const json::Array& row = json::array(&entry);
        if (row.size() == 7) {
            atlas.regions.push_back({json::string(&row[0]), whole(&row[1]), whole(&row[2]), whole(&row[3]),
                                     whole(&row[4]), json::string(&row[5]), set(&row[6])});
        }
    }
    return atlas;
}

std::optional<Image> load(const PackArchive& pack, const std::string& name) {
    const auto file = pack.files.find(name);
    return file == pack.files.end() ? std::nullopt : decodePng(file->second);
}

std::vector<std::uint8_t> nineSlice(const Region& region) {
    const json::Object border = json::make(
        {{"left", json::num(20)}, {"top", json::num(4)}, {"right", json::num(20)}, {"bottom", json::num(4)}});
    const json::Object scaling = json::make({{"type", json::str("nine_slice")},
                                             {"width", json::num(region.w)},
                                             {"height", json::num(region.h)},
                                             {"border", json::obj(border)}});
    return json::dump(json::obj(json::make({{"gui", json::obj(json::make({{"scaling", json::obj(scaling)}}))}})));
}

enum class Flip : std::uint8_t { None, Vertical, Both };

struct Move {
    std::uint32_t x1, y1, x2, y2, toX, toY;
    Flip flip;
};

// Every op is its own inverse, so the table reads in both directions.
using enum Flip;
constexpr std::array<Move, 17> kSingle{{{14, 0, 28, 14, 28, 0, Vertical},
                                        {28, 0, 42, 14, 14, 0, Vertical},
                                        {28, 19, 42, 33, 14, 19, Vertical},
                                        {14, 19, 28, 33, 28, 19, Vertical},
                                        {28, 14, 42, 19, 28, 14, Both},
                                        {42, 14, 56, 19, 14, 14, Both},
                                        {14, 14, 28, 19, 42, 14, Both},
                                        {0, 14, 14, 19, 0, 14, Both},
                                        {0, 33, 14, 43, 0, 33, Both},
                                        {42, 33, 56, 43, 14, 33, Both},
                                        {28, 33, 42, 43, 28, 33, Both},
                                        {14, 33, 28, 43, 42, 33, Both},
                                        {0, 1, 1, 5, 0, 1, Vertical},
                                        {3, 0, 5, 1, 1, 0, None},
                                        {1, 0, 3, 1, 3, 0, None},
                                        {1, 1, 3, 5, 4, 1, Both},
                                        {3, 1, 6, 5, 1, 1, Both}}};
constexpr std::array<Move, 13> kLeft{{{59, 19, 74, 33, 14, 19, Vertical},
                                      {59, 0, 74, 14, 14, 0, Vertical},
                                      {29, 19, 44, 33, 29, 19, Vertical},
                                      {29, 14, 44, 19, 43, 14, Both},
                                      {29, 0, 44, 14, 29, 0, Vertical},
                                      {44, 33, 58, 43, 29, 33, Both},
                                      {29, 33, 44, 43, 43, 33, Both},
                                      {58, 33, 73, 43, 14, 33, Both},
                                      {44, 14, 58, 19, 29, 14, Both},
                                      {58, 14, 73, 19, 14, 14, Both},
                                      {4, 0, 5, 1, 1, 0, None},
                                      {2, 0, 3, 1, 2, 0, None},
                                      {2, 1, 5, 5, 1, 1, Both}}};
constexpr std::array<Move, 15> kRight{{{44, 0, 59, 14, 14, 0, Vertical},
                                       {14, 0, 29, 14, 29, 0, Vertical},
                                       {14, 19, 29, 33, 29, 19, Vertical},
                                       {0, 14, 14, 19, 0, 14, Both},
                                       {73, 14, 88, 19, 14, 14, Both},
                                       {14, 14, 29, 19, 43, 14, Both},
                                       {44, 19, 59, 33, 14, 19, Vertical},
                                       {14, 33, 29, 43, 43, 33, Both},
                                       {0, 33, 14, 43, 0, 33, Both},
                                       {73, 33, 88, 43, 14, 33, Both},
                                       {3, 0, 4, 1, 1, 0, None},
                                       {1, 0, 2, 1, 2, 0, None},
                                       {0, 1, 1, 5, 0, 1, Vertical},
                                       {5, 1, 6, 5, 1, 1, Vertical},
                                       {1, 1, 2, 5, 3, 1, Vertical}}};

void remap(const Image& from, Image& to, std::span<const Move> moves, std::uint32_t scale, bool back) {
    for (const Move& move : moves) {
        const std::uint32_t w = (move.x2 - move.x1) * scale;
        const std::uint32_t h = (move.y2 - move.y1) * scale;
        const std::uint32_t readX = (back ? move.toX : move.x1) * scale;
        const std::uint32_t readY = (back ? move.toY : move.y1) * scale;
        const Image piece = from.crop(readX, readY, w, h);
        to.paste(move.flip == None ? piece : piece.flipped(move.flip == Both, true),
                 (back ? move.x1 : move.toX) * scale, (back ? move.y1 : move.toY) * scale);
    }
}

const std::string kChests = "assets/minecraft/textures/entity/chest/";
constexpr std::array<const char*, 4> kKinds{"normal", "trapped", "christmas", "ender"};

void remapSingles(Context& context, bool back) {
    for (const char* kind : kKinds) {
        const std::string name = kChests + kind + ".png";
        const auto single = load(context.pack, name);
        if (single && single->width >= 64 && single->width == single->height) {
            Image out = Image::blank(single->width, single->height);
            remap(*single, out, kSingle, single->width / 64, back);
            context.pack.files.insert_or_assign(name, encodePng(out));
        }
    }
}

} // namespace

void sliceAtlas(Context& context, const json::Value& table, std::string_view folder, bool keepAtlas) {
    const Atlas atlas = atlasOf(table);
    const std::string path = std::string{folder} + atlas.path;
    const auto image = load(context.pack, path);
    if (!image || atlas.width == 0 || atlas.height == 0) {
        return;
    }
    Image rest = *image;
    const std::uint32_t scaleX = std::max(1U, image->width / atlas.width);
    const std::uint32_t scaleY = std::max(1U, image->height / atlas.height);
    for (const Region& region : atlas.regions) {
        const std::string name = std::string{folder} + region.name;
        context.pack.files.insert_or_assign(
            name, encodePng(image->crop(region.x * scaleX, region.y * scaleY, region.w * scaleX, region.h * scaleY)));
        if (!region.scaling.empty()) {
            context.pack.files.insert_or_assign(name + ".mcmeta", nineSlice(region));
        }
        if (region.removed) {
            rest.paste(Image::blank(region.w * scaleX, region.h * scaleY), region.x * scaleX, region.y * scaleY);
        }
    }
    if (keepAtlas) {
        return;
    }
    if (atlas.deleted || !atlas.output.empty()) {
        context.pack.files.erase(path);
    }
    if (!atlas.deleted) {
        const std::string kept = std::string{folder} + (atlas.output.empty() ? atlas.path : atlas.output);
        context.pack.files.insert_or_assign(kept, encodePng(rest));
    }
}

void composeAtlas(Context& context, const json::Value& table, std::string_view folder) {
    const Atlas atlas = atlasOf(table);
    const std::string path = std::string{folder} + atlas.path;
    const std::string current = atlas.output.empty() ? path : std::string{folder} + atlas.output;
    const auto base = atlas.deleted ? std::nullopt : load(context.pack, current);
    if (!base && context.pack.files.contains(path)) {
        return;
    }
    std::vector<std::pair<const Region*, Image>> pieces;
    std::uint32_t scale = base && atlas.width != 0 ? std::max(1U, base->width / atlas.width) : 1U;
    bool missing = false;
    for (const Region& region : atlas.regions) {
        auto image = load(context.pack, std::string{folder} + region.name);
        if (!image) {
            missing = true;
            continue;
        }
        scale = std::max(scale, region.w == 0 ? 1U : image->width / region.w);
        pieces.emplace_back(&region, std::move(*image));
    }
    if (pieces.empty() && !(base && current != path)) {
        return;
    }
    if ((missing && !base) || scale > 16) {
        context.note("older clients keep their own " + atlas.path + ": the pack only replaces part of it");
        return;
    }
    Image whole = base ? base->scaled(atlas.width * scale, atlas.height * scale)
                       : Image::blank(atlas.width * scale, atlas.height * scale);
    for (const auto& [region, image] : pieces) {
        whole.paste(image.scaled(region->w * scale, region->h * scale), region->x * scale, region->y * scale);
    }
    if (current != path) {
        context.pack.files.erase(current);
    }
    context.pack.files.insert_or_assign(path, encodePng(whole));
}

void splitChests(Context& context) {
    remapSingles(context, false);
    for (const char* kind : kKinds) {
        const std::string base = kChests + kind;
        const auto doubled = load(context.pack, base + "_double.png");
        if (!doubled || doubled->width < 128) {
            continue;
        }
        const std::uint32_t scale = doubled->width / 128;
        Image left = Image::blank(64 * scale, 64 * scale);
        Image right = left;
        remap(*doubled, left, kLeft, scale, false);
        remap(*doubled, right, kRight, scale, false);
        context.pack.files.insert_or_assign(base + "_left.png", encodePng(left));
        context.pack.files.insert_or_assign(base + "_right.png", encodePng(right));
        context.pack.files.erase(base + "_double.png");
    }
}

void joinChests(Context& context) {
    remapSingles(context, true);
    for (const char* kind : kKinds) {
        const std::string base = kChests + kind;
        const auto left = load(context.pack, base + "_left.png");
        const auto right = load(context.pack, base + "_right.png");
        if (!left || !right || left->width < 64 || left->width != right->width) {
            continue;
        }
        const std::uint32_t scale = left->width / 64;
        Image doubled = Image::blank(128 * scale, 64 * scale);
        remap(*left, doubled, kLeft, scale, true);
        remap(*right, doubled, kRight, scale, true);
        context.pack.files.insert_or_assign(base + "_double.png", encodePng(doubled));
        context.pack.files.erase(base + "_left.png");
        context.pack.files.erase(base + "_right.png");
    }
}

} // namespace basalt::wire::packs
