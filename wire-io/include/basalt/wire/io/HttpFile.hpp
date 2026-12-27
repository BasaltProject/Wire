#pragma once

#include <basalt/wire/io/TcpSocket.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

/// Just enough HTTP/1.1 to hand a file to a game client over a blocking socket, one request per connection.
namespace basalt::wire::io::httpFile {

/// Whether these bytes can still turn into `GET ` or `HEAD `; a Minecraft handshake never does.
[[nodiscard]] bool mayBeRequest(std::span<const std::uint8_t> prefix) noexcept;

struct Request {
    bool headersOnly = false;
    std::string path;
};

/// Empty for anything malformed, too long, or not finished by the deadline.
[[nodiscard]] std::optional<Request> readRequest(TcpConnection& connection, std::chrono::milliseconds limit);

void sendStatus(TcpConnection& connection, int status);

/// False when the file could not be read whole or the peer stopped taking it before the deadline.
bool sendFile(TcpConnection& connection, const std::filesystem::path& file, std::string_view contentType,
              bool headersOnly, std::chrono::milliseconds limit);

} // namespace basalt::wire::io::httpFile
