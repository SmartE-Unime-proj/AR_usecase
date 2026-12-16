#pragma once

// In-memory marker-binding and device caches with the request policy of
// docs/api.md 7 (spec 11.3-11.4, 12.1-12.2). Pure: it never performs I/O.
// It queues ApiRequests for the network worker and applies ApiResults.

#include "model/device.hpp"
#include "model/marker_id.hpp"
#include "model/types.hpp"
#include "network/api_protocol.hpp"
#include "network/auth_session.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace btxr {

// Marker states visible on the HUD (spec 5.8); `lost` comes from selection.
enum class DeviceViewState { Loading, Live, Unavailable };

struct DeviceView {
    DeviceViewState state = DeviceViewState::Loading;
    // Live only. Valid until the directory is next modified.
    const Device* device = nullptr;
    std::string device_id; // Empty until the binding is resolved.
    std::string reason;    // Unavailable only: short text for the HUD.
    bool refreshing = false;
};

struct DirectoryConfig {
    Millis retry_after{10000};    // Minimum wait before retrying a transient failure.
    std::size_t max_entries = 64; // Per cache (bindings and devices).
    // S4T (D-107): a 401 starts a new login instead of rejecting the session.
    // The AuthSession owns the decision and reports it through set_auth().
    bool reauthenticate = false;
    // S4T (D-113): markers bound to a twin without a request.
    std::unordered_map<MarkerId, std::string, MarkerIdHash> static_bindings;
    // Whether other markers are resolved with a request. Without it they are
    // "Marker not registered".
    bool lookup_unmapped = true;
    // S4T (D-114): how often poll() fetches a converging twin; 0 disables it.
    Millis poll_interval{0};
};

struct DirectoryUpdate {
    bool stale = false;          // The result did not match a pending request.
    bool auth_rejected = false;  // This result switched the state to Rejected.
    bool auth_lost = false;      // Re-authentication only: a 401 started a new login.
    bool refresh_failed = false; // A refresh failed; previous data was kept.
};

class DeviceDirectory {
public:
    // Starts Active (or Authenticating with re-authentication) when a token or
    // credentials are present, Missing otherwise.
    DeviceDirectory(DirectoryConfig config, bool token_present);

    AuthState auth() const { return auth_; }

    // The AuthSession's state (re-authentication only). Rejected hides all
    // data, like a 401 without re-authentication.
    void set_auth(AuthState state);

    // Called for every confirmed marker. Requests the binding and the device
    // when they are not cached, and retries transient failures.
    void want(const MarkerId& marker, TimePoint now);

    // Explicit Refresh: fetches the device again, or resolves the binding
    // again if it failed. Returns false if nothing can be requested.
    bool refresh(const MarkerId& marker, TimePoint now);

    // Fetches the marker's twin again when it is converging, no request is
    // pending, and poll_interval has passed since the last answer. Returns
    // whether a request was queued.
    bool poll(const MarkerId& marker, TimePoint now);

    // Requests queued since the last call, in order.
    std::vector<ApiRequest> take_requests();

    DirectoryUpdate apply(const ApiResult& result, TimePoint now);

    DeviceView view(const MarkerId& marker) const;

    std::size_t binding_count() const { return bindings_.size(); }
    std::size_t device_count() const { return devices_.size(); }

private:
    struct BindingEntry {
        std::optional<std::string> device_id;
        std::optional<ApiFailure> failure;
        TimePoint failed_at{};
        std::uint64_t pending = 0; // Request id, 0 when idle.
        TimePoint last_used{};
    };

    struct DeviceEntry {
        std::optional<Device> device;
        std::optional<ApiFailure> failure; // Set only when there is no device.
        TimePoint failed_at{};
        std::uint64_t pending = 0;
        TimePoint last_used{};
        TimePoint answered_at{}; // Last result, success or failure.
    };

    // Binds a new marker: from the static map, with a request, or as not registered.
    void bind(const MarkerId& marker, BindingEntry& entry, TimePoint now);
    void resolve(const MarkerId& marker, BindingEntry& entry);
    void fetch(const MarkerId& marker, const std::string& device_id, DeviceEntry& entry);
    // Marks the device as used, creating and requesting it if it is unknown.
    DeviceEntry& touch_device(const MarkerId& marker, const std::string& device_id, TimePoint now);
    bool retry_due(const std::optional<ApiFailure>& failure, TimePoint failed_at, TimePoint now) const;
    void clear();
    // Forgets the request a 401 answered, so it is made again after the login.
    void forget(const ApiResult& result);

    DirectoryConfig config_;
    AuthState auth_;
    std::uint64_t next_id_ = 1;
    std::unordered_map<MarkerId, BindingEntry, MarkerIdHash> bindings_;
    std::unordered_map<std::string, DeviceEntry> devices_;
    std::vector<ApiRequest> queued_;
};

} // namespace btxr
