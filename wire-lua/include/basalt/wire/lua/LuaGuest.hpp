#pragma once

#include <basalt/wire/lua/LuaAbi.hpp>
#include <basalt/wire/lua/LuaSandbox.hpp>
#include <basalt/wire/wasm/Call.hpp>
#include <basalt/wire/wasm/Guest.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::lua {
struct LuaModule {
    std::string_view name;
    std::string_view text;
};

struct LuaGuestOptions {
    std::string name;
    std::span<const wasm::HostImport> imports;
    std::span<const AbiEntry> abi;
    /// Run in order with (raw, encode, decode, core); the first returns the dispatch function and the core table.
    std::vector<LuaModule> modules;
    std::string main;
    LuaLimits limits;
    LuaSandbox::SourceFinder sources;
    LuaSandbox::PrintSink print;
    /// Asked at every sample point: whether the stack of the running script should be recorded.
    std::function<bool()> profiling;
};

/// A Lua script that calls the host functions of a WASM plugin through the same ABI, over a buffer as guest memory.
[[nodiscard]] wasm::Result<std::unique_ptr<wasm::Guest>> createLuaGuest(LuaGuestOptions options);
} // namespace basalt::wire::lua
