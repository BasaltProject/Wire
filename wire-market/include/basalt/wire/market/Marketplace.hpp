#pragma once

#include <basalt/wire/plugins/PluginManifest.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace basalt::wire::market {

struct MarketRequest {
    std::string method = "GET";
    std::string url;
    std::string body;
    std::string token;
};

struct MarketReply {
    std::int32_t status = 0;
    std::vector<std::uint8_t> body;
};

using MarketTransport =
    std::function<std::expected<MarketReply, std::string>(const MarketRequest& request, std::stop_token stop)>;

struct MarketSettings {
    /// Where the plugins are published, such as https://basaltmc.org.
    std::string url;
    /// "server" or "proxy".
    std::string product;
    /// The package extension with its dot.
    std::string extension;
    std::string directory = "plugins";
    std::string stateFile = ".basalt/marketplace.json";
    /// The CA to trust instead of the system's; empty for the system's.
    std::string trustPem;
    /// Replaces HTTPS, for tests.
    MarketTransport transport;
};

struct Listing {
    std::string id;
    std::string name;
    std::string summary;
    std::string author;
    std::string url;
    /// Such as "4.99 EUR"; empty when it is free.
    std::string price;
    std::string version;
    std::string sha256;
    std::int32_t api = 0;
    std::vector<plugins::PluginDependency> dependencies;
};

struct LinkRequest {
    std::string deviceCode;
    std::string userCode;
    std::string url;
    std::chrono::seconds interval{5};
    std::chrono::seconds lifetime{900};
};

/// The published plugins as one server or proxy sees them. Every call blocks on the network.
class Marketplace {
public:
    explicit Marketplace(MarketSettings settings);

    [[nodiscard]] std::expected<std::vector<Listing>, std::string> search(std::string_view query, std::stop_token stop);

    /// Writes the plugin and the ones it needs; nothing is written unless all of them arrived intact.
    [[nodiscard]] std::expected<std::vector<Listing>, std::string>
    install(std::string_view id, std::string_view version, std::stop_token stop);

    /// Updates one plugin that came from here, or all of them when `id` is empty. Empty when nothing was older.
    [[nodiscard]] std::expected<std::vector<Listing>, std::string> update(std::string_view id, std::stop_token stop);

    [[nodiscard]] std::expected<LinkRequest, std::string> beginLink(std::stop_token stop);

    /// Waits until the operator approves the code; the name of the account on success.
    [[nodiscard]] std::expected<std::string, std::string> awaitLink(const LinkRequest& link, std::stop_token stop);

    /// Forgets the account here and on the site; false when none was linked.
    bool unlink(std::stop_token stop);

private:
    struct Present;
    struct Download;

    [[nodiscard]] std::expected<MarketReply, std::string> ask(MarketRequest request, std::stop_token stop) const;

    [[nodiscard]] std::expected<Listing, std::string> listing(std::string_view id, std::string_view version,
                                                              std::stop_token stop) const;

    [[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string>
    download(const Listing& listing, const std::string& token, std::stop_token stop) const;

    [[nodiscard]] std::expected<std::vector<Present>, std::string> present() const;

    [[nodiscard]] std::expected<std::vector<Listing>, std::string>
    fetchAll(std::vector<std::pair<std::string, std::string>> wanted, std::stop_token stop);

    [[nodiscard]] std::expected<void, std::string> place(const std::vector<Download>& downloads,
                                                         const std::vector<Present>& here);

    MarketSettings settings_;
    std::mutex mutex_;
};

} // namespace basalt::wire::market
