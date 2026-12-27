#pragma once

#include <basalt/wire/bedrock/BedrockResourcePacks.hpp>
#include <basalt/wire/common/Uuid.hpp>
#include <basalt/wire/common/logging/Logger.hpp>
#include <basalt/wire/packhost/PackSettings.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace basalt::wire::packhost {

inline constexpr std::string_view kDownloadPrefix = "/basalt-pack/";

/// One pack as a Java client is to be offered it.
struct JavaPack {
    std::string name;
    common::Uuid id;
    std::string hash;
    /// Set for a pack hosted elsewhere; otherwise the client downloads `kDownloadPrefix` + `file` from this server.
    std::string url;
    std::string file;
};

/// The packs in the operator's folder, converted on demand to what each client can load.
class PackCatalogue {
public:
    PackCatalogue(PackSettings settings, std::filesystem::path cache, common::Logger logger);
    PackCatalogue(const PackCatalogue&) = delete;
    PackCatalogue& operator=(const PackCatalogue&) = delete;
    ~PackCatalogue();

    [[nodiscard]] const PackSettings& settings() const noexcept { return settings_; }

    /// Reads the folder again; clients already connected keep what they were sent.
    void reload();

    /// Whether any local pack exists, so that download requests are worth recognising.
    [[nodiscard]] bool servesFiles() const;

    /// The listed packs in the order to push them, lowest priority first; one at most before 1.20.3.
    [[nodiscard]] std::vector<JavaPack> javaPacks(std::int32_t protocol);

    /// Any pack of the folder by file name, listed or not.
    [[nodiscard]] std::optional<JavaPack> javaPack(std::int32_t protocol, std::string_view name);

    [[nodiscard]] std::shared_ptr<const bedrock::BedrockResourcePackOffer> bedrockOffer();

    [[nodiscard]] std::vector<std::string> names() const;

    /// The file behind a request path, only for one this catalogue has handed out.
    [[nodiscard]] std::optional<std::filesystem::path> fileFor(std::string_view path) const;

private:
    struct Loaded;

    [[nodiscard]] std::shared_ptr<Loaded> loaded() const;

    /// Converts and writes out the pack made of these sources, merged when there is more than one.
    [[nodiscard]] std::optional<JavaPack> build(Loaded& state, std::int32_t protocol,
                                                const std::vector<std::size_t>& sources);

    PackSettings settings_;
    std::filesystem::path cache_;
    common::Logger logger_;

    mutable std::mutex lock_;
    std::shared_ptr<Loaded> loaded_;

    // Apart from `lock_` so that a download never waits behind a conversion, and kept across reloads.
    mutable std::mutex servedLock_;
    std::map<std::string, std::filesystem::path, std::less<>> served_;
};

/// The id a pack of the folder is offered under, the same for every version of it.
[[nodiscard]] common::Uuid packId(std::string_view name);

/// The part of a handshake's server address that names a host, or empty when it cannot go in a URL.
[[nodiscard]] std::string downloadHost(std::string_view handshakeAddress);

} // namespace basalt::wire::packhost
