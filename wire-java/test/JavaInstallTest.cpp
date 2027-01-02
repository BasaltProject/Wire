#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include "JavaSource.hpp"
#include "Tar.hpp"

#include <basalt/wire/java/JavaInstall.hpp>

#include <doctest.h>

#include <algorithm>
#include <format>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace basalt::wire::java;

namespace {
void append(std::vector<std::uint8_t>& tar, const std::string& name, char type, const std::string& body,
            const std::string& link = {}) {
    std::vector<std::uint8_t> header(512);
    const auto put = [&header](std::size_t at, const std::string& text) {
        std::ranges::copy(text, header.begin() + static_cast<std::ptrdiff_t>(at));
    };
    put(0, name);
    put(100, "0000755");
    put(124, std::format("{:011o}", body.size()));
    header[156] = static_cast<std::uint8_t>(type);
    put(157, link);
    tar.insert(tar.end(), header.begin(), header.end());
    tar.insert(tar.end(), body.begin(), body.end());
    tar.resize((tar.size() + 511) / 512 * 512);
}

[[nodiscard]] fs::path scratch(const char* name) {
    const fs::path folder = fs::path{BASALT_TEST_SCRATCH_DIR} / name;
    fs::remove_all(folder);
    fs::create_directories(folder);
    return folder;
}
} // namespace

TEST_CASE("a tar unpacks without its first folder and never outside the target") {
    const fs::path folder = scratch("tar");
    std::vector<std::uint8_t> good;
    append(good, "jdk/", '5', {});
    append(good, "././@LongLink", 'L', "jdk/lib/" + std::string(120, 'n'));
    append(good, "cut", '0', "long");
    append(good, "jdk/release", '0', std::string(600, 'r'));
    append(good, "jdk/legal/copy", '2', {}, "../release");
    good.resize(good.size() + 1024);
    REQUIRE(unpackTar(good, folder / "in").has_value());
    CHECK(fs::file_size(folder / "in/release") == 600);
    CHECK(fs::file_size(folder / "in/legal/copy") == 600);
    CHECK(fs::file_size(folder / "in/lib" / std::string(120, 'n')) == 4);

    for (const auto& [name, type, link] : {std::tuple{"jdk/../../out", '0', ""}, std::tuple{"/jdk/out", '0', ""},
                                           std::tuple{"jdk/a", '2', "../../out"}, std::tuple{"jdk/a", '2', "/etc"}}) {
        CAPTURE(name);
        std::vector<std::uint8_t> bad;
        append(bad, name, type, {}, link);
        CHECK_FALSE(unpackTar(bad, folder / "in").has_value());
    }
}

TEST_CASE("only a Java home of the right release is accepted") {
    const fs::path folder = scratch("home");
    const auto write = [&folder](const std::string& release) { std::ofstream{folder / "release"} << release; };
    CHECK_FALSE(inspectJavaHome(folder).has_value());
    write("JAVA_VERSION=\"21.0.9\"\n");
    CHECK(inspectJavaHome(folder).error().contains("Java 21.0.9"));
    write("JAVA_VERSION=\"25.0.1\"\nMODULES=\"java.base java.logging\"\n");
    CHECK(inspectJavaHome(folder).error().contains("lacks the module"));
    write("JAVA_VERSION=\"25.0.1\"\nOS_ARCH=\"sparc\"\n");
    CHECK(inspectJavaHome(folder).error().contains("sparc"));
}

TEST_CASE("a placed tar keeps only what was asked for and never leaves the target") {
    const fs::path folder = scratch("placed");
    std::vector<std::uint8_t> tar;
    append(tar, "/usr/lib/liba.so.1", '0', "a");
    append(tar, "./usr/lib/liba.so", '2', {}, "liba.so.1");
    append(tar, "usr/lib/away.so", '2', {}, "/etc/passwd");
    append(tar, "usr/share/doc", '0', "d");
    tar.resize(tar.size() + 1024);
    const TarPlacement place = [](std::string_view name) {
        return name.starts_with("usr/lib/") ? fs::path{"lib"} / name.substr(8) : fs::path{};
    };
    REQUIRE(unpackTar(tar, folder / "in", place).has_value());
    CHECK(fs::file_size(folder / "in/lib/liba.so") == 1);
    CHECK_FALSE(fs::is_symlink(folder / "in/lib/away.so"));
    CHECK(std::distance(fs::recursive_directory_iterator{folder}, {}) == 4);
    CHECK_FALSE(unpackTar(tar, folder / "out", [](std::string_view) { return fs::path{"../x"}; }).has_value());
}

TEST_CASE("checksums are read as SHA-256 or as the BLAKE2b of the FreeBSD packages") {
    const std::vector<std::uint8_t> abc{'a', 'b', 'c'};
    CHECK(matchesChecksum(abc, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(matchesChecksum(
        abc,
        "2$4fym49yuheu4yi7rzwp9jja6j8un1zoneuseh5qj1aq9sp99npw5zdsa3tks4hifnswkpxzeubumjcc4krkz7am14kq8nds7wgy13ty"));
    CHECK_FALSE(matchesChecksum(abc, "2$"));
}
