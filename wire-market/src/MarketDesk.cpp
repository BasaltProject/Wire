#include <basalt/wire/market/MarketDesk.hpp>

#include <utility>

namespace basalt::wire::market {
namespace {
constexpr std::size_t kMaxJobs = 8;
}

MarketDesk::MarketDesk(MarketSettings settings, Changed changed)
    : market_(std::move(settings)), changed_(std::move(changed)),
      worker_([this](std::stop_token stop) { work(std::move(stop)); }) {}

MarketDesk::~MarketDesk() { close(); }

void MarketDesk::close() {
    // The worker is the one that starts the linker, so it has to be gone before the linker is touched.
    worker_.request_stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    linker_.request_stop();
    if (linker_.joinable()) {
        linker_.join();
    }
}

void MarketDesk::enqueue(const Say& say, Work run) {
    {
        const std::lock_guard lock{mutex_};
        if (jobs_.size() < kMaxJobs) {
            jobs_.push_back({say, std::move(run)});
            wake_.notify_one();
            return;
        }
    }
    say({Tone::Bad, "Too many plugin downloads are waiting. Try again in a moment."});
}

void MarketDesk::work(std::stop_token stop) {
    while (true) {
        Job job;
        {
            std::unique_lock lock{mutex_};
            if (!wake_.wait(lock, stop, [this] { return !jobs_.empty(); }) || stop.stop_requested()) {
                return;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        job.run(stop, [&job, &stop](const Line& line) {
            if (!stop.stop_requested()) {
                job.say(line);
            }
        });
    }
}

void MarketDesk::finish(const std::expected<std::vector<Listing>, std::string>& done, std::string_view verb,
                        const std::stop_token& stop, const Say& say, const Say& asked) {
    if (!done.has_value()) {
        say({Tone::Bad, "Nothing was changed: " + done.error() + "."});
        return;
    }
    std::vector<std::string> ids;
    for (const Listing& listing : *done) {
        say({Tone::Info,
             std::string{verb} + " " + listing.name + " " + listing.version + " by " + listing.author + "."});
        ids.push_back(listing.id);
    }
    if (changed_ && !stop.stop_requested()) {
        changed_(ids, asked);
    }
}

void MarketDesk::search(std::string query, Say say) {
    enqueue(say, [this, query = std::move(query)](std::stop_token stop, const Say& say) {
        const auto found = market_.search(query, std::move(stop));
        if (!found.has_value()) {
            say({Tone::Bad, "The search failed: " + found.error() + "."});
            return;
        }
        if (found->empty()) {
            say({Tone::Info, "No published plugin matches that."});
            return;
        }
        for (const Listing& listing : *found) {
            say({Tone::Info, listing.id + " " + listing.version + " (" +
                                 (listing.price.empty() ? std::string{"free"} : listing.price) + ") " +
                                 listing.summary});
        }
        say({Tone::Good, "/plugins install <id> installs one."});
    });
}

void MarketDesk::install(std::string id, std::string version, Say asked) {
    enqueue(asked,
            [this, id = std::move(id), version = std::move(version), asked](std::stop_token stop, const Say& say) {
                finish(market_.install(id, version, stop), "Downloaded", stop, say, asked);
            });
}

void MarketDesk::update(std::string id, Say asked) {
    enqueue(asked, [this, id = std::move(id), asked](std::stop_token stop, const Say& say) {
        const auto done = market_.update(id, stop);
        if (done.has_value() && done->empty()) {
            say({Tone::Good, "Everything from the marketplace is up to date."});
            return;
        }
        finish(done, "Updated to", stop, say, asked);
    });
}

void MarketDesk::login(Say asked) {
    enqueue(asked, [this, asked](std::stop_token stop, const Say& say) {
        const auto link = market_.beginLink(std::move(stop));
        if (!link.has_value()) {
            say({Tone::Bad, "Could not start: " + link.error() + "."});
            return;
        }
        say({Tone::Info, "Open this address and approve the code " + link->userCode + ":", link->url});
        linker_ = std::jthread{[this, asked, link = *link](std::stop_token waiting) {
            const auto user = market_.awaitLink(link, waiting);
            if (waiting.stop_requested()) {
                return;
            }
            asked(user.has_value() ? Line{Tone::Good, "Linked to the account of " + *user + "."}
                                   : Line{Tone::Bad, "Not linked: " + user.error() + "."});
        }};
    });
}

void MarketDesk::logout(Say say) {
    enqueue(say, [this](std::stop_token stop, const Say& say) {
        say(market_.unlink(std::move(stop)) ? Line{Tone::Good, "The account is no longer linked."}
                                            : Line{Tone::Info, "No account was linked."});
    });
}

} // namespace basalt::wire::market
