#pragma once

#include <expected>
#include <functional>
#include <map>
#include <string>

namespace basalt::wire::market {

/// What the marketplace leaves between runs: the account token and which plugins came from it.
struct MarketState {
    std::string token;
    std::map<std::string, std::string, std::less<>> installed;

    [[nodiscard]] static std::expected<MarketState, std::string> load(const std::string& path);

    /// Readable by the owner alone, since the token downloads what the account bought.
    [[nodiscard]] bool save(const std::string& path) const;
};

} // namespace basalt::wire::market
