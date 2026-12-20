#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <basalt/wire/lua/LuaAbi.hpp>
#include <basalt/wire/wasm/Abi.hpp>

#include <doctest.h>

#include <algorithm>
#include <set>
#include <string>

using namespace basalt::wire;

namespace {
void requireBridged(wasm::Profile profile, std::span<const lua::AbiEntry> entries) {
    std::set<std::string> raw;
    for (const lua::AbiEntry& entry : entries) {
        CHECK_MESSAGE(raw.insert(std::string{entry.name}).second, "two imports share the Lua name ", entry.name);
    }
    for (const wasm::AbiFunction& function : wasm::abiFunctions()) {
        if (function.module == wasm::kWasiModule || !wasm::inProfile(profile, function)) {
            continue;
        }
        const bool bridged = std::ranges::any_of(entries, [&function](const lua::AbiEntry& entry) {
            return entry.module == function.module && entry.name == function.name;
        });
        CHECK_MESSAGE(bridged, function.module, ".", function.name);
    }
}
} // namespace

TEST_CASE("every import of the ABI reaches Lua, in both profiles") {
    requireBridged(wasm::Profile::Server, lua::serverAbi());
    requireBridged(wasm::Profile::Proxy, lua::proxyAbi());
}
