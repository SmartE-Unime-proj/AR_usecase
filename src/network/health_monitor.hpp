#pragma once

// Periodic `GET /health` probe that tells the HUD whether the device service
// is reachable even when no marker is in view (docs/api.md 10, D-094). Pure:
// it builds probe requests and interprets their results, and the caller owns
// the transport. Authentication stays with DeviceDirectory, which receives a
// probe's 401 like any other.

#include "model/types.hpp"
#include "network/api_protocol.hpp"
#include "network/device_directory.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace btxr {

enum class ServerState {
    Unknown,     // No probe answered yet, or the last success is stale.
    Reachable,   // The last probe succeeded recently.
    Unreachable, // The last probe failed (transport, timeout, or any non-401 error).
    NoToken,     // No token: no probes are sent (spec 12.1).
    Rejected,    // The token was rejected: no probes are sent (spec 12.2).
};

std::string_view to_string(ServerState state);

struct HealthConfig {
    Millis interval{10000};
    // False for S4T, whose /health needs no token: it is probed in every
    // authentication state.
    bool requires_auth = true;
};

class HealthMonitor {
public:
    // Probe ids live in their own range so they never collide with the
    // directory's request ids in the shared worker queue or the logs.
    static constexpr std::uint64_t kFirstRequestId = std::uint64_t{1} << 62;
    // A success older than this many intervals no longer counts, and a probe
    // without a result for as long is abandoned.
    static constexpr int kStaleIntervals = 3;

    explicit HealthMonitor(HealthConfig config) : config_(config) {}

    // Returns a probe when one is due. The first is due immediately.
    std::optional<ApiRequest> due(TimePoint now, AuthState auth);

    // Results of other kinds or of an abandoned probe are ignored.
    void apply(const ApiResult& result, TimePoint now);

    ServerState state(TimePoint now, AuthState auth) const;

private:
    enum class Outcome { None, Success, Failure };

    HealthConfig config_;
    std::uint64_t next_id_ = kFirstRequestId;
    std::uint64_t pending_ = 0;
    TimePoint sent_at_{};
    TimePoint next_probe_{};
    bool started_ = false;
    Outcome last_ = Outcome::None;
    TimePoint last_success_{};
};

} // namespace btxr
