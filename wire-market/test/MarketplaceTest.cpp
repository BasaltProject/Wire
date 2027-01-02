#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <basalt/wire/common/hash/Sha256.hpp>
#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/io/ZipWriter.hpp>
#include <basalt/wire/market/Marketplace.hpp>
#include <basalt/wire/plugins/PluginSignature.hpp>

#include <doctest.h>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace basalt::wire;
namespace fs = std::filesystem;

namespace {
std::vector<std::uint8_t> bytesOf(std::string_view text) { return {text.begin(), text.end()}; }

std::vector<std::uint8_t> packageOf(const std::string& id, const std::string& version) {
    io::ZipWriter zip;
    zip.add("plugin.toml",
            bytesOf("id = \"" + id + "\"\nversion = \"" + version + "\"\napi = 1\nabi = 1\nmain = \"main.lua\"\n"));
    zip.add("main.lua", bytesOf("-- nothing"));
    return zip.finish();
}

/// A site holding one version of each plugin.
struct Site {
    std::map<std::string, std::vector<std::uint8_t>> replies;

    void publish(const std::string& id, const std::string& version, const std::string& needs,
                 const std::string& checksum = {}) {
        const auto package = packageOf(id, version);
        const auto hash = common::sha256(std::span<const std::uint8_t>{package});
        const std::string listing = R"({"id":")" + id + R"(","name":")" + id + R"(","version":")" + version +
                                    R"(","api":1,"price":null,"dependencies":{)" + needs + R"(},"sha256":")" +
                                    (checksum.empty() ? plugins::signature::toHex(hash) : checksum) + R"("})";
        const std::string base = "https://market.test/api/v1/plugins/server/" + id;
        replies[base] = replies[base + "/versions/" + version] = bytesOf(listing);
        replies[base + "/versions/" + version + "/download"] = package;
    }
};

struct Fixture {
    fs::path root = fs::path{BASALT_TEST_SCRATCH_DIR} / "market";
    Site site;

    Fixture() {
        fs::remove_all(root);
        fs::create_directories(root / "plugins");
    }

    market::Marketplace market() {
        return market::Marketplace{{.url = "https://market.test/",
                                    .product = "server",
                                    .extension = ".bspkg",
                                    .directory = (root / "plugins").string(),
                                    .stateFile = (root / "state.json").string(),
                                    .trustPem = {},
                                    .transport = [this](const market::MarketRequest& request, const std::stop_token&)
                                        -> std::expected<market::MarketReply, std::string> {
                                        const auto found = site.replies.find(request.url);
                                        return found == site.replies.end() ? market::MarketReply{404, {}}
                                                                           : market::MarketReply{200, found->second};
                                    }}};
    }

    [[nodiscard]] bool has(const std::string& file) const { return fs::exists(root / "plugins" / file); }
};
} // namespace

TEST_CASE_FIXTURE(Fixture, "a plugin arrives with the ones it needs and is updated later") {
    site.publish("core", "1.0", "");
    site.publish("arena", "1.0", R"("core":">=1.0")");
    auto shop = market();
    REQUIRE(shop.install("arena", "", {}).has_value());
    CHECK(has("arena.bspkg"));
    CHECK(has("core.bspkg"));
    CHECK(shop.update("", {})->empty());
    site.publish("arena", "1.10", R"("core":">=1.0")");
    const auto updated = shop.update("", {});
    REQUIRE(updated.has_value());
    REQUIRE(updated->size() == 1);
    CHECK(updated->front().version == "1.10");
}

TEST_CASE_FIXTURE(Fixture, "nothing is written over a foreign plugin or from a damaged download") {
    site.publish("arena", "2.0", "");
    site.publish("broken", "1.0", "", std::string(64, '0'));
    site.publish("needy", "1.0", R"("broken":"*")");
    REQUIRE(io::fileIO::writeBytes((root / "plugins" / "mine.bspkg").string(), packageOf("arena", "1.0")));
    auto shop = market();
    CHECK_FALSE(shop.install("arena", "", {}).has_value());
    CHECK_FALSE(shop.install("needy", "", {}).has_value());
    CHECK_FALSE(shop.install("../arena", "", {}).has_value());
    CHECK_FALSE(has("arena.bspkg"));
    CHECK_FALSE(has("needy.bspkg"));
    CHECK_FALSE(fs::exists(root / "state.json"));
}
