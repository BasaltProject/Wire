#pragma once

#include <basalt/wire/io/TcpSocket.hpp>
#include <basalt/wire/packhost/PackCatalogue.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

/// Downloads of the catalogue's packs, on the game port or on one of their own.
namespace basalt::wire::packhost {

/// Where clients are to fetch a served pack from; empty when nothing they could reach can be named.
[[nodiscard]] std::string downloadUrl(const PackSettings& settings, const JavaPack& pack,
                                      std::string_view handshakeAddress, std::uint16_t handshakePort, bool behindProxy);

class PackDownloads {
public:
    explicit PackDownloads(PackCatalogue& catalogue) : catalogue_(catalogue) {}

    PackDownloads(const PackDownloads&) = delete;
    PackDownloads& operator=(const PackDownloads&) = delete;

    ~PackDownloads() { stop(); }

    /// Peeks at a new game connection, whose bytes are left unread unless it turns out to be a download.
    [[nodiscard]] bool isRequest(const io::TcpConnection& connection) const;

    /// Answers one request and leaves the connection to be closed.
    void serve(io::TcpConnection& connection);

    /// Listens on `port` for downloads alone, for servers whose game port cannot take them.
    [[nodiscard]] bool listen(std::uint16_t port);

    void stop();

private:
    struct Worker {
        std::shared_ptr<std::atomic<bool>> finished;
        std::int64_t socket = -1;
        std::jthread thread;
    };

    PackCatalogue& catalogue_;
    std::atomic<std::int32_t> active_{0};
    std::optional<io::TcpListener> listener_;
    std::mutex workersLock_;
    std::vector<Worker> workers_;
    std::jthread acceptor_;
};

} // namespace basalt::wire::packhost
