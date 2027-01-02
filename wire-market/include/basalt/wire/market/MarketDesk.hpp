#pragma once

#include <basalt/wire/market/Marketplace.hpp>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace basalt::wire::market {

enum class Tone : std::uint8_t { Info, Good, Bad };

struct Line {
    Tone tone = Tone::Info;
    std::string text;
    /// An address to open, shown after the text; empty for none.
    std::string url{};
};

/// Called from a worker thread.
using Say = std::function<void(const Line&)>;

/// The `/plugins` subcommands that use the network, run away from the thread that asked for them.
class MarketDesk {
public:
    /// `changed` gets the ids just written to the plugins folder, for the product to load them.
    using Changed = std::function<void(const std::vector<std::string>& ids, const Say& say)>;

    MarketDesk(MarketSettings settings, Changed changed);
    ~MarketDesk();
    MarketDesk(const MarketDesk&) = delete;
    MarketDesk& operator=(const MarketDesk&) = delete;

    /// Abandons what is running and waits for it; nothing is said or changed afterwards.
    void close();

    void search(std::string query, Say say);

    void install(std::string id, std::string version, Say say);

    void update(std::string id, Say say);

    void login(Say say);

    void logout(Say say);

private:
    /// Its `say` goes quiet once the desk is closing; the one the caller gave does not.
    using Work = std::function<void(std::stop_token stop, const Say& say)>;

    struct Job {
        Say say;
        Work run;
    };

    void enqueue(const Say& say, Work run);

    void work(std::stop_token stop);

    void finish(const std::expected<std::vector<Listing>, std::string>& done, std::string_view verb,
                const std::stop_token& stop, const Say& say, const Say& asked);

    Marketplace market_;
    Changed changed_;
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::deque<Job> jobs_;
    std::jthread linker_;
    std::jthread worker_;
};

} // namespace basalt::wire::market
