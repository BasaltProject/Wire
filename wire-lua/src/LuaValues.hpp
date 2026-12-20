#pragma once

struct lua_State;

namespace basalt::wire::lua {
/// Pushes the `encode` and `decode` functions of the ABI value encoding.
void pushValueFunctions(lua_State* lua);
} // namespace basalt::wire::lua
