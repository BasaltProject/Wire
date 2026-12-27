#pragma once

#include <cstdint>
#include <string>

#if !defined(_WIN32)
#include <sys/socket.h>
#if !defined(MSG_NOSIGNAL)
#define MSG_NOSIGNAL 0
#endif
#endif

namespace basalt::wire::holder::channel {

// Holder to host: one byte with the client's link attached. Host to holder: one of these bytes.
inline constexpr std::uint8_t kClient = 'c';
inline constexpr std::uint8_t kHolding = 'h';
inline constexpr std::uint8_t kReady = 'r';
inline constexpr std::uint8_t kRestarting = 's';

inline constexpr const char* kEnvironment = "BASALT_HOLDER_FD";

} // namespace basalt::wire::holder::channel
