#pragma once

// In-memory marker-binding and device caches with the request policy of
// docs/api.md 7 (spec 11.3-11.4, 12.1-12.2). Pure: it never performs I/O.
// It queues ApiRequests for the network worker and applies ApiResults.

#include "model/device.hpp"
#include "model/marker_id.hpp"
#include "model/types.hpp"
#include "network/api_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace btxr {

enum class AuthState {
    Missing,  // No token: no requests are made (spec 12.1).
    Active,   // Token present and not rejected so far.
    Rejected, // A 401 was received: data hidden, no further requests (spec 12.2).
};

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
};

struct DirectoryUpdate {
    bool stale = false;          // The result did not match a pending request.
    bool auth_rejected = false;  // This result switched the state to Rejected.
    bool refresh_failed = false; // A refresh failed; previous data was kept.
};

class DeviceDirectory {
public:
    DeviceDirectory(DirectoryConfig config, bool token_present);

    AuthState auth() const { return auth_; }

    // Called for every confirmed marker. Requests the binding and the device
    // when they are not cached, and retries transient failures.
    void want(const MarkerId& marker, TimePoint now);

    // Explicit Refresh: fetches the device again, or resolves the binding
    // again if it failed. Returns false if nothing can be requested.
    bool refresh(const MarkerId& marker, TimePoint now);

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
    };

    void resolve(const MarkerId& marker, BindingEntry& entry);
    void fetch(const MarkerId& marker, const std::string& device_id, DeviceEntry& entry);
    // Marks the device as used, creating and requesting it if it is unknown.
    DeviceEntry& touch_device(const MarkerId& marker, const std::string& device_id, TimePoint now);
    bool retry_due(const std::optional<ApiFailure>& failure, TimePoint failed_at, TimePoint now) const;

    DirectoryConfig config_;
    AuthState auth_;
    std::uint64_t next_id_ = 1;
    std::unordered_map<MarkerId, BindingEntry, MarkerIdHash> bindings_;
    std::unordered_map<std::string, DeviceEntry> devices_;
    std::vector<ApiRequest> queued_;
};

} // namespace btxr
