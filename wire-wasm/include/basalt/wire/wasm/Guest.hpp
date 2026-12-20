#pragma once

#include <basalt/wire/wasm/Error.hpp>
#include <basalt/wire/wasm/Instance.hpp>

#include <cstdint>
#include <string>
#include <utility>

namespace basalt::wire::wasm {

/// The code of one plugin, whatever language runs it: a module instance or a Lua script.
class Guest {
public:
    Guest() = default;
    Guest(const Guest&) = delete;
    Guest& operator=(const Guest&) = delete;
    virtual ~Guest() = default;

    [[nodiscard]] virtual Result<void> init() = 0;
    [[nodiscard]] virtual Result<void> callback(std::int32_t token, std::int32_t ctx) = 0;

    /// Stops the call in progress, from any thread.
    virtual void interrupt() noexcept = 0;

    /// Samples of where the script was while a profiler ran, as the JSON a timings tree takes; empty when none.
    [[nodiscard]] virtual std::string profileChildren(double) const { return {}; }

    [[nodiscard]] virtual std::string profileWindows(double) const { return {}; }
};

class InstanceGuest final : public Guest {
public:
    explicit InstanceGuest(Instance instance) : instance_(std::move(instance)) {}

    [[nodiscard]] Result<void> init() override { return instance_.init(); }

    [[nodiscard]] Result<void> callback(std::int32_t token, std::int32_t ctx) override {
        return instance_.callback(token, ctx);
    }

    void interrupt() noexcept override { instance_.interrupt(); }

private:
    Instance instance_;
};

} // namespace basalt::wire::wasm
