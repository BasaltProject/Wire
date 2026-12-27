#include <basalt/wire/packs/Pack.hpp>

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <string>

namespace packs = basalt::wire::packs;

namespace {

packs::PackArchive oldPack() {
    const auto text = [](const std::string& value) { return std::vector<std::uint8_t>{value.begin(), value.end()}; };
    packs::PackArchive pack;
    pack.files["pack.mcmeta"] = text(R"({"pack":{"pack_format":3,"description":"test"}})");
    pack.files["assets/minecraft/textures/blocks/grass_path_top.png"] = text("x");
    pack.files["assets/minecraft/textures/items/apple_golden.png"] = text("x");
    return pack;
}

} // namespace

TEST_CASE("a pack survives the trip to the newest layout and back") {
    const auto read = packs::readArchive(packs::writeArchive(oldPack()));
    REQUIRE(read.has_value());
    const auto newest = packs::toJava(*read, packs::javaPackFormat(778));
    CHECK(packs::supportsJavaFormat(newest.pack, 104));
    CHECK(newest.pack.files.contains("assets/minecraft/textures/block/dirt_path_top.png"));
    const auto back = packs::toJava(newest.pack, 3);
    CHECK(back.pack.files.contains("assets/minecraft/textures/blocks/grass_path_top.png"));
    CHECK(back.pack.files.contains("assets/minecraft/textures/items/apple_golden.png"));
}

TEST_CASE("the first pack of a merge wins and translations are joined") {
    const auto lang = [](const std::string& json) {
        packs::PackArchive pack = oldPack();
        pack.files["assets/minecraft/lang/en_us.json"] = {json.begin(), json.end()};
        return pack;
    };
    const packs::PackArchive both[] = {lang(R"({"a":"high"})"), lang(R"({"a":"low","b":"kept"})")};
    const auto merged = packs::mergeJava(both).pack.files.at("assets/minecraft/lang/en_us.json");
    const std::string text{merged.begin(), merged.end()};
    CHECK(text.find(R"("a":"high")") != std::string::npos);
    CHECK(text.find(R"("b":"kept")") != std::string::npos);
}
