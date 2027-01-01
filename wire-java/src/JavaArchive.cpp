#include "JavaSource.hpp"

#include <basalt/wire/common/hash/Sha256.hpp>
#include <basalt/wire/io/Compression.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <monocypher.h>

#ifdef __ANDROID__
#include <lzma.h>
#endif

namespace basalt::wire::java {
namespace {
constexpr std::string_view kBlake2Mark = "2$";
constexpr std::string_view kDebianMagic = "!<arch>\n";
constexpr std::size_t kMemberHeader = 60;

[[nodiscard]] std::string hex(std::span<const std::uint8_t> bytes) {
    std::string out;
    for (const std::uint8_t byte : bytes) {
        out += std::format("{:02x}", byte);
    }
    return out;
}

// The alphabet and the lowest-bits-first order of FreeBSD's pkg
[[nodiscard]] std::string base32(std::span<const std::uint8_t> bytes) {
    constexpr std::string_view kAlphabet = "ybndrfg8ejkmcpqxot1uwisza345h769";
    std::string out;
    unsigned pending = 0;
    int bits = 0;
    for (const std::uint8_t byte : bytes) {
        pending |= static_cast<unsigned>(byte) << bits;
        for (bits += 8; bits >= 5; bits -= 5) {
            out += kAlphabet[pending & 31U];
            pending >>= 5;
        }
    }
    if (bits > 0) {
        out += kAlphabet[pending & 31U];
    }
    return out;
}

[[nodiscard]] bool startsWith(std::span<const std::uint8_t> bytes, std::initializer_list<std::uint8_t> magic) {
    return bytes.size() >= magic.size() && std::ranges::equal(bytes.first(magic.size()), magic);
}

#ifdef __ANDROID__
[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> unxz(std::span<const std::uint8_t> source) {
    lzma_stream stream = LZMA_STREAM_INIT;
    if (lzma_stream_decoder(&stream, UINT64_MAX, 0) != LZMA_OK) {
        return std::unexpected(std::string{"no memory to unpack it"});
    }
    std::vector<std::uint8_t> out(std::max<std::size_t>(source.size() * 3, 64UL * 1024UL));
    stream.next_in = source.data();
    stream.avail_in = source.size();
    lzma_ret status = LZMA_OK;
    while (status == LZMA_OK && stream.total_out < io::kMaxDecompressedSize) {
        if (stream.total_out == out.size()) {
            out.resize(out.size() * 2);
        }
        stream.next_out = out.data() + stream.total_out;
        stream.avail_out = out.size() - static_cast<std::size_t>(stream.total_out);
        status = lzma_code(&stream, LZMA_FINISH);
    }
    out.resize(static_cast<std::size_t>(stream.total_out));
    lzma_end(&stream);
    if (status != LZMA_STREAM_END) {
        return std::unexpected(std::string{"the archive is damaged"});
    }
    return out;
}
#endif

[[nodiscard]] std::span<const std::uint8_t> debianData(std::span<const std::uint8_t> package) {
    package = package.subspan(kDebianMagic.size());
    while (package.size() >= kMemberHeader) {
        const std::string_view header{reinterpret_cast<const char*>(package.data()), kMemberHeader};
        std::size_t size = 0;
        std::from_chars(header.data() + 48, header.data() + 58, size);
        package = package.subspan(kMemberHeader);
        if (size > package.size()) {
            break;
        }
        if (header.starts_with("data.tar")) {
            return package.first(size);
        }
        package = package.subspan(std::min(size + size % 2, package.size()));
    }
    return {};
}
} // namespace

bool matchesChecksum(std::span<const std::uint8_t> bytes, std::string_view checksum) {
    if (!checksum.starts_with(kBlake2Mark)) {
        return hex(common::sha256(bytes)) == checksum;
    }
    std::array<std::uint8_t, 64> hash{};
    crypto_blake2b(hash.data(), hash.size(), bytes.data(), bytes.size());
    return base32(hash) == checksum.substr(kBlake2Mark.size());
}

std::expected<std::vector<std::uint8_t>, std::string> tarOf(std::span<const std::uint8_t> archive) {
    if (archive.size() > kDebianMagic.size() &&
        std::ranges::equal(archive.first(kDebianMagic.size()), kDebianMagic, {},
                           [](std::uint8_t byte) { return static_cast<char>(byte); })) {
        archive = debianData(archive);
    }
    if (startsWith(archive, {0xFD, '7', 'z', 'X', 'Z', 0})) {
#ifdef __ANDROID__
        return unxz(archive);
#else
        return std::unexpected(std::string{"xz archives are only read on Android"});
#endif
    }
    auto tar =
        startsWith(archive, {0x28, 0xB5, 0x2F, 0xFD}) ? io::zstd::decompress(archive) : io::gzip::decompress(archive);
    if (!tar.has_value()) {
        return std::unexpected(std::string{"the archive is damaged"});
    }
    return std::move(*tar);
}
} // namespace basalt::wire::java
