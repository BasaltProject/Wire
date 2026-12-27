#include <basalt/wire/holder/Supervisor.hpp>

#if defined(_WIN32)

namespace basalt::wire::holder {

bool supervisionSupported() noexcept { return false; }

int supervise(const SupervisorOptions& /*options*/) { return 1; }

} // namespace basalt::wire::holder

#else

#include "Channel.hpp"
#include "Relay.hpp"

#include <basalt/wire/common/logging/Logger.hpp>
#include <basalt/wire/io/TcpSocket.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <list>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

extern "C" char** environ;

namespace basalt::wire::holder {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kChildControl = 3;
constexpr std::size_t kCrashLimit = 5;
constexpr std::chrono::seconds kCrashWindow{60};

volatile std::sig_atomic_t gStopSignal = 0;

void onStopSignal(int number) { gStopSignal = number; }

void installSignals() {
    struct sigaction action{};
    action.sa_handler = onStopSignal;
    for (const int number : {SIGINT, SIGTERM, SIGHUP}) {
        static_cast<void>(sigaction(number, &action, nullptr));
    }
    action.sa_handler = SIG_IGN;
    static_cast<void>(sigaction(SIGPIPE, &action, nullptr));
}

class Supervisor {
public:
    Supervisor(const SupervisorOptions& options, wire::io::TcpListener listener)
        : options_(options), listener_(std::move(listener)) {
        haveTerminal_ = ::tcgetattr(STDIN_FILENO, &terminal_) == 0;
    }

    int run() {
        if (!launch()) {
            return 1;
        }
        while (true) {
            forwardStopSignal();
            poll();
            if (const std::optional<int> status = reap(); status.has_value()) {
                if (const std::optional<int> done = childExited(*status); done.has_value()) {
                    finish();
                    return *done;
                }
            }
        }
    }

private:
    [[nodiscard]] bool launch() {
        std::array<int, 2> pair{};
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair.data()) != 0) {
            return false;
        }
        static_cast<void>(::fcntl(pair[0], F_SETFD, FD_CLOEXEC));
        posix_spawn_file_actions_t actions{};
        static_cast<void>(posix_spawn_file_actions_init(&actions));
        static_cast<void>(posix_spawn_file_actions_adddup2(&actions, pair[1], kChildControl));
        std::vector<char*> arguments;
        for (const std::string& argument : options_.command) {
            arguments.push_back(const_cast<char*>(argument.c_str()));
        }
        arguments.push_back(nullptr);
        static_cast<void>(::setenv(channel::kEnvironment, std::to_string(kChildControl).c_str(), 1));
        // By name, so a binary replaced on disk is the one that comes back up.
        const int failed = ::posix_spawnp(&child_, arguments[0], &actions, nullptr, arguments.data(), environ);
        static_cast<void>(posix_spawn_file_actions_destroy(&actions));
        static_cast<void>(::close(pair[1]));
        if (failed != 0) {
            logger_.error([failed] { return std::string{"Could not start the process: "} + std::strerror(failed); });
            static_cast<void>(::close(pair[0]));
            return false;
        }
        control_ = pair[0];
        ready_ = false;
        restarting_ = false;
        return true;
    }

    void forwardStopSignal() {
        if (gStopSignal == 0) {
            return;
        }
        const auto number = static_cast<int>(gStopSignal);
        gStopSignal = 0;
        stopping_ = true;
        static_cast<void>(::kill(child_, number));
    }

    void poll() {
        std::vector<pollfd> watched;
        watched.push_back({.fd = control_, .events = POLLIN, .revents = 0});
        // While nobody is ready the kernel's backlog holds whoever is trying to join.
        const bool accepting = ready_ && !restarting_ && !stopping_;
        watched.push_back(
            {.fd = accepting ? static_cast<int>(listener_.nativeHandle()) : -1, .events = POLLIN, .revents = 0});
        for (const Relay& relay : relays_) {
            relay.watch(watched);
        }
        static_cast<void>(::poll(watched.data(), static_cast<nfds_t>(watched.size()), 100));
        // The control channel first: a restart announced there changes what the links' bytes mean.
        if ((watched[0].revents & (POLLIN | POLLHUP)) != 0) {
            readControl();
        }
        std::size_t at = 2;
        const Clock::time_point now = Clock::now();
        for (Relay& relay : relays_) {
            relay.turn(std::span{watched}.subspan(at, 2), now);
            at += 2;
        }
        if ((watched[1].revents & POLLIN) != 0) {
            accept();
        }
        attachWaiting();
        std::erase_if(relays_, [](const Relay& relay) { return relay.finished(); });
    }

    void readControl() {
        std::array<std::uint8_t, 16> said{};
        const ssize_t got = ::recv(control_, said.data(), said.size(), MSG_DONTWAIT);
        if (got == 0) {
            static_cast<void>(::close(control_));
            control_ = -1;
            return;
        }
        for (ssize_t index = 0; index < got; index++) {
            if (said[static_cast<std::size_t>(index)] == channel::kReady) {
                ready_ = true;
                served_ = true;
            } else if (said[static_cast<std::size_t>(index)] == channel::kRestarting) {
                restarting_ = true;
                holdAll();
                const std::uint8_t holding = channel::kHolding;
                static_cast<void>(::send(control_, &holding, 1, MSG_NOSIGNAL));
            }
        }
    }

    void holdAll() {
        if (!options_.keepPlayers) {
            return;
        }
        for (Relay& relay : relays_) {
            relay.hold();
        }
    }

    void accept() {
        std::expected<wire::io::TcpConnection, wire::io::SocketError> accepted = listener_.accept();
        if (accepted.has_value()) {
            relays_.emplace_back(std::move(*accepted));
        }
    }

    void attachWaiting() {
        if (!ready_ || restarting_ || control_ < 0) {
            return;
        }
        for (Relay& relay : relays_) {
            if (relay.waiting()) {
                relay.attach(control_);
            }
        }
    }

    [[nodiscard]] std::optional<int> reap() {
        int status = 0;
        if (::waitpid(child_, &status, WNOHANG) != child_) {
            return std::nullopt;
        }
        return status;
    }

    [[nodiscard]] std::optional<int> childExited(int status) {
        if (haveTerminal_) {
            static_cast<void>(::tcsetattr(STDIN_FILENO, TCSANOW, &terminal_));
        }
        if (control_ >= 0) {
            readControl();
        }
        if (control_ >= 0) {
            static_cast<void>(::close(control_));
            control_ = -1;
        }
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        const bool asked = restarting_ && code == 0;
        if (stopping_ || (code == 0 && !asked)) {
            // Its goodbye may still be in the links.
            for (Relay& relay : relays_) {
                relay.drop();
            }
            return code;
        }
        if (!asked) {
            // A server that never came up once has a problem a restart will not fix.
            if (!served_ || !options_.restartOnCrash) {
                return code;
            }
            const Clock::time_point now = Clock::now();
            crashes_.push_back(now);
            while (now - crashes_.front() > kCrashWindow) {
                crashes_.pop_front();
            }
            if (crashes_.size() > kCrashLimit) {
                logger_.error([] { return std::string{"It keeps crashing; giving up."}; });
                return code;
            }
            logger_.warn(
                [code] { return "The process died with status " + std::to_string(code) + "; starting it again."; });
            holdAll();
        }
        for (Relay& relay : relays_) {
            relay.drop();
        }
        ready_ = false;
        return launch() ? std::nullopt : std::optional<int>{1};
    }

    void finish() {
        // Whatever goodbye is still queued gets a moment to leave.
        const Clock::time_point deadline = Clock::now() + std::chrono::seconds{2};
        while (Clock::now() < deadline &&
               std::ranges::any_of(relays_, [](const Relay& relay) { return relay.pending(); })) {
            std::vector<pollfd> watched;
            for (const Relay& relay : relays_) {
                relay.watch(watched);
            }
            static_cast<void>(::poll(watched.data(), static_cast<nfds_t>(watched.size()), 50));
            std::size_t at = 0;
            for (Relay& relay : relays_) {
                relay.turn(std::span{watched}.subspan(at, 2), Clock::now());
                at += 2;
            }
        }
    }

    const SupervisorOptions& options_;
    wire::io::TcpListener listener_;
    wire::common::Logger logger_{"Supervisor"};
    std::list<Relay> relays_;
    std::deque<Clock::time_point> crashes_;
    termios terminal_{};
    bool haveTerminal_ = false;
    pid_t child_ = -1;
    int control_ = -1;
    bool ready_ = false;
    bool served_ = false;
    bool restarting_ = false;
    bool stopping_ = false;
};

} // namespace

bool supervisionSupported() noexcept { return true; }

int supervise(const SupervisorOptions& options) {
    const wire::common::Logger logger{"Supervisor"};
    const std::expected<wire::io::TcpAddress, wire::io::SocketError> address =
        wire::io::TcpAddress::literal(options.bind, options.port);
    if (!address.has_value() || options.command.empty()) {
        logger.error([&options] { return "Invalid bind address: " + options.bind; });
        return 1;
    }
    std::expected<wire::io::TcpListener, wire::io::SocketError> listener =
        wire::io::TcpListener::bind(*address, 128, options.dualStack);
    if (!listener.has_value()) {
        logger.error([&options] {
            return "Could not bind " + options.bind + " port " + std::to_string(options.port) +
                   ". Another server is probably already running on it.";
        });
        return 1;
    }
    static_cast<void>(::fcntl(static_cast<int>(listener->nativeHandle()), F_SETFD, FD_CLOEXEC));
    installSignals();
    return Supervisor{options, std::move(*listener)}.run();
}

} // namespace basalt::wire::holder

#endif
