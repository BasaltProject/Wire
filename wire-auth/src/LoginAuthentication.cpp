#include <basalt/wire/auth/LoginAuthentication.hpp>
#include <basalt/wire/auth/MojangSessionService.hpp>
#include <basalt/wire/auth/SessionKeyPair.hpp>

#include <algorithm>
#include <utility>

namespace basalt::wire::auth {
namespace {
using Error = LoginAuthenticationError;
using Failure = LoginAuthenticationFailure;

std::optional<Error> interrupted(std::chrono::steady_clock::time_point deadline, std::stop_token stop) {
    if (stop.stop_requested())
        return Error::Canceled;
    if (std::chrono::steady_clock::now() >= deadline)
        return Error::TimedOut;
    return std::nullopt;
}

bool validAddress(std::string_view address) {
    return address.size() <= 64 && std::ranges::none_of(address, [](char c) {
               const auto byte = static_cast<unsigned char>(c);
               return byte <= 32 || byte == 127;
           });
}

bool sameName(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i]))
            return false;
    }
    return true;
}
} // namespace

bool validLoginName(std::string_view name) noexcept {
    return !name.empty() && name.size() <= 16 && std::ranges::all_of(name, [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte > 32 && byte < 127;
    });
}

std::expected<AuthenticatedLogin, Failure> authenticateLogin(const SessionKeyPair& key,
                                                             const OnlineLoginRequest& request, std::stop_token stop,
                                                             const AuthenticationFetch& fetch) {
    if (auto failed = interrupted(request.deadline, stop))
        return std::unexpected(Failure{*failed, {}});
    if (!validLoginName(request.name) || !validAddress(request.address) || request.encryptedSecret.size() != 128 ||
        request.encryptedChallenge.size() != 128)
        return std::unexpected(Failure{Error::InvalidRequest, {}});
    const auto challenge = key.decrypt(request.encryptedChallenge);
    if (!challenge || challenge->size() != request.challenge.size())
        return std::unexpected(Failure{Error::InvalidChallenge, {}});
    std::uint8_t mismatch = 0;
    for (std::size_t i = 0; i < request.challenge.size(); ++i)
        mismatch |= static_cast<std::uint8_t>((*challenge)[i] ^ request.challenge[i]);
    if (mismatch != 0)
        return std::unexpected(Failure{Error::InvalidChallenge, {}});
    if (auto failed = interrupted(request.deadline, stop))
        return std::unexpected(Failure{*failed, {}});
    const auto decrypted = key.decrypt(request.encryptedSecret);
    if (!decrypted || decrypted->size() != 16)
        return std::unexpected(Failure{Error::InvalidKey, {}});
    LoginSecret secret{};
    std::ranges::copy(*decrypted, secret.begin());
    if (auto failed = interrupted(request.deadline, stop))
        return std::unexpected(Failure{*failed, secret});
    auto profile = authenticateSession(request.name, request.address, sessionHash("", secret, key.publicKeyDer()),
                                       request.deadline, stop, fetch);
    if (!profile)
        return std::unexpected(Failure{profile.error(), secret});
    return AuthenticatedLogin{secret, std::move(*profile)};
}

std::expected<SessionProfile, Error> authenticateSession(std::string_view name, std::string_view address,
                                                         std::string_view hash,
                                                         std::chrono::steady_clock::time_point deadline,
                                                         std::stop_token stop, const AuthenticationFetch& fetch) {
    if (auto failed = interrupted(deadline, stop))
        return std::unexpected(*failed);
    if (!validLoginName(name) || !validAddress(address))
        return std::unexpected(Error::InvalidRequest);
    std::optional<Error> transportError;
    MojangSessionService service{[&](std::string_view url) {
        auto response = fetch ? fetch(url, deadline, stop)
                              : httpsGetBounded(url, kMaxSessionProfileBytes, {.deadline = deadline, .stop = stop});
        if (!response) {
            switch (response.error().kind) {
            case HttpsError::Kind::Canceled:
                transportError = Error::Canceled;
                break;
            case HttpsError::Kind::TimedOut:
                transportError = Error::TimedOut;
                break;
            default:
                transportError = Error::Unavailable;
                break;
            }
        } else if (response->status == 429 || response->status >= 500) {
            transportError = Error::Unavailable;
        }
        return response;
    }};
    std::optional<SessionProfile> profile;
    try {
        profile = service.hasJoined(std::string{name}, std::string{hash}, std::string{address});
    } catch (...) {
        return std::unexpected(Error::Unavailable);
    }
    if (auto failed = interrupted(deadline, stop))
        return std::unexpected(*failed);
    if (!profile)
        return std::unexpected(transportError.value_or(Error::Rejected));
    if (profile->id.isNil() || !validLoginName(profile->name) || !sameName(name, profile->name))
        return std::unexpected(Error::Rejected);
    if (profile->properties.size() > 64)
        return std::unexpected(Error::Rejected);
    std::size_t bytes = profile->name.size();
    for (const auto& property : profile->properties) {
        const auto signature = property.signature ? property.signature->size() : 0;
        if (property.name.size() > 256 || property.value.size() > 32768 || signature > 8192)
            return std::unexpected(Error::Rejected);
        bytes += property.name.size() + property.value.size() + signature;
        if (bytes > kMaxSessionProfileBytes)
            return std::unexpected(Error::Rejected);
    }
    return std::move(*profile);
}

} // namespace basalt::wire::auth
