#pragma once

// Action invocation lifecycle (spec 10, 11.6-11.7, docs/api.md 6-7). Pure:
// it queues InvokeAction requests for the network worker, applies their
// results, and keeps the latest invocation state per device for the panel.

#include "model/action.hpp"
#include "model/device.hpp"
#include "model/marker_id.hpp"
#include "model/types.hpp"
#include "network/api_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace btxr {

enum class InvocationState { Pending, Succeeded, Failed, Unknown };

std::string_view to_string(InvocationState state);

// Latest invocation for one device, as shown on its action row.
struct InvocationView {
    InvocationState state = InvocationState::Pending;
    std::string action_instance_id;
    std::optional<ActionResultKind> result; // Succeeded only.
    std::string detail;                     // Status label (success) or message (failure).
    bool retry_available = false;           // Unknown outcome, retry still allowed.

    std::string text() const;
};

enum class ActivateResult {
    Sent,     // A new invocation was queued.
    Retried,  // The unknown-outcome invocation was queued again, unchanged.
    Disabled, // The action is disabled (or out of range); nothing was sent.
    Busy,     // This device already has an invocation in flight.
};

struct Activation {
    ActivateResult result = ActivateResult::Sent;
    std::string reason; // Disabled only.
};

struct ActionCompletion {
    InvocationState state = InvocationState::Failed;
    ActionInvocation invocation;
    MarkerId marker;
    std::string device_id;
    std::string device_name; // From the response, else the cached device, else the id.
    std::optional<ActionResultKind> result;
    std::int64_t device_version = -1; // Succeeded only.
    std::string detail;

    std::string text() const;
};

class ActionInvoker {
public:
    // Action request ids live in their own range, like the health probe's.
    static constexpr std::uint64_t kFirstRequestId = std::uint64_t{3} << 61;
    static constexpr std::size_t kMaxEntries = 64;
    // The service keeps idempotency keys for at least 10 minutes (docs/api.md 6.2).
    static constexpr Millis kRetryWindow{600000};

    // Explicit Activate on `device.actions[index]` for the selected `marker`.
    // `client_request_id` is used only for a new invocation.
    Activation activate(const MarkerId& marker, const Device& device, std::size_t index,
                        std::string client_request_id, TimePoint now);

    // Requests queued since the last call, in order.
    std::vector<ApiRequest> take_requests();

    // Completes the matching pending invocation; anything else is ignored.
    std::optional<ActionCompletion> apply(const ApiResult& result, TimePoint now);

    std::optional<InvocationView> view(std::string_view device_id, TimePoint now) const;
    bool pending(std::string_view device_id) const;
    std::size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::optional<ActionInvocation> invocation; // The latest one sent.
        std::string device_name;
        std::uint64_t pending = 0; // Request id, 0 when idle.
        InvocationState state = InvocationState::Pending;
        std::optional<ActionResultKind> result;
        std::string detail;
        std::optional<TimePoint> retry_until; // Unknown outcome only.
        TimePoint last_used{};
    };

    const Entry* find(std::string_view device_id) const;
    Entry& entry_for(const std::string& device_id, TimePoint now);
    void send(Entry& entry, ActionInvocation invocation);

    std::uint64_t next_id_ = kFirstRequestId;
    std::unordered_map<std::string, Entry> entries_;
    std::vector<ApiRequest> queued_;
};

} // namespace btxr
