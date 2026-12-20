#pragma once

#include <span>
#include <string_view>

namespace basalt::wire::lua {
/// How one ABI import takes its parameters from Lua, as the kinds LuaAbi.cmake documents.
struct AbiEntry {
    std::string_view module;
    std::string_view name;
    std::string_view kinds;
    char result;
};

/// The imports a server plugin may link, and those a proxy plugin may, generated from the ABI headers.
[[nodiscard]] std::span<const AbiEntry> serverAbi();

[[nodiscard]] std::span<const AbiEntry> proxyAbi();
} // namespace basalt::wire::lua
