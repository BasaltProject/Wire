#include "MarketState.hpp"

#include <basalt/wire/auth/HttpsClient.hpp>
#include <basalt/wire/common/hash/Sha256.hpp>
#include <basalt/wire/common/json/Json.hpp>
#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/market/Marketplace.hpp>
#include <basalt/wire/plugins/PluginPackage.hpp>
#include <basalt/wire/plugins/PluginSignature.hpp>

#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <set>
#include <span>
#include <system_error>

namespace basalt::wire::market {
namespace {
namespace fs = std::filesystem;
using common::JsonObject;
using common::JsonValue;

constexpr std::size_t kMaxPackageBytes = 64UL * 1024UL * 1024UL;
constexpr std::size_t kMaxPlugins = 64;
constexpr auto kRequestTimeout = std::chrono::minutes{2};

[[nodiscard]] bool isAlphanumeric(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/// Ids become file names, so one from the network has to be exactly what a manifest may hold.
[[nodiscard]] bool isPluginId(std::string_view id) {
    return !id.empty() && id.size() <= 64 && id.front() >= 'a' && id.front() <= 'z' &&
           std::ranges::all_of(id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

[[nodiscard]] bool isVersion(std::string_view version) {
    return !version.empty() && version.size() <= 64 && isAlphanumeric(version.front()) &&
           std::ranges::all_of(version, [](char c) { return isAlphanumeric(c) || c == '.' || c == '+' || c == '-'; });
}

[[nodiscard]] std::string encoded(std::string_view text) {
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        if (isAlphanumeric(c) || c == '-' || c == '_' || c == '.') {
            out.push_back(c);
            continue;
        }
        const auto byte = static_cast<unsigned char>(c);
        out.push_back('%');
        out.push_back(kHex[byte >> 4U]);
        out.push_back(kHex[byte & 0xFU]);
    }
    return out;
}

/// Text from the site ends up in a console, where control characters could forge lines or colours.
[[nodiscard]] std::string printable(std::string_view text) {
    std::string out;
    for (const char c : text.substr(0, 300)) {
        const auto byte = static_cast<unsigned char>(c);
        out.push_back(byte < 32 || byte == 127 ? ' ' : c);
    }
    return out;
}

[[nodiscard]] std::string textOf(const JsonObject& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    const std::string* text = value == nullptr ? nullptr : value->get<std::string>();
    return text == nullptr ? std::string{} : printable(*text);
}

[[nodiscard]] std::int64_t numberOf(const JsonObject& object, std::string_view key, std::int64_t fallback) {
    const JsonValue* value = object.find(key);
    const std::int64_t* number = value == nullptr ? nullptr : value->get<std::int64_t>();
    return number == nullptr ? fallback : *number;
}

[[nodiscard]] std::optional<JsonObject> objectOf(const MarketReply& reply) {
    const auto parsed =
        common::parseJson(std::string_view{reinterpret_cast<const char*>(reply.body.data()), reply.body.size()});
    const JsonObject* object = parsed.has_value() ? parsed->get<JsonObject>() : nullptr;
    return object == nullptr ? std::nullopt : std::optional{*object};
}

[[nodiscard]] std::optional<Listing> listingOf(const JsonObject& object) {
    Listing listing{.id = textOf(object, "id"),
                    .name = textOf(object, "name"),
                    .summary = textOf(object, "summary"),
                    .author = textOf(object, "author"),
                    .url = textOf(object, "url"),
                    .price = {},
                    .version = textOf(object, "version"),
                    .sha256 = textOf(object, "sha256"),
                    .api = static_cast<std::int32_t>(numberOf(object, "api", 0)),
                    .dependencies = {}};
    if (!isPluginId(listing.id) || !isVersion(listing.version) || listing.sha256.size() != 64) {
        return std::nullopt;
    }
    const JsonValue* price = object.find("price");
    if (const JsonObject* parts = price == nullptr ? nullptr : price->get<JsonObject>(); parts != nullptr) {
        listing.price = textOf(*parts, "amount") + " " + textOf(*parts, "currency");
    }
    const JsonValue* needs = object.find("dependencies");
    if (const JsonObject* table = needs == nullptr ? nullptr : needs->get<JsonObject>(); table != nullptr) {
        for (const std::string& id : table->names()) {
            if (!isPluginId(id)) {
                return std::nullopt;
            }
            listing.dependencies.push_back({.id = id, .requirement = textOf(*table, id), .hard = true});
        }
    }
    return listing;
}

[[nodiscard]] std::expected<MarketReply, std::string> overHttps(const MarketRequest& request, std::stop_token stop,
                                                                std::string_view trustPem) {
    std::string headers;
    if (!request.token.empty()) {
        headers += "Authorization: Bearer " + request.token + "\r\n";
    }
    if (!request.body.empty()) {
        headers += "Content-Type: application/json\r\n";
    }
    auto answer = auth::httpsSendBounded(
        {.method = request.method,
         .url = request.url,
         .body = {reinterpret_cast<const std::uint8_t*>(request.body.data()), request.body.size()},
         .extraHeaders = headers,
         .maxBytes = kMaxPackageBytes},
        {.deadline = std::chrono::steady_clock::now() + kRequestTimeout,
         .stop = std::move(stop),
         .trustPem = trustPem,
         .dnsServers = {}});
    if (!answer.has_value()) {
        return std::unexpected("the marketplace could not be reached: " + answer.error().message);
    }
    return MarketReply{.status = answer->status, .body = std::move(answer->body)};
}

[[nodiscard]] std::string unexpectedAnswer(const MarketReply& reply) {
    return reply.status == 429 ? "the marketplace is getting too many requests from here; try again in a minute"
                               : "the marketplace answered HTTP " + std::to_string(reply.status);
}
} // namespace

struct Marketplace::Present {
    std::string id;
    std::string version;
    std::string path;
    bool folder = false;
};

struct Marketplace::Download {
    Listing listing;
    std::vector<std::uint8_t> bytes;
};

Marketplace::Marketplace(MarketSettings settings) : settings_(std::move(settings)) {
    while (settings_.url.ends_with('/')) {
        settings_.url.pop_back();
    }
}

std::expected<MarketReply, std::string> Marketplace::ask(MarketRequest request, std::stop_token stop) const {
    if (!settings_.url.starts_with("https://")) {
        return std::unexpected("the marketplace address must start with https://");
    }
    request.url = settings_.url + "/api/v1/" + request.url;
    return settings_.transport ? settings_.transport(request, std::move(stop))
                               : overHttps(request, std::move(stop), settings_.trustPem);
}

std::expected<std::vector<Listing>, std::string> Marketplace::search(std::string_view query, std::stop_token stop) {
    const auto reply = ask({.url = "plugins/" + settings_.product + "?q=" + encoded(query)}, std::move(stop));
    if (!reply.has_value()) {
        return std::unexpected(reply.error());
    }
    const auto object = reply->status == 200 ? objectOf(*reply) : std::nullopt;
    const JsonValue* list = object.has_value() ? object->find("plugins") : nullptr;
    const auto* entries = list == nullptr ? nullptr : list->get<std::vector<JsonValue>>();
    if (entries == nullptr) {
        return std::unexpected(unexpectedAnswer(*reply));
    }
    std::vector<Listing> found;
    for (const JsonValue& entry : *entries) {
        const JsonObject* each = entry.get<JsonObject>();
        if (auto listing = each == nullptr ? std::nullopt : listingOf(*each); listing.has_value()) {
            found.push_back(std::move(*listing));
        }
    }
    return found;
}

std::expected<Listing, std::string> Marketplace::listing(std::string_view id, std::string_view version,
                                                         std::stop_token stop) const {
    if (!isPluginId(id)) {
        return std::unexpected("'" + std::string{id} + "' is not a plugin id");
    }
    if (!version.empty() && !isVersion(version)) {
        return std::unexpected("'" + std::string{version} + "' is not a version");
    }
    std::string path = "plugins/" + settings_.product + "/" + std::string{id};
    if (!version.empty()) {
        path += "/versions/" + encoded(version);
    }
    const auto reply = ask({.url = std::move(path)}, std::move(stop));
    if (!reply.has_value()) {
        return std::unexpected(reply.error());
    }
    if (reply->status == 404) {
        return std::unexpected("there is no " + settings_.product + " plugin called '" + std::string{id} + "'" +
                               (version.empty() ? std::string{} : " with version " + std::string{version}));
    }
    const auto object = reply->status == 200 ? objectOf(*reply) : std::nullopt;
    if (!object.has_value()) {
        return std::unexpected(unexpectedAnswer(*reply));
    }
    auto found = listingOf(*object);
    if (!found.has_value() || found->id != id || (!version.empty() && found->version != version)) {
        return std::unexpected("the marketplace gave an answer about '" + std::string{id} + "' that makes no sense");
    }
    if (found->api != plugins::PluginManifest::kApi) {
        return std::unexpected(found->id + " " + found->version + " was written for plugin API " +
                               std::to_string(found->api) + " and this " + settings_.product + " speaks " +
                               std::to_string(plugins::PluginManifest::kApi));
    }
    return std::move(*found);
}

std::expected<std::vector<std::uint8_t>, std::string>
Marketplace::download(const Listing& listing, const std::string& token, std::stop_token stop) const {
    auto reply = ask({.url = "plugins/" + settings_.product + "/" + listing.id + "/versions/" +
                             encoded(listing.version) + "/download",
                      .token = listing.price.empty() ? std::string{} : token},
                     std::move(stop));
    if (!reply.has_value()) {
        return std::unexpected(reply.error());
    }
    if (reply->status == 401) {
        return std::unexpected(listing.id + " costs " + listing.price + ". Buy it at " + listing.url +
                               " and link this " + settings_.product + " to your account with /plugins login");
    }
    if (reply->status == 402) {
        return std::unexpected("the linked account has not bought " + listing.id + " (" + listing.price +
                               "). Buy it at " + listing.url);
    }
    if (reply->status != 200) {
        return std::unexpected(unexpectedAnswer(*reply));
    }
    if (plugins::signature::toHex(common::sha256(std::span<const std::uint8_t>{reply->body})) != listing.sha256) {
        return std::unexpected("the download of " + listing.id + " arrived damaged: its checksum does not match");
    }
    const auto package = plugins::ArchivePackage::open(listing.id, reply->body);
    const auto text = package.has_value() ? (*package)->readText(plugins::packageLayout::kManifest) : std::nullopt;
    const auto manifest = plugins::PluginManifest::parse(text.value_or(""));
    if (!manifest.has_value() || manifest->id != listing.id || manifest->version != listing.version) {
        return std::unexpected("the package of " + listing.id + " is not the plugin it was published as");
    }
    return std::move(reply->body);
}

std::expected<std::vector<Marketplace::Present>, std::string> Marketplace::present() const {
    const auto packages = plugins::discoverPackages(settings_.directory, settings_.extension);
    if (!packages.has_value()) {
        return std::unexpected(packages.error().message);
    }
    std::vector<Present> here;
    for (const auto& package : *packages) {
        const auto text = package->readText(plugins::packageLayout::kManifest);
        const auto manifest = plugins::PluginManifest::parse(text.value_or(""));
        if (manifest.has_value()) {
            here.push_back({.id = manifest->id,
                            .version = manifest->version,
                            .path = package->origin(),
                            .folder = package->editable()});
        }
    }
    return here;
}

std::expected<std::vector<Listing>, std::string>
Marketplace::fetchAll(std::vector<std::pair<std::string, std::string>> wanted, std::stop_token stop) {
    const auto state = MarketState::load(settings_.stateFile);
    if (!state.has_value()) {
        return std::unexpected(state.error());
    }
    const auto here = present();
    if (!here.has_value()) {
        return std::unexpected(here.error());
    }
    std::vector<Download> downloads;
    std::set<std::string, std::less<>> planned;
    for (const auto& [id, version] : wanted) {
        planned.insert(id);
    }
    for (std::size_t next = 0; next < wanted.size(); ++next) {
        const auto [id, version] = wanted[next];
        const auto existing = std::ranges::find(*here, id, &Present::id);
        if (existing != here->end() && (existing->folder || !state->installed.contains(id))) {
            return std::unexpected(existing->path +
                                   " was not installed from the marketplace, so it is left alone. "
                                   "Move it away to install the published " +
                                   id);
        }
        auto found = listing(id, version, stop);
        if (!found.has_value()) {
            return std::unexpected(found.error());
        }
        for (const plugins::PluginDependency& need : found->dependencies) {
            const auto have = std::ranges::find(*here, need.id, &Present::id);
            if (planned.contains(need.id) || (have != here->end() && need.accepts(have->version))) {
                continue;
            }
            if (wanted.size() >= kMaxPlugins) {
                return std::unexpected(id + " needs too many other plugins");
            }
            planned.insert(need.id);
            wanted.emplace_back(need.id, std::string{});
        }
        auto bytes = download(*found, state->token, stop);
        if (!bytes.has_value()) {
            return std::unexpected(bytes.error());
        }
        downloads.push_back({.listing = std::move(*found), .bytes = std::move(*bytes)});
    }
    for (const Download& each : downloads) {
        for (const plugins::PluginDependency& need : each.listing.dependencies) {
            const auto got = std::ranges::find(downloads, need.id, [](const Download& d) { return d.listing.id; });
            if (got != downloads.end() && !need.accepts(got->listing.version)) {
                return std::unexpected(each.listing.id + " needs " + need.id + " " + need.requirement +
                                       " and the published one is " + got->listing.version);
            }
        }
    }
    if (const auto placed = place(downloads, *here); !placed.has_value()) {
        return std::unexpected(placed.error());
    }
    std::vector<Listing> done;
    for (Download& each : downloads) {
        done.push_back(std::move(each.listing));
    }
    return done;
}

std::expected<void, std::string> Marketplace::place(const std::vector<Download>& downloads,
                                                    const std::vector<Present>& here) {
    // Read again: linking an account may have saved a token while the packages were arriving.
    auto state = MarketState::load(settings_.stateFile);
    if (!state.has_value()) {
        return std::unexpected(state.error());
    }
    std::error_code error;
    for (const Download& each : downloads) {
        const fs::path target = fs::path{settings_.directory} / (each.listing.id + settings_.extension);
        const fs::path partial = fs::path{target}.concat(".part");
        if (!io::fileIO::writeBytes(partial.string(), each.bytes)) {
            return std::unexpected("could not write " + partial.string());
        }
        fs::rename(partial, target, error);
        if (error) {
            return std::unexpected("could not write " + target.string() + ": " + error.message());
        }
        const auto old = std::ranges::find(here, each.listing.id, &Present::id);
        if (old != here.end() && fs::path{old->path}.filename() != target.filename()) {
            fs::remove(old->path, error);
        }
        state->installed.insert_or_assign(each.listing.id, each.listing.version);
        if (!state->save(settings_.stateFile)) {
            return std::unexpected("could not write " + settings_.stateFile);
        }
    }
    return {};
}

std::expected<std::vector<Listing>, std::string> Marketplace::install(std::string_view id, std::string_view version,
                                                                      std::stop_token stop) {
    const std::lock_guard lock{mutex_};
    return fetchAll({{std::string{id}, std::string{version}}}, std::move(stop));
}

std::expected<std::vector<Listing>, std::string> Marketplace::update(std::string_view id, std::stop_token stop) {
    const std::lock_guard lock{mutex_};
    const auto state = MarketState::load(settings_.stateFile);
    if (!state.has_value()) {
        return std::unexpected(state.error());
    }
    const auto here = present();
    if (!here.has_value()) {
        return std::unexpected(here.error());
    }
    std::vector<std::pair<std::string, std::string>> older;
    bool known = false;
    for (const Present& plugin : *here) {
        if ((!id.empty() && plugin.id != id) || plugin.folder || !state->installed.contains(plugin.id)) {
            continue;
        }
        known = true;
        const auto newest = listing(plugin.id, {}, stop);
        if (!newest.has_value()) {
            return std::unexpected(newest.error());
        }
        if (plugins::compareVersions(newest->version, plugin.version) > 0) {
            older.emplace_back(plugin.id, newest->version);
        }
    }
    if (!known) {
        return std::unexpected(id.empty() ? std::string{"no plugin here was installed from the marketplace"}
                                          : "'" + std::string{id} + "' was not installed from the marketplace");
    }
    if (older.empty()) {
        return std::vector<Listing>{};
    }
    return fetchAll(std::move(older), std::move(stop));
}

std::expected<LinkRequest, std::string> Marketplace::beginLink(std::stop_token stop) {
    const auto reply = ask({.method = "POST", .url = "device", .body = R"({"product":")" + settings_.product + R"("})"},
                           std::move(stop));
    if (!reply.has_value()) {
        return std::unexpected(reply.error());
    }
    const auto object = reply->status == 201 ? objectOf(*reply) : std::nullopt;
    if (!object.has_value()) {
        return std::unexpected(unexpectedAnswer(*reply));
    }
    LinkRequest link{
        .deviceCode = textOf(*object, "device_code"),
        .userCode = textOf(*object, "user_code"),
        .url = textOf(*object, "url"),
        .interval = std::chrono::seconds{std::clamp<std::int64_t>(numberOf(*object, "interval", 5), 1, 60)},
        .lifetime = std::chrono::seconds{std::clamp<std::int64_t>(numberOf(*object, "expires_in", 900), 60, 3600)}};
    if (!std::ranges::all_of(link.deviceCode, isAlphanumeric) || link.deviceCode.empty() || link.userCode.empty()) {
        return std::unexpected("the marketplace gave a code that makes no sense");
    }
    return link;
}

std::expected<std::string, std::string> Marketplace::awaitLink(const LinkRequest& link, std::stop_token stop) {
    const auto end = std::chrono::steady_clock::now() + link.lifetime;
    std::mutex gate;
    std::condition_variable_any wake;
    while (std::chrono::steady_clock::now() < end) {
        {
            std::unique_lock lock{gate};
            wake.wait_for(lock, stop, link.interval, [] { return false; });
        }
        if (stop.stop_requested()) {
            return std::unexpected("the link was canceled");
        }
        const auto reply = ask(
            {.method = "POST", .url = "device/token", .body = R"({"device_code":")" + link.deviceCode + R"("})"}, stop);
        if (reply.has_value() && reply->status == 410) {
            break;
        }
        const auto object = reply.has_value() && reply->status == 200 ? objectOf(*reply) : std::nullopt;
        if (!object.has_value() || textOf(*object, "status") != "approved") {
            continue;
        }
        const std::string token = textOf(*object, "token");
        const bool usable =
            !token.empty() && std::ranges::all_of(token, [](char c) { return isAlphanumeric(c) || c == '_'; });
        const std::lock_guard lock{mutex_};
        auto state = MarketState::load(settings_.stateFile);
        if (!usable || !state.has_value()) {
            return std::unexpected(usable ? state.error() : "the marketplace gave a token that makes no sense");
        }
        state->token = token;
        if (!state->save(settings_.stateFile)) {
            return std::unexpected("could not write " + settings_.stateFile);
        }
        return textOf(*object, "user");
    }
    return std::unexpected("nobody approved the code in time; /plugins login gives a new one");
}

bool Marketplace::unlink(std::stop_token stop) {
    const std::lock_guard lock{mutex_};
    auto state = MarketState::load(settings_.stateFile);
    if (!state.has_value() || state->token.empty()) {
        return false;
    }
    static_cast<void>(ask({.method = "DELETE", .url = "token", .token = state->token}, std::move(stop)));
    state->token.clear();
    return state->save(settings_.stateFile);
}

} // namespace basalt::wire::market
