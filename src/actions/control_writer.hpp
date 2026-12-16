#pragma once

// Control writes: setting or withdrawing one desired value (spec 10.3,
// docs/api-s4t.md 6, D-117). Pure: it queues InvokeAction requests for the
// network worker, applies their results, and keeps the latest write per
// twin and property for the panel. Only a property whose own request is
// unanswered is busy.

#include "model/action.hpp"
#include "model/device.hpp"
#include "model/marker_id.hpp"
#include "model/types.hpp"
#include "network/api_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace btxr {

enum class WriteState { Pending, Succeeded, Failed, Unknown };

std::string_view to_string(WriteState state);

// The latest write to one property, as shown on its control row.
struct WriteView {
    WriteState state = WriteState::Pending;
    bool withdraw = false;
    std::optional<ActionResultKind> result; // Succeeded only.
    std::string detail;                     // Status label (success) or message (failure).
    bool retry_available = false;           // Unknown outcome, retry still allowed.

    std::string text() const;
};

enum class SubmitResult {
    Sent,    // A new request was queued.
    Retried, // The unknown-outcome request was queued again, unchanged.
    Busy,    // This property already has a request in flight.
    Refused, // Not sent: see Submission::reason.
};

struct Submission {
    SubmitResult result = SubmitResult::Sent;
    std::string reason; // Refused only.
};

struct WriteCompletion {
    WriteState state = WriteState::Failed;
    ActionInvocation invocation;
    std::string device_name; // The twin's name when sent, else its id.
    std::optional<ActionResultKind> result;
    std::string detail;
    std::string correlation_id; // Succeeded only.

    std::string text() const;
};

class ControlWriter {
public:
    // Write request ids live in their own range, like the health probe's.
    static constexpr std::uint64_t kFirstRequestId = std::uint64_t{3} << 61;
    static constexpr std::size_t kMaxEntries = 64;
    // How long Enter (or Delete) repeats a write whose outcome is unknown.
    static constexpr Millis kRetryWindow{600000};

    // `value` for `control` of `device`, the twin of the selected `marker`.
    // `client_request_id` is used only for a new request.
    Submission set(const MarkerId& marker, const Device& device, const DeviceControl& control,
                   const FieldValue& value, std::string client_request_id, TimePoint now);

    // Withdraws the control's desired value.
    Submission withdraw(const MarkerId& marker, const Device& device, const DeviceControl& control,
                        std::string client_request_id, TimePoint now);

    // Requests queued since the last call, in order.
    std::vector<ApiRequest> take_requests();

    // Completes the matching pending write; anything else is ignored.
    std::optional<WriteCompletion> apply(const ApiResult& result, TimePoint now);

    std::optional<WriteView> view(std::string_view device_id, std::string_view property, TimePoint now) const;
    bool pending(std::string_view device_id, std::string_view property) const;
    std::size_t size() const { return entries_.size(); }

private:
    using Key = std::pair<std::string, std::string>; // device id, property

    struct Entry {
        std::optional<ActionInvocation> invocation; // The latest one sent.
        std::string device_name;
        std::uint64_t pending = 0; // Request id, 0 when idle.
        WriteState state = WriteState::Pending;
        std::optional<ActionResultKind> result;
        std::string detail;
        std::optional<TimePoint> retry_until; // Unknown outcome only.
        TimePoint last_used{};
    };

    Submission submit(const MarkerId& marker, const Device& device, const DeviceControl& control,
                      std::optional<FieldValue> value, std::string client_request_id, TimePoint now);
    const Entry* find(std::string_view device_id, std::string_view property) const;
    Entry& entry_for(const Key& key, TimePoint now);
    void send(Entry& entry, ActionInvocation invocation);

    std::uint64_t next_id_ = kFirstRequestId;
    std::map<Key, Entry> entries_;
    std::vector<ApiRequest> queued_;
};

} // namespace btxr
