#pragma once

#include <basalt/wire/auth/Cfb8Cipher.hpp>
#include <basalt/wire/holder/Link.hpp>
#include <basalt/wire/io/TcpSocket.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <poll.h>
#include <span>
#include <vector>

namespace basalt::wire::holder {

/// One client's socket and its link to the process behind, which can be replaced under it.
class Relay {
public:
    explicit Relay(wire::io::TcpConnection client);

    Relay(const Relay&) = delete;
    Relay& operator=(const Relay&) = delete;
    Relay(Relay&&) = delete;
    Relay& operator=(Relay&&) = delete;
    ~Relay();

    /// Always appends two entries, the client's and the link's.
    void watch(std::vector<pollfd>& into) const;
    void turn(std::span<const pollfd> ready, std::chrono::steady_clock::time_point now);

    /// The process behind is going away: keep the client if it left a `Hold`.
    void hold();
    /// The process behind is gone: give up the link, and the client too unless it is held.
    void drop();

    [[nodiscard]] bool waiting() const noexcept { return phase_ == Phase::Parked || phase_ == Phase::Fresh; }

    void attach(int control);

    [[nodiscard]] bool finished() const noexcept { return finished_; }

    [[nodiscard]] bool pending() const noexcept { return !finished_ && !toClient_.empty(); }

private:
    enum class Phase : std::uint8_t {
        Fresh,   // never linked
        Linked,  // relaying
        Leaving, // told to reconfigure, its acknowledgement not in yet
        Parked,  // in configuration with nothing behind it
    };

    void readClient();
    void readLink();
    void flush();
    void takeFromClient();
    void takeFromLink();
    void apply(const Message& message);
    void sendToClient(std::span<const std::uint8_t> frames);
    void closeLink() noexcept;
    void finish() noexcept;

    wire::io::TcpConnection client_;
    int link_ = -1;
    Phase phase_ = Phase::Fresh;
    bool finished_ = false;
    bool clientGone_ = false;
    bool raw_ = false;
    bool started_ = false;
    std::optional<std::chrono::steady_clock::time_point> orphanedSince_;
    std::chrono::steady_clock::time_point lastKeepAlive_;
    std::optional<Hold> hold_;
    /// What the next process is told about a client that was carried over.
    std::vector<std::uint8_t> resume_;
    std::vector<std::uint8_t> keepAlive_;
    std::vector<std::uint8_t> keepAliveReply_;
    std::optional<wire::auth::Cfb8Cipher> decrypt_;
    std::optional<wire::auth::Cfb8Cipher> encrypt_;
    std::vector<std::uint8_t> fromClient_;
    std::vector<std::uint8_t> fromLink_;
    std::vector<std::uint8_t> toClient_;
    std::vector<std::uint8_t> toLink_;
};

} // namespace basalt::wire::holder
