#include <basalt/wire/io/HttpFile.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <system_error>
#include <vector>

namespace basalt::wire::io::httpFile {
namespace {

constexpr std::size_t kMaxRequestSize = 8 * 1024;

constexpr std::size_t kChunkSize = 64 * 1024;

using Clock = std::chrono::steady_clock;

std::string_view reasonOf(const int status) {
    switch (status) {
    case 200:
        return "OK";
    case 404:
        return "Not Found";
    case 503:
        return "Service Unavailable";
    default:
        return "Bad Request";
    }
}

bool writeText(TcpConnection& connection, const std::string_view text) {
    return connection
        .write(std::span{static_cast<const std::uint8_t*>(static_cast<const void*>(text.data())), text.size()})
        .has_value();
}

// `write` reports a peer that left as success, which a long transfer must not mistake for progress.
bool writeAll(TcpConnection& connection, std::span<const std::uint8_t> bytes, const Clock::time_point deadline) {
    while (!bytes.empty()) {
        const auto sent = connection.writeSome(bytes);
        if (!sent || Clock::now() > deadline) {
            return false;
        }
        bytes = bytes.subspan(*sent);
    }
    return true;
}

} // namespace

bool mayBeRequest(const std::span<const std::uint8_t> prefix) noexcept {
    const auto startsAs = [prefix](const std::string_view method) {
        const std::size_t length = std::min(prefix.size(), method.size());
        return length > 0 &&
               std::equal(prefix.begin(), prefix.begin() + static_cast<std::ptrdiff_t>(length), method.begin(),
                          [](std::uint8_t got, char want) { return got == static_cast<std::uint8_t>(want); });
    };
    return startsAs("GET ") || startsAs("HEAD ");
}

std::optional<Request> readRequest(TcpConnection& connection, const std::chrono::milliseconds limit) {
    const Clock::time_point deadline = Clock::now() + limit;
    std::string head;
    std::array<std::uint8_t, 1024> chunk{};
    while (head.find("\r\n\r\n") == std::string::npos) {
        const auto got = connection.read(chunk);
        if (!got || *got == 0 || head.size() + *got > kMaxRequestSize || Clock::now() > deadline) {
            return std::nullopt;
        }
        head.append(chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(*got));
    }
    const std::string_view line = std::string_view{head}.substr(0, head.find("\r\n"));
    const std::size_t method = line.find(' ');
    const std::size_t target = method == std::string_view::npos ? method : line.find(' ', method + 1);
    if (target == std::string_view::npos || !line.substr(target + 1).starts_with("HTTP/")) {
        return std::nullopt;
    }
    Request request;
    request.headersOnly = line.substr(0, method) == "HEAD";
    if (!request.headersOnly && line.substr(0, method) != "GET") {
        return std::nullopt;
    }
    request.path = std::string{line.substr(method + 1, target - method - 1)};
    return request;
}

void sendStatus(TcpConnection& connection, const int status) {
    writeText(connection, "HTTP/1.1 " + std::to_string(status) + " " + std::string{reasonOf(status)} +
                              "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}

bool sendFile(TcpConnection& connection, const std::filesystem::path& file, const std::string_view contentType,
              const bool headersOnly, const std::chrono::milliseconds limit) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    std::ifstream stream{file, std::ios::binary};
    if (error || !stream) {
        sendStatus(connection, 404);
        return false;
    }
    if (!writeText(connection, "HTTP/1.1 200 OK\r\nContent-Type: " + std::string{contentType} +
                                   "\r\nContent-Length: " + std::to_string(size) + "\r\nConnection: close\r\n\r\n")) {
        return false;
    }
    if (headersOnly) {
        return true;
    }
    const Clock::time_point deadline = Clock::now() + limit;
    std::vector<char> chunk(kChunkSize);
    std::uintmax_t left = size;
    while (left > 0) {
        stream.read(chunk.data(), static_cast<std::streamsize>(std::min<std::uintmax_t>(left, chunk.size())));
        const std::streamsize got = stream.gcount();
        if (got <= 0 || !writeAll(connection,
                                  std::span{static_cast<const std::uint8_t*>(static_cast<const void*>(chunk.data())),
                                            static_cast<std::size_t>(got)},
                                  deadline)) {
            return false;
        }
        left -= static_cast<std::uintmax_t>(got);
    }
    return true;
}

} // namespace basalt::wire::io::httpFile
