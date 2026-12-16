#include "actions/control_writer.hpp"

#include "actions/controls.hpp"

#include <algorithm>
#include <utility>

namespace btxr {
namespace {

// The service may have applied the write, so these are never reported as a
// failure: a timeout, a broken connection, or an answer that cannot be read.
bool outcome_unknown(FailureKind kind) {
    switch (kind) {
    case FailureKind::Timeout:
    case FailureKind::Transport:
    case FailureKind::TooLarge:
    case FailureKind::InvalidResponse:
        return true;
    case FailureKind::Unauthenticated:
    case FailureKind::Forbidden:
    case FailureKind::NotFound:
    case FailureKind::Redirect:
    case FailureKind::Service:
    case FailureKind::QueueFull:
        break;
    }
    return false;
}

std::string describe(WriteState state, bool withdraw, std::optional<ActionResultKind> result,
                     const std::string& detail, bool retry) {
    switch (state) {
    case WriteState::Pending:
        return withdraw ? "Withdrawing..." : "Sending...";
    case WriteState::Succeeded:
        return (result == ActionResultKind::Accepted ? "Accepted: " : "Done: ") + detail;
    case WriteState::Failed:
        return "Failed: " + detail;
    case WriteState::Unknown:
        if (!retry) {
            return "Unknown outcome";
        }
        return withdraw ? "Unknown outcome - Del to retry" : "Unknown outcome - Enter to retry";
    }
    return {};
}

bool same_write(const ActionInvocation& sent, const std::optional<FieldValue>& value) {
    if (sent.value && value) {
        return same_value(*sent.value, *value);
    }
    return !sent.value && !value;
}

} // namespace

std::string_view to_string(WriteState state) {
    switch (state) {
    case WriteState::Pending:
        return "pending";
    case WriteState::Succeeded:
        return "succeeded";
    case WriteState::Failed:
        return "failed";
    case WriteState::Unknown:
        return "unknown";
    }
    return "unknown";
}

std::string WriteView::text() const {
    return describe(state, withdraw, result, detail, retry_available);
}

std::string WriteCompletion::text() const {
    return describe(state, invocation.withdraw(), result, detail, false);
}

Submission ControlWriter::set(const MarkerId& marker, const Device& device, const DeviceControl& control,
                              const FieldValue& value, std::string client_request_id, TimePoint now) {
    return submit(marker, device, control, value, std::move(client_request_id), now);
}

Submission ControlWriter::withdraw(const MarkerId& marker, const Device& device, const DeviceControl& control,
                                   std::string client_request_id, TimePoint now) {
    return submit(marker, device, control, std::nullopt, std::move(client_request_id), now);
}

Submission ControlWriter::submit(const MarkerId& marker, const Device& device, const DeviceControl& control,
                                 std::optional<FieldValue> value, std::string client_request_id,
                                 TimePoint now) {
    if (pending(device.device_id, control.property)) {
        return {SubmitResult::Busy, {}};
    }
    if (!device.can_write) {
        return {SubmitResult::Refused, "Read-only twin"};
    }
    if (value) {
        // The service would refuse it with a 422; say why without asking.
        if (auto problem = value_problem(control.rule, *value)) {
            return {SubmitResult::Refused, *problem};
        }
    } else if (!control.desired) {
        return {SubmitResult::Refused, "Nothing to withdraw"};
    }

    Entry& e = entry_for({device.device_id, control.property}, now);
    e.device_name = device.name.value_or(device.device_id);
    if (e.state == WriteState::Unknown && e.retry_until && now < *e.retry_until && e.invocation &&
        same_write(*e.invocation, value)) {
        send(e, *e.invocation);
        return {SubmitResult::Retried, {}};
    }
    send(e, ActionInvocation{device.device_id, control.property, std::move(value), control.label,
                             device.version, std::move(client_request_id), marker});
    return {SubmitResult::Sent, {}};
}

void ControlWriter::send(Entry& entry, ActionInvocation invocation) {
    ApiRequest request;
    request.id = next_id_++;
    request.kind = ApiRequestKind::InvokeAction;
    request.marker = invocation.marker;
    request.device_id = invocation.device_id;
    request.invocation = invocation;
    entry.invocation = std::move(invocation);
    entry.pending = request.id;
    entry.state = WriteState::Pending;
    entry.result.reset();
    entry.detail.clear();
    entry.retry_until.reset();
    queued_.push_back(std::move(request));
}

std::vector<ApiRequest> ControlWriter::take_requests() {
    return std::exchange(queued_, {});
}

std::optional<WriteCompletion> ControlWriter::apply(const ApiResult& result, TimePoint now) {
    if (result.kind != ApiRequestKind::InvokeAction || result.request_id == 0) {
        return std::nullopt;
    }
    auto it = std::ranges::find_if(entries_,
                                   [&](const auto& kv) { return kv.second.pending == result.request_id; });
    if (it == entries_.end() || !it->second.invocation) {
        return std::nullopt;
    }
    Entry& e = it->second;
    e.pending = 0;
    e.last_used = now;

    WriteCompletion c;
    c.invocation = e.invocation.value_or(ActionInvocation{});
    c.device_name = e.device_name;
    if (const auto* ok = std::get_if<ActionResult>(&result.outcome)) {
        c.state = WriteState::Succeeded;
        c.result = ok->result;
        c.detail = ok->status_label;
        c.correlation_id = ok->correlation_id;
    } else if (const ApiFailure* f = result.failure()) {
        c.state = outcome_unknown(f->kind) ? WriteState::Unknown : WriteState::Failed;
        c.detail = f->message;
    }

    e.state = c.state;
    e.result = c.result;
    e.detail = c.detail;
    if (c.state == WriteState::Unknown) {
        e.retry_until = now + kRetryWindow;
    }
    return c;
}

std::optional<WriteView> ControlWriter::view(std::string_view device_id, std::string_view property,
                                             TimePoint now) const {
    const Entry* e = find(device_id, property);
    if (!e || !e->invocation) {
        return std::nullopt;
    }
    WriteView v;
    v.state = e->state;
    v.withdraw = e->invocation->withdraw();
    v.result = e->result;
    v.detail = e->detail;
    v.retry_available = e->state == WriteState::Unknown && e->retry_until && now < *e->retry_until;
    return v;
}

bool ControlWriter::pending(std::string_view device_id, std::string_view property) const {
    const Entry* e = find(device_id, property);
    return e && e->pending != 0;
}

const ControlWriter::Entry* ControlWriter::find(std::string_view device_id, std::string_view property) const {
    auto it = entries_.find(Key{device_id, property});
    return it == entries_.end() ? nullptr : &it->second;
}

ControlWriter::Entry& ControlWriter::entry_for(const Key& key, TimePoint now) {
    if (!entries_.contains(key) && entries_.size() >= kMaxEntries) {
        // Evict the least recently used idle entry; pending ones must finish.
        auto victim = entries_.end();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.pending == 0 &&
                (victim == entries_.end() || it->second.last_used < victim->second.last_used)) {
                victim = it;
            }
        }
        if (victim != entries_.end()) {
            entries_.erase(victim);
        }
    }
    Entry& e = entries_[key];
    e.last_used = now;
    return e;
}

} // namespace btxr
