#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace basalt::wire::holder {

struct SupervisorOptions {
    std::string bind = "0.0.0.0";
    std::uint16_t port = 25565;
    bool dualStack = false;
    bool keepPlayers = true;
    bool restartOnCrash = true;
    /// The command that starts the held process, program first.
    std::vector<std::string> command;
};

/// False where the platform cannot pass sockets between processes.
[[nodiscard]] bool supervisionSupported() noexcept;

/// Holds the port and the clients and runs the server under it; returns the exit status for this process.
[[nodiscard]] int supervise(const SupervisorOptions& options);

} // namespace basalt::wire::holder
