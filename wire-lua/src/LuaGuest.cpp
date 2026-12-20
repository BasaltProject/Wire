#include "LuaValues.hpp"

#include <basalt/wire/lua/LuaGuest.hpp>
#include <basalt/wire/wasm/Value.hpp>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace basalt::wire::lua {
namespace {
namespace abi = wasm;

constexpr std::size_t kOutCapacity = abi::kValueMaxBytes;
constexpr std::size_t kListCapacity = 1U << 18U;
constexpr std::size_t kOutAt = 16;
constexpr std::size_t kScalarAt = kOutAt + std::max(kOutCapacity, kListCapacity * sizeof(std::int32_t));
constexpr std::size_t kInputAt = kScalarAt + 16;
constexpr std::size_t kMaxSlots = 16;

struct Binding {
    const AbiEntry* entry = nullptr;
    const abi::HostImport* import = nullptr;
};

class LuaGuest final : public wasm::Guest {
public:
    LuaGuest(std::unique_ptr<LuaSandbox> sandbox, LuaGuestOptions options)
        : sandbox_(std::move(sandbox)), options_(std::move(options)), memory_(kInputAt + 4096) {}

    [[nodiscard]] abi::Result<void> init() override;
    [[nodiscard]] abi::Result<void> callback(std::int32_t token, std::int32_t ctx) override;

    [[nodiscard]] std::string profileChildren(double millis) const override {
        return sandbox_->profile().samples() == 0 ? std::string{} : sandbox_->profile().childrenJson(millis);
    }

    [[nodiscard]] std::string profileWindows(double millis) const override {
        return sandbox_->profile().samples() == 0 ? std::string{} : sandbox_->profile().windowsJson(millis);
    }

    void interrupt() noexcept override { sandbox_->interrupt(); }

    void bind();

private:
    static int invoke(lua_State* lua);

    static abi::GuestMemory memoryOf(void* guest) {
        auto& self = *static_cast<LuaGuest*>(guest);
        return abi::GuestMemory{self.memory_.data(), self.memory_.size()};
    }

    [[nodiscard]] abi::Result<void> protectedCall(int arguments, int results);
    [[nodiscard]] abi::Result<void> loadModule(std::string_view name, std::string_view text, int arguments,
                                               int results);

    std::unique_ptr<LuaSandbox> sandbox_;
    LuaGuestOptions options_;
    std::vector<std::uint8_t> memory_;
    std::vector<Binding> bindings_;
    int dispatch_ = LUA_NOREF;
};

void LuaGuest::bind() {
    for (const AbiEntry& entry : options_.abi) {
        const auto found = std::ranges::find_if(options_.imports, [&entry](const abi::HostImport& import) {
            return import.module == entry.module && import.name == entry.name;
        });
        if (found != options_.imports.end()) {
            bindings_.push_back({&entry, &*found});
        }
    }
}

struct ListOut {
    std::size_t at = 0;
    std::size_t count = 0;
};

// Lua errors longjmp out of here, so nothing with a destructor may be alive when one is raised.
int LuaGuest::invoke(lua_State* lua) {
    auto& self = *static_cast<LuaGuest*>(lua_touserdata(lua, lua_upvalueindex(1)));
    const Binding& binding = self.bindings_[static_cast<std::size_t>(lua_tointeger(lua, lua_upvalueindex(2)))];
    const std::string_view kinds = binding.entry->kinds;

    std::array<std::uint64_t, kMaxSlots> frame{};
    std::array<ListOut, 4> lists{};
    std::size_t listCount = 0;
    std::size_t slot = 0;
    const auto put = [&frame, &slot](const auto value) { std::memcpy(&frame[slot++], &value, sizeof value); };
    std::size_t end = kInputAt;
    const auto reserve = [&self, &end](std::size_t bytes) {
        const std::size_t at = end;
        end += bytes;
        if (end > self.memory_.size()) {
            self.memory_.resize(end);
        }
        return at;
    };
    int argument = 1;
    for (const char kind : kinds) {
        switch (kind) {
        case 's': {
            std::size_t length = 0;
            const char* text = luaL_optlstring(lua, argument++, "", &length);
            if (length > abi::kValueMaxBytes) {
                return luaL_error(lua, "argument too long");
            }
            const std::size_t at = reserve(length);
            std::memcpy(self.memory_.data() + at, text, length);
            put(static_cast<std::int32_t>(at));
            put(static_cast<std::int32_t>(length));
            break;
        }
        case 'a': {
            if (lua_isnoneornil(lua, argument)) {
                ++argument;
                put(std::int32_t{0});
                break;
            }
            luaL_checktype(lua, argument, LUA_TTABLE);
            const auto length = static_cast<std::size_t>(lua_rawlen(lua, argument));
            if (length > kListCapacity) {
                return luaL_error(lua, "list too long");
            }
            const std::size_t at = reserve(length * sizeof(std::int32_t));
            for (std::size_t index = 0; index < length; ++index) {
                lua_rawgeti(lua, argument, static_cast<lua_Integer>(index + 1));
                const auto value = static_cast<std::int32_t>(luaL_checkinteger(lua, -1));
                lua_pop(lua, 1);
                std::memcpy(self.memory_.data() + at + index * sizeof value, &value, sizeof value);
            }
            ++argument;
            put(static_cast<std::int32_t>(at));
            break;
        }
        case 'N': {
            const lua_Integer wanted = luaL_optinteger(lua, argument++, 0);
            if (wanted < 0 || static_cast<std::size_t>(wanted) > kListCapacity * 4) {
                return luaL_error(lua, "list size out of range");
            }
            if (wanted == 0) {
                put(std::int32_t{0});
                lists[listCount++] = {0, 0};
                break;
            }
            const std::size_t at = reserve(static_cast<std::size_t>(wanted) * sizeof(std::int32_t));
            lists[listCount++] = {at, static_cast<std::size_t>(wanted)};
            put(static_cast<std::int32_t>(at));
            break;
        }
        case 'o':
            put(static_cast<std::int32_t>(kOutAt));
            put(static_cast<std::int32_t>(kOutCapacity));
            break;
        case 'A':
            put(static_cast<std::int32_t>(kOutAt));
            put(static_cast<std::int32_t>(kListCapacity));
            break;
        case 'I':
        case 'L':
        case 'D':
        case 'T':
        case 'R':
            put(static_cast<std::int32_t>(kScalarAt));
            break;
        case 'i':
            put(static_cast<std::int32_t>(lua_isboolean(lua, argument) ? lua_toboolean(lua, argument)
                                                                       : luaL_checkinteger(lua, argument)));
            ++argument;
            break;
        case 'l':
            put(static_cast<std::int64_t>(luaL_checkinteger(lua, argument++)));
            break;
        case 'f':
            put(static_cast<float>(luaL_checknumber(lua, argument++)));
            break;
        default:
            put(static_cast<double>(luaL_checknumber(lua, argument++)));
            break;
        }
    }

    abi::Call call{reinterpret_cast<std::byte*>(frame.data()), sizeof(std::uint64_t), &self, &LuaGuest::memoryOf};
    binding.import->fn(binding.import->user, call);
    if (!call.trapReason().empty()) {
        lua_pushlstring(lua, call.trapReason().data(), call.trapReason().size());
        return lua_error(lua);
    }

    int results = 0;
    std::int64_t status = 0;
    if (binding.entry->result == 'i') {
        status = call.i32(0);
    } else if (binding.entry->result == 'l') {
        status = call.i64(0);
    }
    if (binding.entry->result == 'd') {
        lua_pushnumber(lua, call.f64(0));
        ++results;
    } else if (binding.entry->result != 'v') {
        lua_pushinteger(lua, static_cast<lua_Integer>(status));
        ++results;
    }
    const std::uint8_t* base = self.memory_.data();
    const auto readInt = [base](std::size_t at) {
        std::int32_t value = 0;
        std::memcpy(&value, base + at, sizeof value);
        return value;
    };
    const auto readDouble = [base](std::size_t at) {
        double value = 0;
        std::memcpy(&value, base + at, sizeof value);
        return value;
    };
    std::size_t listAt = 0;
    for (const char kind : kinds) {
        const bool scalar = kind == 'I' || kind == 'L' || kind == 'D' || kind == 'T' || kind == 'R';
        if (kind == 'o') {
            if (status >= 0 && static_cast<std::size_t>(status) <= kOutCapacity) {
                lua_pushlstring(lua, reinterpret_cast<const char*>(base + kOutAt), static_cast<std::size_t>(status));
            } else {
                lua_pushnil(lua);
            }
        } else if (kind == 'A') {
            const auto count = static_cast<std::size_t>(std::clamp<std::int64_t>(status, 0, kListCapacity));
            lua_createtable(lua, static_cast<int>(count), 0);
            for (std::size_t at = 0; at < count; ++at) {
                lua_pushinteger(lua, readInt(kOutAt + at * sizeof(std::int32_t)));
                lua_rawseti(lua, -2, static_cast<lua_Integer>(at + 1));
            }
        } else if (kind == 'N') {
            const ListOut list = lists[listAt++];
            if (list.count == 0 || status < 0) {
                lua_pushnil(lua);
            } else {
                lua_createtable(lua, static_cast<int>(list.count), 0);
                for (std::size_t at = 0; at < list.count; ++at) {
                    lua_pushinteger(lua, readInt(list.at + at * sizeof(std::int32_t)));
                    lua_rawseti(lua, -2, static_cast<lua_Integer>(at + 1));
                }
            }
        } else if (scalar && status < 0) {
            lua_pushnil(lua);
        } else if (kind == 'I') {
            lua_pushinteger(lua, readInt(kScalarAt));
        } else if (kind == 'L') {
            std::int64_t value = 0;
            std::memcpy(&value, base + kScalarAt, sizeof value);
            lua_pushinteger(lua, static_cast<lua_Integer>(value));
        } else if (kind == 'D') {
            lua_pushnumber(lua, readDouble(kScalarAt));
        } else if (kind == 'T' || kind == 'R') {
            const std::size_t doubles = kind == 'T' ? 3 : 2;
            for (std::size_t at = 0; at < doubles; ++at) {
                lua_pushnumber(lua, readDouble(kScalarAt + at * sizeof(double)));
            }
            results += static_cast<int>(doubles) - 1;
        } else {
            continue;
        }
        ++results;
    }
    return results;
}

abi::Result<void> LuaGuest::protectedCall(int arguments, int results) {
    lua_State* lua = sandbox_->state();
    if (lua_pcall(lua, arguments, results, 0) == LUA_OK) {
        return {};
    }
    const wire::lua::LuaFailure failure = sandbox_->failureFromStack();
    const bool interrupted = failure.message.find(wire::lua::failureMessages::kInterrupted) != std::string::npos;
    return abi::fail(interrupted ? abi::ErrorCode::Interrupted : abi::ErrorCode::Trap, failure.message);
}

abi::Result<void> LuaGuest::loadModule(std::string_view name, std::string_view text, int arguments, int results) {
    lua_State* lua = sandbox_->state();
    const std::string chunk = "=" + std::string{name};
    if (luaL_loadbufferx(lua, text.data(), text.size(), chunk.c_str(), "t") != LUA_OK) {
        return abi::fail(abi::ErrorCode::Compile, sandbox_->failureFromStack().message);
    }
    lua_insert(lua, lua_gettop(lua) - arguments);
    return protectedCall(arguments, results);
}

abi::Result<void> LuaGuest::init() {
    lua_State* lua = sandbox_->state();
    sandbox_->refill();
    lua_createtable(lua, 0, static_cast<int>(bindings_.size()));
    for (std::size_t index = 0; index < bindings_.size(); ++index) {
        lua_pushlightuserdata(lua, this);
        lua_pushinteger(lua, static_cast<lua_Integer>(index));
        lua_pushcclosure(lua, &LuaGuest::invoke, 2);
        lua_setfield(lua, -2, std::string{bindings_[index].entry->name}.c_str());
    }
    pushValueFunctions(lua);
    if (options_.modules.empty()) {
        return abi::fail(abi::ErrorCode::Compile, "the Lua host has no prelude");
    }
    if (abi::Result<void> prelude = loadModule(options_.modules.front().name, options_.modules.front().text, 3, 2);
        !prelude) {
        return prelude;
    }
    const int core = luaL_ref(lua, LUA_REGISTRYINDEX);
    dispatch_ = luaL_ref(lua, LUA_REGISTRYINDEX);
    lua_getglobal(lua, "basalt");
    lua_getfield(lua, -1, "raw");
    lua_remove(lua, -2);
    pushValueFunctions(lua);
    lua_rawgeti(lua, LUA_REGISTRYINDEX, core);
    for (const auto& [name, text] : std::span{options_.modules}.subspan(1)) {
        lua_pushvalue(lua, -4);
        lua_pushvalue(lua, -4);
        lua_pushvalue(lua, -4);
        lua_pushvalue(lua, -4);
        if (abi::Result<void> loaded = loadModule(name, text, 4, 0); !loaded) {
            return loaded;
        }
    }
    luaL_unref(lua, LUA_REGISTRYINDEX, core);
    lua_pop(lua, 4);
    if (luaL_loadbufferx(lua, options_.main.data(), options_.main.size(), "@main.lua", "t") != LUA_OK) {
        return abi::fail(abi::ErrorCode::Compile, sandbox_->failureFromStack().message);
    }
    return protectedCall(0, 0);
}

abi::Result<void> LuaGuest::callback(std::int32_t token, std::int32_t ctx) {
    lua_State* lua = sandbox_->state();
    sandbox_->refill();
    lua_rawgeti(lua, LUA_REGISTRYINDEX, dispatch_);
    lua_pushinteger(lua, token);
    lua_pushinteger(lua, ctx);
    return protectedCall(2, 0);
}
} // namespace

wasm::Result<std::unique_ptr<wasm::Guest>> createLuaGuest(LuaGuestOptions options) {
    std::unique_ptr<LuaSandbox> sandbox =
        LuaSandbox::create(options.name, options.limits, 0, options.sources, options.print);
    if (sandbox == nullptr) {
        return abi::fail(abi::ErrorCode::Instantiate, "the Lua state could not be created");
    }
    if (options.profiling) {
        sandbox->setProfiling(options.profiling);
    }
    auto guest = std::make_unique<LuaGuest>(std::move(sandbox), std::move(options));
    guest->bind();
    return std::unique_ptr<wasm::Guest>{std::move(guest)};
}
} // namespace basalt::wire::lua
