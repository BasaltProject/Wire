#pragma once

#include <basalt/wire/io/TcpSocket.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace basalt::wire::holder {

/// The held process's end: clients arrive from the holder instead of from a listening socket.
class Host {
public:
    struct Accepted {
        wire::io::TcpConnection connection;
        /// Empty for a new client; otherwise what the previous process left in its `Hold`.
        std::vector<std::uint8_t> resume;
    };

    /// Null when this process was not started by a holder.
    [[nodiscard]] static std::shared_ptr<Host> fromEnvironment();

    explicit Host(int control) : control_(control) {}

    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;
    ~Host();

    /// Blocks; nothing once `close` was called or the holder is gone.
    [[nodiscard]] std::optional<Accepted> accept();

    /// Held clients are sent over from here on.
    void ready() noexcept;

    /// Returns once the holder has taken the clients over, so nothing said to them afterwards reaches them.
    void restarting() noexcept;

    /// Wakes `accept` from any thread.
    void close() noexcept;

private:
    [[maybe_unused]] int control_;
    [[maybe_unused]] std::atomic<bool> holding_{false};
};

} // namespace basalt::wire::holder
