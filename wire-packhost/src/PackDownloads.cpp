#include <basalt/wire/common/timings/NativeSampler.hpp>
#include <basalt/wire/io/HttpFile.hpp>
#include <basalt/wire/packhost/PackDownloads.hpp>

#include <algorithm>
#include <array>
#include <chrono>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#endif

namespace basalt::wire::packhost {
namespace {

using namespace std::chrono_literals;

// Each download holds a thread and a socket, so strangers may only hold this many.
constexpr std::int32_t kMaxDownloads = 64;

constexpr auto kRequestLimit = 10s;

constexpr auto kTransferLimit = 10min;

// A peer that takes or says nothing for this long is dropped.
constexpr std::int32_t kStallSeconds = 20;

#if defined(_WIN32)
using Handle = SOCKET;
using Length = int;
#else
using Handle = int;
using Length = std::size_t;
#endif

void limitStalls(const std::int64_t handle) {
#if defined(_WIN32)
    const DWORD value = kStallSeconds * 1000;
#else
    const timeval value{.tv_sec = kStallSeconds, .tv_usec = 0};
#endif
    for (const int option : {SO_RCVTIMEO, SO_SNDTIMEO}) {
        static_cast<void>(::setsockopt(static_cast<Handle>(handle), SOL_SOCKET, option,
                                       static_cast<const char*>(static_cast<const void*>(&value)), sizeof(value)));
    }
}

std::size_t peek(const std::int64_t handle, std::array<std::uint8_t, 5>& into) {
    const auto got = ::recv(static_cast<Handle>(handle), static_cast<char*>(static_cast<void*>(into.data())),
                            static_cast<Length>(into.size()), MSG_PEEK);
    return got > 0 ? static_cast<std::size_t>(got) : 0;
}

void shut(const std::int64_t handle) {
#if defined(_WIN32)
    ::shutdown(static_cast<Handle>(handle), SD_BOTH);
#else
    ::shutdown(static_cast<Handle>(handle), SHUT_RDWR);
#endif
}

} // namespace

std::string downloadUrl(const PackSettings& settings, const JavaPack& pack, const std::string_view handshakeAddress,
                        const std::uint16_t handshakePort, const bool behindProxy) {
    if (!pack.url.empty()) {
        return pack.url;
    }
    const std::string path = std::string{kDownloadPrefix} + pack.file;
    if (!settings.publicUrl.empty()) {
        std::string_view base = settings.publicUrl;
        while (base.ends_with('/')) {
            base.remove_suffix(1);
        }
        return std::string{base} + path;
    }
    // Behind a proxy the address the client typed is the proxy's, whose game port takes no downloads.
    if (behindProxy && settings.httpPort == 0) {
        return {};
    }
    const std::string host = downloadHost(handshakeAddress);
    const std::int32_t port = settings.httpPort != 0 ? settings.httpPort : handshakePort;
    return host.empty() || port == 0 ? std::string{} : "http://" + host + ":" + std::to_string(port) + path;
}

bool PackDownloads::isRequest(const io::TcpConnection& connection) const {
    if (!catalogue_.servesFiles()) {
        return false;
    }
    std::array<std::uint8_t, 5> prefix{};
    // A request line may arrive a byte at a time; a game client's first packet never looks like one.
    for (int attempt = 0; attempt < 200; ++attempt) {
        const std::size_t got = peek(connection.nativeHandle(), prefix);
        const std::span<const std::uint8_t> seen{prefix.data(), got};
        if (got == 0 || !io::httpFile::mayBeRequest(seen)) {
            return false;
        }
        if (got == prefix.size() || (got == 4 && prefix[3] == ' ')) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

void PackDownloads::serve(io::TcpConnection& connection) {
    limitStalls(connection.nativeHandle());
    const auto request = io::httpFile::readRequest(connection, kRequestLimit);
    if (!request) {
        return;
    }
    const auto file = catalogue_.fileFor(request->path);
    if (!file) {
        io::httpFile::sendStatus(connection, 404);
        return;
    }
    if (active_.fetch_add(1) >= kMaxDownloads) {
        io::httpFile::sendStatus(connection, 503);
    } else {
        static_cast<void>(
            io::httpFile::sendFile(connection, *file, "application/zip", request->headersOnly, kTransferLimit));
    }
    active_.fetch_sub(1);
}

bool PackDownloads::listen(const std::uint16_t port) {
    auto bound = io::TcpListener::bind(port);
    if (!bound) {
        return false;
    }
    listener_ = std::move(*bound);
    acceptor_ = std::jthread{[this] {
        common::nameCurrentThread("PackHttp");
        while (true) {
            auto accepted = listener_->accept();
            if (!accepted) {
                return;
            }
            const std::lock_guard<std::mutex> guard{workersLock_};
            std::erase_if(workers_, [](const Worker& worker) { return worker.finished->load(); });
            if (workers_.size() >= kMaxDownloads) {
                continue;
            }
            auto finished = std::make_shared<std::atomic<bool>>(false);
            const std::int64_t socket = accepted->nativeHandle();
            workers_.push_back(
                Worker{finished, socket, std::jthread{[this, finished, connection = std::move(*accepted)]() mutable {
                           serve(connection);
                           finished->store(true);
                       }}});
        }
    }};
    return true;
}

void PackDownloads::stop() {
    if (listener_) {
        listener_->close();
    }
    if (acceptor_.joinable()) {
        acceptor_.join();
    }
    listener_.reset();
    const std::lock_guard<std::mutex> guard{workersLock_};
    for (const Worker& worker : workers_) {
        if (!worker.finished->load()) {
            shut(worker.socket);
        }
    }
    workers_.clear();
}

} // namespace basalt::wire::packhost
