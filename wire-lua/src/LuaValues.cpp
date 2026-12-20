#include "LuaValues.hpp"

#include <basalt/wire/wasm/Value.hpp>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <optional>
#include <string>

namespace basalt::wire::lua {
namespace {
using wasm::Value;

[[nodiscard]] std::optional<Value> read(lua_State* lua, int index, std::size_t depth, std::size_t& nodes) {
    if (++nodes > wasm::kValueMaxNodes || depth > wasm::kValueMaxDepth || !lua_checkstack(lua, 4)) {
        return std::nullopt;
    }
    switch (lua_type(lua, index)) {
    case LUA_TNIL:
        return Value{};
    case LUA_TBOOLEAN:
        return Value{lua_toboolean(lua, index) != 0};
    case LUA_TNUMBER:
        if (lua_isinteger(lua, index) != 0) {
            return Value{static_cast<std::int64_t>(lua_tointeger(lua, index))};
        }
        return Value{static_cast<double>(lua_tonumber(lua, index))};
    case LUA_TSTRING: {
        std::size_t length = 0;
        const char* text = lua_tolstring(lua, index, &length);
        return Value{std::string{text, length}};
    }
    case LUA_TTABLE:
        break;
    default:
        return std::nullopt;
    }
    const int table = lua_absindex(lua, index);
    const auto length = static_cast<lua_Integer>(lua_rawlen(lua, table));
    lua_Integer entries = 0;
    for (lua_pushnil(lua); lua_next(lua, table) != 0; lua_pop(lua, 1)) {
        ++entries;
    }
    if (entries == length) {
        Value::List list;
        for (lua_Integer at = 1; at <= length; ++at) {
            lua_rawgeti(lua, table, at);
            std::optional<Value> element = read(lua, -1, depth + 1, nodes);
            lua_pop(lua, 1);
            if (!element) {
                return std::nullopt;
            }
            list.push_back(std::move(*element));
        }
        return Value{std::move(list)};
    }
    Value::Map map;
    for (lua_pushnil(lua); lua_next(lua, table) != 0; lua_pop(lua, 1)) {
        std::optional<Value> element;
        if (lua_type(lua, -2) == LUA_TSTRING) {
            element = read(lua, -1, depth + 1, nodes);
        }
        if (!element) {
            lua_pop(lua, 2);
            return std::nullopt;
        }
        std::size_t size = 0;
        const char* key = lua_tolstring(lua, -2, &size);
        map.push_back({std::string{key, size}, std::move(*element)});
    }
    return Value{std::move(map)};
}

void push(lua_State* lua, const Value& value) {
    luaL_checkstack(lua, 4, "value too deep");
    if (const bool* flag = value.asBool()) {
        lua_pushboolean(lua, *flag ? 1 : 0);
    } else if (const std::int64_t* whole = value.asInt()) {
        lua_pushinteger(lua, static_cast<lua_Integer>(*whole));
    } else if (const double* real = value.asFloat()) {
        lua_pushnumber(lua, *real);
    } else if (const std::string* text = value.asString()) {
        lua_pushlstring(lua, text->data(), text->size());
    } else if (const wasm::Blob* blob = value.asBytes()) {
        lua_pushlstring(lua, reinterpret_cast<const char*>(blob->data.data()), blob->data.size());
    } else if (const Value::List* list = value.asList()) {
        lua_createtable(lua, static_cast<int>(list->size()), 0);
        for (std::size_t at = 0; at < list->size(); ++at) {
            push(lua, (*list)[at]);
            lua_rawseti(lua, -2, static_cast<lua_Integer>(at + 1));
        }
    } else if (const Value::Map* map = value.asMap()) {
        lua_createtable(lua, 0, static_cast<int>(map->size()));
        for (const wasm::MapEntry& entry : *map) {
            lua_pushlstring(lua, entry.key.data(), entry.key.size());
            push(lua, entry.value);
            lua_rawset(lua, -3);
        }
    } else {
        lua_pushnil(lua);
    }
}

int encode(lua_State* lua) {
    luaL_checkany(lua, 1);
    bool encoded = false;
    {
        std::size_t nodes = 0;
        const std::optional<Value> value = read(lua, 1, 0, nodes);
        std::string out;
        encoded = value && wasm::encodeValue(*value, out);
        if (encoded) {
            lua_pushlstring(lua, out.data(), out.size());
        }
    }
    return encoded ? 1 : luaL_error(lua, "this value cannot be passed to the server");
}

int decode(lua_State* lua) {
    std::size_t length = 0;
    const char* bytes = luaL_checklstring(lua, 1, &length);
    bool decoded = false;
    {
        const auto value = wasm::decodeValue({reinterpret_cast<const std::uint8_t*>(bytes), length});
        decoded = value.has_value();
        if (decoded) {
            push(lua, *value);
        }
    }
    return decoded ? 1 : luaL_error(lua, "malformed value");
}
} // namespace

void pushValueFunctions(lua_State* lua) {
    lua_pushcfunction(lua, &encode);
    lua_pushcfunction(lua, &decode);
}
} // namespace basalt::wire::lua
