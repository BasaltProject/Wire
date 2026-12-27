#if !defined(_WIN32)

#include "Relay.hpp"

#include "Channel.hpp"

#include <basalt/wire/io/HttpFile.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace basalt::wire::holder {
namespace {

constexpr std::size_t kHighWater = std::size_t{4} * 1024 * 1024;
constexpr std::chrono::seconds kKeepAliveEvery{5};
// How long a link may sit closed before the client is taken for kicked and not orphaned by a crash.
constexpr std::chrono::milliseconds kOrphanGrace{500};

void unblock(int socket) {
    static_cast<void>(::fcntl(socket, F_SETFL, ::fcntl(socket, F_GETFL) | O_NONBLOCK));
    static_cast<void>(::fcntl(socket, F_SETFD, FD_CLOEXEC));
}

/// False once the peer is gone.
[[nodiscard]] bool receive(int from, std::vector<std::uint8_t>& into, std::optional<wire::auth::Cfb8Cipher>* cipher) {
    std::array<std::uint8_t, std::size_t{64} * 1024> chunk{};
    const ssize_t got = ::recv(from, chunk.data(), chunk.size(), 0);
    if (got < 0) {
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
    if (got == 0) {
        return false;
    }
    const std::span<std::uint8_t> arrived{chunk.data(), static_cast<std::size_t>(got)};
    if (cipher != nullptr && cipher->has_value()) {
        (*cipher)->decrypt(arrived);
    }
    into.insert(into.end(), arrived.begin(), arrived.end());
    return true;
}

[[nodiscard]] bool drain(int to, std::vector<std::uint8_t>& from) {
    if (from.empty()) {
        return true;
    }
    const ssize_t sent = ::send(to, from.data(), from.size(), MSG_NOSIGNAL);
    if (sent < 0) {
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
    }
    from.erase(from.begin(), from.begin() + sent);
    return true;
}

/// A PROXY header precedes the first frame; zero while it is incomplete, nothing when there is none.
[[nodiscard]] std::optional<std::size_t> proxyHeader(std::span<const std::uint8_t> bytes) {
    constexpr std::array<std::uint8_t, 6> kText{'P', 'R', 'O', 'X', 'Y', ' '};
    constexpr std::array<std::uint8_t, 12> kBinary{13, 10, 13, 10, 0, 13, 10, 'Q', 'U', 'I', 'T', 10};
    const auto startsLike = [bytes](std::span<const std::uint8_t> signature) {
        const std::size_t shared = std::min(bytes.size(), signature.size());
        return std::ranges::equal(bytes.first(shared), signature.first(shared));
    };
    if (startsLike(kText)) {
        const auto end = std::ranges::find(bytes, std::uint8_t{'\n'});
        return end == bytes.end() ? 0 : static_cast<std::size_t>(end - bytes.begin()) + 1;
    }
    if (startsLike(kBinary)) {
        if (bytes.size() < 16) {
            return 0;
        }
        const std::size_t size = 16 + ((std::size_t{bytes[14]} << 8) | bytes[15]);
        return bytes.size() < size ? 0 : size;
    }
    return std::nullopt;
}

} // namespace

Relay::Relay(wire::io::TcpConnection client) : client_(std::move(client)) {
    const int socket = static_cast<int>(client_.nativeHandle());
    const int on = 1;
    static_cast<void>(::setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on));
    unblock(socket);
}

Relay::~Relay() { closeLink(); }

void Relay::watch(std::vector<pollfd>& into) const {
    pollfd client{.fd = -1, .events = 0, .revents = 0};
    pollfd link{.fd = -1, .events = 0, .revents = 0};
    if (!finished_ && !clientGone_) {
        client.fd = static_cast<int>(client_.nativeHandle());
        client.events = static_cast<short>((toLink_.size() < kHighWater && phase_ != Phase::Fresh ? POLLIN : 0) |
                                           (toClient_.empty() ? 0 : POLLOUT));
    }
    if (!finished_ && link_ >= 0) {
        link.fd = link_;
        link.events =
            static_cast<short>((toClient_.size() < kHighWater ? POLLIN : 0) | (toLink_.empty() ? 0 : POLLOUT));
    }
    into.push_back(client);
    into.push_back(link);
}

void Relay::turn(std::span<const pollfd> ready, std::chrono::steady_clock::time_point now) {
    if ((ready[0].revents & (POLLIN | POLLHUP | POLLERR)) != 0 && !finished_) {
        readClient();
    }
    if ((ready[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0 && !finished_ && link_ >= 0) {
        readLink();
    }
    if (orphanedSince_.has_value() && now - *orphanedSince_ > kOrphanGrace) {
        orphanedSince_.reset();
        closeLink();
        clientGone_ = true;
    }
    if (phase_ == Phase::Parked && !keepAlive_.empty() && now - lastKeepAlive_ > kKeepAliveEvery) {
        lastKeepAlive_ = now;
        sendToClient(keepAlive_);
    }
    flush();
}

void Relay::readClient() {
    if (!receive(static_cast<int>(client_.nativeHandle()), fromClient_, &decrypt_)) {
        // The process behind reads an end of stream and saves the player before its own end closes.
        if (link_ >= 0) {
            static_cast<void>(::shutdown(link_, SHUT_WR));
        }
        finish();
        return;
    }
    takeFromClient();
}

void Relay::takeFromClient() {
    std::size_t used = 0;
    if (!started_) {
        const std::optional<std::size_t> header = proxyHeader(fromClient_);
        if (header == std::size_t{0}) {
            return;
        }
        used = header.value_or(0);
        if (fromClient_.size() <= used) {
            toLink_.insert(toLink_.end(), fromClient_.begin(), fromClient_.end());
            fromClient_.clear();
            return;
        }
        const std::span<const std::uint8_t> opening = std::span{fromClient_}.subspan(used);
        const bool http = wire::io::httpFile::mayBeRequest(opening);
        if (http && opening.size() < 4) {
            return;
        }
        // parity: a legacy ping is not framed, so it is relayed as it comes, and neither is a pack download.
        raw_ = http || opening.front() == 0xFE;
        started_ = true;
        toLink_.insert(toLink_.end(), fromClient_.begin(), fromClient_.begin() + static_cast<std::ptrdiff_t>(used));
    }
    while (used < fromClient_.size()) {
        const std::span<const std::uint8_t> rest = std::span{fromClient_}.subspan(used);
        std::size_t size = rest.size();
        if (!raw_) {
            const std::optional<Unit> unit = nextUnit(rest);
            if (!unit.has_value()) {
                break;
            }
            if (unit->size == 0 || unit->message.has_value()) {
                finish();
                return;
            }
            size = unit->size;
        }
        const std::span<const std::uint8_t> frame = rest.first(size);
        used += size;
        if (phase_ == Phase::Leaving) {
            if (std::ranges::equal(frame, hold_->acknowledged)) {
                phase_ = Phase::Parked;
                lastKeepAlive_ = std::chrono::steady_clock::now();
            }
        } else if (!keepAliveReply_.empty() && std::ranges::equal(frame, keepAliveReply_)) {
            // Answers to the holder's own keep-alives stay here.
            continue;
        } else if (phase_ == Phase::Linked) {
            toLink_.insert(toLink_.end(), frame.begin(), frame.end());
        }
    }
    fromClient_.erase(fromClient_.begin(), fromClient_.begin() + static_cast<std::ptrdiff_t>(used));
}

void Relay::readLink() {
    const bool open = receive(link_, fromLink_, nullptr);
    takeFromLink();
    if (!open && link_ >= 0) {
        static_cast<void>(::close(link_));
        link_ = -1;
        if (phase_ == Phase::Linked) {
            orphanedSince_ = std::chrono::steady_clock::now();
        }
    }
}

void Relay::takeFromLink() {
    if (raw_) {
        sendToClient(fromLink_);
        fromLink_.clear();
        return;
    }
    std::size_t used = 0;
    while (!finished_) {
        const std::span<const std::uint8_t> rest = std::span{fromLink_}.subspan(used);
        const std::optional<Unit> unit = nextUnit(rest);
        if (!unit.has_value()) {
            break;
        }
        if (unit->size == 0) {
            finish();
            return;
        }
        used += unit->size;
        // A process on its way out no longer speaks to a client that was taken from it.
        if (phase_ != Phase::Linked) {
            continue;
        }
        if (unit->message.has_value()) {
            apply(*unit->message);
        } else {
            sendToClient(rest.first(unit->size));
        }
    }
    fromLink_.erase(fromLink_.begin(), fromLink_.begin() + static_cast<std::ptrdiff_t>(used));
}

void Relay::apply(const Message& message) {
    switch (message.kind) {
    case MessageKind::Keys:
        if (const std::optional<Keys> keys = decodeKeys(message.payload); keys.has_value()) {
            decrypt_ = wire::auth::Cfb8Cipher::create(keys->inboundKey, keys->inboundIv);
            encrypt_ = wire::auth::Cfb8Cipher::create(keys->outboundKey, keys->outboundIv);
        }
        if (!decrypt_.has_value() || !encrypt_.has_value()) {
            finish();
        }
        return;
    case MessageKind::Hold:
        hold_ = decodeHold(message.payload);
        if (hold_.has_value()) {
            keepAlive_ = hold_->keepAlive;
            keepAliveReply_ = hold_->keepAliveReply;
            resume_ = hold_->resume;
        }
        return;
    case MessageKind::Release:
        hold_.reset();
        resume_.clear();
        return;
    }
}

void Relay::sendToClient(std::span<const std::uint8_t> frames) {
    const std::size_t at = toClient_.size();
    toClient_.insert(toClient_.end(), frames.begin(), frames.end());
    if (encrypt_.has_value()) {
        encrypt_->encrypt(std::span{toClient_}.subspan(at));
    }
}

void Relay::hold() {
    if (finished_ || phase_ != Phase::Linked) {
        return;
    }
    if (hold_.has_value()) {
        sendToClient(hold_->reconfigure);
        phase_ = Phase::Leaving;
        orphanedSince_.reset();
        // Ends the old session now, so it saves the player before the next process loads them.
        if (link_ >= 0) {
            static_cast<void>(::shutdown(link_, SHUT_WR));
        }
        toLink_.clear();
        flush();
    } else if (!resume_.empty()) {
        // Carried over and still configuring: the next process takes it from there.
        closeLink();
        phase_ = Phase::Parked;
        orphanedSince_.reset();
        lastKeepAlive_ = std::chrono::steady_clock::now();
    }
}

void Relay::drop() {
    if (phase_ == Phase::Fresh) {
        return;
    }
    if (phase_ == Phase::Leaving || phase_ == Phase::Parked) {
        closeLink();
        return;
    }
    if (link_ >= 0) {
        readLink();
    }
    closeLink();
    clientGone_ = true;
    flush();
}

void Relay::attach(int control) {
    std::array<int, 2> pair{};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair.data()) != 0) {
        finish();
        return;
    }
    unblock(pair[0]);

    std::uint8_t kind = channel::kClient;
    iovec data{.iov_base = &kind, .iov_len = 1};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> ancillary{};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = ancillary.data();
    message.msg_controllen = ancillary.size();
    cmsghdr* header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(int));
    std::memcpy(CMSG_DATA(header), &pair[1], sizeof(int));
    const bool passed = ::sendmsg(control, &message, MSG_NOSIGNAL) == 1;
    static_cast<void>(::close(pair[1]));
    if (!passed) {
        static_cast<void>(::close(pair[0]));
        return;
    }

    const std::string& address = client_.remoteAddress();
    const std::uint16_t port = client_.remotePort();
    std::vector<std::uint8_t> greeting{static_cast<std::uint8_t>(port >> 8), static_cast<std::uint8_t>(port),
                                       static_cast<std::uint8_t>(address.size())};
    for (int shift = 24; shift >= 0; shift -= 8) {
        greeting.push_back(static_cast<std::uint8_t>(resume_.size() >> shift));
    }
    greeting.insert(greeting.end(), address.begin(), address.end());
    greeting.insert(greeting.end(), resume_.begin(), resume_.end());
    link_ = pair[0];
    toLink_.insert(toLink_.begin(), greeting.begin(), greeting.end());
    fromLink_.clear();
    hold_.reset();
    phase_ = Phase::Linked;
    flush();
}

void Relay::flush() {
    if (finished_) {
        return;
    }
    if (link_ >= 0 && !drain(link_, toLink_)) {
        toLink_.clear();
    }
    if (!drain(static_cast<int>(client_.nativeHandle()), toClient_)) {
        finish();
        return;
    }
    // Closed by the process behind: whatever it said last has to reach the client first.
    if (clientGone_ && toClient_.empty()) {
        finish();
    }
}

void Relay::closeLink() noexcept {
    if (link_ >= 0) {
        static_cast<void>(::close(link_));
        link_ = -1;
    }
    toLink_.clear();
    fromLink_.clear();
}

void Relay::finish() noexcept {
    finished_ = true;
    closeLink();
    client_.close();
}

} // namespace basalt::wire::holder

#endif
