#include "Channel.hpp"

#include <basalt/wire/holder/Host.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#if !defined(_WIN32)
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace basalt::wire::holder {

#if defined(_WIN32)

std::shared_ptr<Host> Host::fromEnvironment() { return nullptr; }

Host::~Host() = default;

std::optional<Host::Accepted> Host::accept() { return std::nullopt; }

void Host::ready() noexcept {}

void Host::restarting() noexcept {}

void Host::close() noexcept {}

#else

namespace {

[[nodiscard]] bool readExactly(int from, std::span<std::uint8_t> into) {
    while (!into.empty()) {
        const ssize_t got = ::read(from, into.data(), into.size());
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            return false;
        }
        into = into.subspan(static_cast<std::size_t>(got));
    }
    return true;
}

/// A client's link, or nothing once the channel is over; `holding` notes the holder's answer on the way.
[[nodiscard]] int receiveSocket(int control, std::atomic<bool>& holding) {
    std::uint8_t kind = 0;
    iovec data{.iov_base = &kind, .iov_len = 1};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> ancillary{};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = ancillary.data();
    message.msg_controllen = ancillary.size();
    ssize_t got = 0;
    while (true) {
        message.msg_controllen = ancillary.size();
        got = ::recvmsg(control, &message, 0);
        if (got == 1 && kind == channel::kHolding) {
            holding.store(true);
        } else if (got >= 0 || errno != EINTR) {
            break;
        }
    }
    const cmsghdr* header = got == 1 ? CMSG_FIRSTHDR(&message) : nullptr;
    if (header == nullptr || kind != channel::kClient || header->cmsg_type != SCM_RIGHTS) {
        return -1;
    }
    int received = -1;
    std::memcpy(&received, CMSG_DATA(header), sizeof(int));
    static_cast<void>(::fcntl(received, F_SETFD, FD_CLOEXEC));
    return received;
}

void say(int control, std::uint8_t what) noexcept {
    while (::send(control, &what, 1, MSG_NOSIGNAL) < 0 && errno == EINTR) {
    }
}

} // namespace

std::shared_ptr<Host> Host::fromEnvironment() {
    const char* value = std::getenv(channel::kEnvironment);
    if (value == nullptr) {
        return nullptr;
    }
    const int control = std::atoi(value);
    // Whatever this process starts must not mistake itself for the held one.
    static_cast<void>(::unsetenv(channel::kEnvironment));
    if (control <= 2 || ::fcntl(control, F_SETFD, FD_CLOEXEC) != 0) {
        return nullptr;
    }
    return std::make_shared<Host>(control);
}

Host::~Host() { static_cast<void>(::close(control_)); }

std::optional<Host::Accepted> Host::accept() {
    while (true) {
        const int link = receiveSocket(control_, holding_);
        if (link < 0) {
            return std::nullopt;
        }
        // Greeting: port, address length, resume length, then the two strings.
        std::array<std::uint8_t, 7> head{};
        std::string address;
        std::vector<std::uint8_t> resume;
        bool greeted = readExactly(link, head);
        if (greeted) {
            address.resize(head[2]);
            resume.resize((std::size_t{head[3]} << 24) | (std::size_t{head[4]} << 16) | (std::size_t{head[5]} << 8) |
                          head[6]);
            greeted = readExactly(link, {reinterpret_cast<std::uint8_t*>(address.data()), address.size()}) &&
                      readExactly(link, resume);
        }
        if (!greeted) {
            static_cast<void>(::close(link));
            continue;
        }
        const auto port = static_cast<std::uint16_t>((head[0] << 8) | head[1]);
        return Accepted{.connection = wire::io::TcpConnection::adopt(link, std::move(address), port),
                        .resume = std::move(resume)};
    }
}

void Host::ready() noexcept { say(control_, channel::kReady); }

void Host::restarting() noexcept {
    holding_.store(false);
    say(control_, channel::kRestarting);
    // The thread in `accept` reads the answer; a holder that never gives it must not stall the restart.
    for (int waited = 0; waited < 200 && !holding_.load(); waited++) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
}

void Host::close() noexcept { static_cast<void>(::shutdown(control_, SHUT_RD)); }

#endif

} // namespace basalt::wire::holder
