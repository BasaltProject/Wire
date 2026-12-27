#include <basalt/wire/io/FileIO.hpp>
#include <basalt/wire/multiversion/ProtocolVersions.hpp>
#include <basalt/wire/packhost/PackCatalogue.hpp>
#include <basalt/wire/packs/Pack.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <mbedtls/sha1.h>
#include <system_error>

namespace basalt::wire::packhost {
namespace {

namespace pack = basalt::wire::packs;
namespace fs = std::filesystem;

// parity: `DownloadedPackSource.MAX_PACK_SIZE_BYTES`, and the smaller ceiling of clients before 1.18.
constexpr std::uintmax_t kClientLimit = 262'144'000;
constexpr std::uintmax_t kOldClientLimit = 104'857'600;

std::string sha1Hex(std::span<const std::uint8_t> bytes) {
    std::array<std::uint8_t, 20> digest{};
    static_cast<void>(mbedtls_sha1(bytes.data(), bytes.size(), digest.data()));
    constexpr std::string_view kHex = "0123456789abcdef";
    std::string text;
    for (const std::uint8_t byte : digest) {
        text += kHex[byte >> 4U];
        text += kHex[byte & 0x0FU];
    }
    return text;
}

bool isUrl(std::string_view entry) { return entry.starts_with("http://") || entry.starts_with("https://"); }

bool isPackFile(const fs::path& path) {
    std::string extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(),
                           [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return extension == ".zip" || extension == ".mcpack" || extension == ".mcaddon";
}

std::optional<std::vector<std::uint8_t>> readFolder(const fs::path& folder) {
    pack::PackArchive archive;
    std::error_code error;
    std::uintmax_t total = 0;
    for (auto entry = fs::recursive_directory_iterator{folder, error};
         !error && entry != fs::recursive_directory_iterator{}; entry.increment(error)) {
        if (!entry->is_regular_file(error)) {
            continue;
        }
        total += entry->file_size(error);
        if (error || total > kClientLimit * 2) {
            return std::nullopt;
        }
        auto bytes = io::fileIO::readBytes(entry->path().string());
        if (!bytes.has_value()) {
            return std::nullopt;
        }
        archive.files.emplace(entry->path().lexically_relative(folder).generic_string(), std::move(*bytes));
    }
    if (error) {
        return std::nullopt;
    }
    return pack::writeArchive(archive);
}

struct Source {
    std::string name;
    /// The bytes as they sit on disk, or a folder zipped.
    std::vector<std::uint8_t> bytes;
    pack::PackArchive archive;
    pack::PackInfo info;
    std::string hash;
};

struct Listed {
    std::optional<std::size_t> source;
    std::string url;
    std::string urlHash;
};

void report(const common::Logger& logger, const std::string& name, const std::string& target,
            const std::vector<std::string>& notes) {
    if (notes.empty()) {
        return;
    }
    logger.warn([&] {
        return name + " was converted for " + target + " with " + std::to_string(notes.size()) +
               " part(s) left out or approximated; the first: " + notes.front();
    });
    for (const std::string& note : notes) {
        logger.debug([&] { return name + " (" + target + "): " + note; });
    }
}

} // namespace

struct PackCatalogue::Loaded {
    std::vector<std::unique_ptr<Source>> sources;
    std::vector<Listed> listed;
    std::map<std::string, JavaPack, std::less<>> variants;
    std::shared_ptr<const bedrock::BedrockResourcePackOffer> bedrock;

    [[nodiscard]] std::optional<std::size_t> indexOf(std::string_view name) const {
        const auto found = std::ranges::find_if(sources, [name](const auto& one) { return one->name == name; });
        return found == sources.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - sources.begin())};
    }
};

PackCatalogue::PackCatalogue(PackSettings settings, fs::path cache, common::Logger logger)
    : settings_(std::move(settings)), cache_(std::move(cache)), logger_(std::move(logger)) {
    std::error_code error;
    fs::create_directories(settings_.folder, error);
    if (error) {
        logger_.warn([this, &error] { return "Could not create " + settings_.folder + ": " + error.message(); });
    }
    // Whatever an earlier run converted is rebuilt from the folder as it is now.
    fs::remove_all(cache_, error);
    reload();
}

PackCatalogue::~PackCatalogue() = default;

std::shared_ptr<PackCatalogue::Loaded> PackCatalogue::loaded() const {
    const std::lock_guard<std::mutex> guard{lock_};
    return loaded_;
}

void PackCatalogue::reload() {
    auto next = std::make_shared<Loaded>();
    std::vector<fs::path> found;
    std::error_code error;
    for (auto entry = fs::directory_iterator{settings_.folder, error}; !error && entry != fs::directory_iterator{};
         entry.increment(error)) {
        const std::string name = entry->path().filename().string();
        if (!name.starts_with('.') && (entry->is_directory(error) || isPackFile(entry->path()))) {
            found.push_back(entry->path());
        }
    }
    std::ranges::sort(found);

    for (const fs::path& path : found) {
        auto source = std::make_unique<Source>();
        source->name = path.filename().string();
        std::optional<std::vector<std::uint8_t>> bytes;
        if (fs::is_directory(path, error)) {
            bytes = readFolder(path);
        } else if (fs::file_size(path, error) <= kClientLimit * 2 && !error) {
            bytes = io::fileIO::readBytes(path.string());
        }
        if (!bytes.has_value()) {
            logger_.warn([&source] { return "Skipped resource pack " + source->name + ": unreadable or too large."; });
            continue;
        }
        std::expected<pack::PackArchive, std::string> archive = pack::readArchive(*bytes);
        if (!archive.has_value()) {
            logger_.warn([&] { return "Skipped resource pack " + source->name + ": " + archive.error(); });
            continue;
        }
        const std::optional<pack::PackInfo> info = pack::inspect(*archive);
        if (!info.has_value()) {
            logger_.warn(
                [&source] { return "Skipped resource pack " + source->name + ": no pack.mcmeta or manifest.json."; });
            continue;
        }
        source->hash = sha1Hex(*bytes);
        source->bytes = std::move(*bytes);
        source->archive = std::move(*archive);
        source->info = *info;
        next->sources.push_back(std::move(source));
    }

    const auto add = [&next](const std::size_t index) {
        if (!std::ranges::any_of(next->listed, [index](const Listed& one) { return one.source == index; })) {
            next->listed.push_back(Listed{.source = index, .url = {}, .urlHash = {}});
        }
    };
    for (const std::string& entry : settings_.packs) {
        if (entry == "*") {
            for (std::size_t index = 0; index < next->sources.size(); ++index) {
                if (std::ranges::find(settings_.packs, next->sources[index]->name) == settings_.packs.end()) {
                    add(index);
                }
            }
        } else if (isUrl(entry)) {
            const std::size_t mark = entry.find("#sha1=");
            next->listed.push_back(Listed{.source = std::nullopt,
                                          .url = entry.substr(0, mark),
                                          .urlHash = mark == std::string::npos ? "" : entry.substr(mark + 6)});
        } else if (const std::optional<std::size_t> index = next->indexOf(entry)) {
            add(*index);
        } else {
            logger_.warn([this, &entry] {
                return "resource-packs.packs names " + entry + ", which is not in " + settings_.folder + ".";
            });
        }
    }

    if (!next->listed.empty()) {
        logger_.info([&next] {
            std::string line = "Offering " + std::to_string(next->listed.size()) + " resource pack(s):";
            for (const Listed& one : next->listed) {
                line += " " + (one.source.has_value() ? next->sources[*one.source]->name : one.url);
            }
            return line;
        });
    }
    const std::lock_guard<std::mutex> guard{lock_};
    loaded_ = std::move(next);
}

bool PackCatalogue::servesFiles() const { return !loaded()->sources.empty(); }

std::vector<std::string> PackCatalogue::names() const {
    std::vector<std::string> names;
    for (const auto& source : loaded()->sources) {
        names.push_back(source->name);
    }
    return names;
}

std::optional<fs::path> PackCatalogue::fileFor(const std::string_view path) const {
    const std::lock_guard<std::mutex> guard{servedLock_};
    const auto found = served_.find(path);
    return found == served_.end() ? std::nullopt : std::optional{found->second};
}

std::optional<JavaPack> PackCatalogue::build(Loaded& state, const std::int32_t protocol,
                                             const std::vector<std::size_t>& sources) {
    const std::int32_t format = pack::javaPackFormat(protocol);
    const bool oldClient = protocol < multiversion::protocolVersions::kV1_18;
    std::string name;
    for (const std::size_t index : sources) {
        name += (name.empty() ? "" : "+") + state.sources[index]->name;
    }
    const std::string key = name + "@" + std::to_string(format);
    const std::lock_guard<std::mutex> guard{lock_};
    if (const auto found = state.variants.find(key); found != state.variants.end()) {
        return found->second;
    }

    std::vector<std::uint8_t> converted;
    std::span<const std::uint8_t> bytes;
    const Source& first = *state.sources[sources.front()];
    const auto loadsAsItIs = [format](const Source& source) {
        return source.info.edition == pack::Edition::Java && pack::supportsJavaFormat(source.archive, format);
    };
    if (sources.size() == 1 && (loadsAsItIs(first) || !settings_.convert)) {
        if (first.info.edition != pack::Edition::Java) {
            return std::nullopt;
        }
        bytes = first.bytes;
    } else {
        std::vector<pack::PackArchive> parts;
        for (const std::size_t index : sources) {
            const Source& source = *state.sources[index];
            if (loadsAsItIs(source)) {
                parts.push_back(source.archive);
            } else if (settings_.convert) {
                pack::Conversion conversion = pack::toJava(source.archive, format);
                report(logger_, source.name, "pack format " + std::to_string(format), conversion.notes);
                parts.push_back(std::move(conversion.pack));
            } else if (source.info.edition == pack::Edition::Java) {
                parts.push_back(source.archive);
            }
        }
        if (parts.empty()) {
            return std::nullopt;
        }
        if (parts.size() == 1) {
            converted = pack::writeArchive(parts.front());
        } else {
            pack::Conversion merged = pack::mergeJava(parts);
            report(logger_, name, "a single pack", merged.notes);
            converted = pack::writeArchive(merged.pack);
        }
        bytes = converted;
    }

    const std::uintmax_t limit = oldClient ? kOldClientLimit : kClientLimit;
    if (bytes.size() > limit) {
        logger_.warn([&] {
            return name + " is " + std::to_string(bytes.size() / 1'048'576) + " MiB, more than clients on protocol " +
                   std::to_string(protocol) + " accept; it was not offered to them.";
        });
        return std::nullopt;
    }
    const std::string hash = sha1Hex(bytes);
    const fs::path file = cache_ / (hash + ".zip");
    std::error_code error;
    fs::create_directories(cache_, error);
    if (!fs::exists(file, error) && !io::fileIO::writeBytes(file.string(), bytes)) {
        logger_.warn([&file] { return "Could not write " + file.string(); });
        return std::nullopt;
    }
    JavaPack built{.name = name, .id = packId(name), .hash = hash, .url = {}, .file = hash + ".zip"};
    {
        const std::lock_guard<std::mutex> served{servedLock_};
        served_.insert_or_assign(std::string{kDownloadPrefix} + built.file, file);
    }
    state.variants.emplace(key, built);
    return built;
}

std::optional<JavaPack> PackCatalogue::javaPack(const std::int32_t protocol, const std::string_view name) {
    const std::shared_ptr<Loaded> state = loaded();
    const std::optional<std::size_t> index = state->indexOf(name);
    return index.has_value() ? build(*state, protocol, {*index}) : std::nullopt;
}

std::vector<JavaPack> PackCatalogue::javaPacks(const std::int32_t protocol) {
    const std::shared_ptr<Loaded> state = loaded();
    const bool single = protocol < multiversion::protocolVersions::kV1_20_3;
    std::vector<std::size_t> local;
    for (const Listed& one : state->listed) {
        if (one.source.has_value()) {
            local.push_back(*one.source);
        }
    }
    std::vector<JavaPack> offered;
    // A client that holds one pack gets the folder merged, unless an address outranks it.
    if (single && !local.empty() && state->listed.front().source.has_value()) {
        if (const std::optional<JavaPack> merged = build(*state, protocol, local)) {
            offered.push_back(*merged);
        }
        return offered;
    }
    for (auto one = state->listed.rbegin(); one != state->listed.rend(); ++one) {
        if (one->source.has_value()) {
            if (const std::optional<JavaPack> built = build(*state, protocol, {*one->source})) {
                offered.push_back(*built);
            }
        } else {
            offered.push_back(JavaPack{.name = one->url,
                                       .id = common::Uuid::nameBased(one->url),
                                       .hash = one->urlHash,
                                       .url = one->url,
                                       .file = {}});
        }
    }
    if (single && offered.size() > 1) {
        offered.erase(offered.begin(), offered.end() - 1);
    }
    return offered;
}

std::shared_ptr<const bedrock::BedrockResourcePackOffer> PackCatalogue::bedrockOffer() {
    const std::shared_ptr<Loaded> state = loaded();
    const std::lock_guard<std::mutex> guard{lock_};
    if (state->bedrock) {
        return state->bedrock;
    }
    auto offer = std::make_shared<bedrock::BedrockResourcePackOffer>();
    offer->required = settings_.required;
    for (const Listed& one : state->listed) {
        if (!one.source.has_value()) {
            continue;
        }
        const Source& source = *state->sources[*one.source];
        std::optional<common::Uuid> id;
        std::array<std::int32_t, 3> version{};
        std::vector<std::uint8_t> bytes;
        if (source.info.edition == pack::Edition::Bedrock) {
            id = common::Uuid::parse(source.info.uuid);
            version = source.info.version;
            bytes = pack::writeArchive(source.archive);
        } else if (settings_.convert) {
            id = common::Uuid::nameBased("basalt:bedrock_pack:" + source.name);
            // A new version whenever the source changes, which is what makes a client download it again.
            const auto part = [&source](std::size_t at) { return std::stoi(source.hash.substr(at, 4), nullptr, 16); };
            version = {1, part(0), part(4)};
            const pack::BedrockTarget target{
                .name = source.name,
                .uuid = id->toString(),
                .moduleUuid = common::Uuid::nameBased("basalt:bedrock_module:" + source.name).toString(),
                .version = version};
            pack::Conversion conversion = pack::toBedrock(source.archive, target);
            report(logger_, source.name, "Bedrock", conversion.notes);
            bytes = pack::writeArchive(conversion.pack);
        }
        if (!id.has_value() || bytes.empty() || bytes.size() > kClientLimit) {
            logger_.warn([&source] { return source.name + " is not offered to Bedrock players."; });
            continue;
        }
        const std::string text =
            std::to_string(version[0]) + "." + std::to_string(version[1]) + "." + std::to_string(version[2]);
        offer->packs.push_back(bedrock::BedrockResourcePack::of(*id, text, std::move(bytes)));
    }
    state->bedrock = std::move(offer);
    return state->bedrock;
}

common::Uuid packId(const std::string_view name) {
    return common::Uuid::nameBased("basalt:resource_pack:" + std::string{name});
}

std::string downloadHost(const std::string_view handshakeAddress) {
    // Forge and forwarding proxies append their own fields after a NUL.
    std::string_view host = handshakeAddress.substr(0, handshakeAddress.find('\0'));
    if (host.ends_with('.')) {
        host.remove_suffix(1);
    }
    const bool usable = !host.empty() && host.size() <= 253 && std::ranges::all_of(host, [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '-' || c == '_' || c == ':';
    });
    if (!usable) {
        return {};
    }
    return host.find(':') == std::string_view::npos ? std::string{host} : "[" + std::string{host} + "]";
}

} // namespace basalt::wire::packhost
