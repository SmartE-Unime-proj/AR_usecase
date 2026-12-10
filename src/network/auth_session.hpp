#pragma once

// Keystone login lifecycle for the S4T protocol (docs/api-s4t.md 2, D-107).
// Pure: it decides when a Login request is due and interprets its result;
// the network worker performs the login and keeps the token. The session
// logs in at startup, again shortly before the token expires, and once after
// a Twin API 401. Wrong credentials, or a 401 right after a fresh login,
// reject the session (spec 12.2).

#include "model/types.hpp"
#include "network/api_protocol.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace btxr {

enum class AuthState {
    Missing,        // No token or credentials: no requests are made (spec 12.1).
    Authenticating, // Logging in (S4T only): requests wait, cached data stays.
    Active,         // Token present and not rejected so far.
    Rejected,       // Authentication failed for good: data hidden, no requests (spec 12.2).
};

struct AuthSessionConfig {
    // Renew this long before the token expires (at most half its lifetime).
    Millis relogin_margin{60000};
    // A 401 this soon after a login means the new token is refused as well.
    Millis fresh_window{10000};
    // Waits before repeating a login that failed for another reason than 401.
    std::array<Millis, 4> backoff{Millis{2000}, Millis{5000}, Millis{10000}, Millis{30000}};
};

class AuthSession {
public:
    // Login ids live in their own range, like the health probe's and actions'.
    static constexpr std::uint64_t kFirstRequestId = std::uint64_t{1} << 60;

    AuthSession(AuthSessionConfig config, bool credentials_present);

    AuthState state() const { return state_; }

    // Returns a Login request when one is due. Also notices an expired token.
    std::optional<ApiRequest> due(TimePoint now);

    // Applies the result of this session's pending login. Returns false for
    // any other result, which is left alone.
    bool apply(const ApiResult& result, TimePoint now);

    // A Twin API request was answered with 401. Returns true if this rejected
    // the session; otherwise a new login is due unless one is pending.
    bool unauthenticated(TimePoint now);

private:
    void retry_later(TimePoint now);

    AuthSessionConfig config_;
    AuthState state_;
    std::uint64_t next_id_ = kFirstRequestId;
    std::uint64_t pending_ = 0;
    TimePoint next_login_{};
    std::optional<TimePoint> expires_;
    TimePoint logged_in_at_{};
    std::size_t failures_ = 0;
};

} // namespace btxr
