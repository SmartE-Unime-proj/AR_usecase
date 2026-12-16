#include "actions/action_invoker.hpp"

#include <algorithm>
#include <utility>

namespace btxr {
namespace {

// The service may have run the action, so these are never reported as a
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

std::string describe(InvocationState state, std::optional<ActionResultKind> result, const std::string& detail,
                     bool retry) {
    switch (state) {
    case InvocationState::Pending:
        return "Sending...";
    case InvocationState::Succeeded:
        return (result == ActionResultKind::Accepted ? "Accepted: " : "Done: ") + detail;
    case InvocationState::Failed:
        return "Failed: " + detail;
    case InvocationState::Unknown:
        return retry ? "Unknown outcome - Enter to retry" : "Unknown outcome";
    }
    return {};
}

} // namespace

std::string_view to_string(InvocationState state) {
    switch (state) {
    case InvocationState::Pending:
        return "pending";
    case InvocationState::Succeeded:
        return "succeeded";
    case InvocationState::Failed:
        return "failed";
    case InvocationState::Unknown:
        return "unknown";
    }
    return "unknown";
}

std::string InvocationView::text() const {
    return describe(state, result, detail, retry_available);
}

std::string ActionCompletion::text() const {
    return describe(state, result, detail, false);
}

Activation ActionInvoker::activate(const MarkerId& marker, const Device& device, std::size_t index,
                                   std::string client_request_id, TimePoint now) {
    if (index >= device.actions.size()) {
        return {ActivateResult::Disabled, "Action unavailable"};
    }
    const DeviceAction& action = device.actions[index];
    if (const Entry* e = find(device.device_id); e && e->pending) {
        return {ActivateResult::Busy, {}};
    }
    if (!action.enabled) {
        return {ActivateResult::Disabled, action.disabled_reason.value_or("Action disabled")};
    }

    Entry& e = entry_for(device.device_id, now);
    e.device_name = device.name.value_or(device.device_id);
    const bool retry = e.state == InvocationState::Unknown && e.retry_until && now < *e.retry_until &&
                       e.invocation && e.invocation->action_instance_id == action.action_instance_id;
    if (retry) {
        send(e, *e.invocation);
        return {ActivateResult::Retried, {}};
    }
    send(e, ActionInvocation{action.action_instance_id, action.action_id, action.label, device.device_id,
                             action.expected_device_version, std::move(client_request_id), marker,
                             action.payload, action.clear_property});
    return {ActivateResult::Sent, {}};
}

void ActionInvoker::send(Entry& entry, ActionInvocation invocation) {
    ApiRequest request;
    request.id = next_id_++;
    request.kind = ApiRequestKind::InvokeAction;
    request.marker = invocation.marker;
    request.device_id = invocation.device_id;
    request.invocation = invocation;
    entry.invocation = std::move(invocation);
    entry.pending = request.id;
    entry.state = InvocationState::Pending;
    entry.result.reset();
    entry.detail.clear();
    entry.retry_until.reset();
    queued_.push_back(std::move(request));
}

std::vector<ApiRequest> ActionInvoker::take_requests() {
    return std::exchange(queued_, {});
}

std::optional<ActionCompletion> ActionInvoker::apply(const ApiResult& result, TimePoint now) {
    if (result.kind != ApiRequestKind::InvokeAction || result.request_id == 0) {
        return std::nullopt;
    }
    auto it = entries_.find(result.device_id);
    if (it == entries_.end()) {
        return std::nullopt;
    }
    Entry& e = it->second;
    if (e.pending != result.request_id || !e.invocation) {
        return std::nullopt;
    }
    e.pending = 0;
    e.last_used = now;

    ActionCompletion c;
    c.invocation = *e.invocation;
    c.marker = c.invocation.marker;
    c.device_id = result.device_id;
    c.device_name = e.device_name;
    if (const auto* ok = std::get_if<ActionResult>(&result.outcome)) {
        c.state = InvocationState::Succeeded;
        c.result = ok->result;
        c.device_version = ok->device_version;
        c.detail = ok->status_label;
        if (ok->device_name) {
            c.device_name = *ok->device_name;
        }
    } else if (const ApiFailure* f = result.failure()) {
        c.state = outcome_unknown(f->kind) ? InvocationState::Unknown : InvocationState::Failed;
        c.detail = f->message;
    }

    e.state = c.state;
    e.result = c.result;
    e.detail = c.detail;
    if (c.state == InvocationState::Unknown) {
        e.retry_until = now + kRetryWindow;
    }
    return c;
}

std::optional<InvocationView> ActionInvoker::view(std::string_view device_id, TimePoint now) const {
    const Entry* e = find(device_id);
    if (!e || !e->invocation) {
        return std::nullopt;
    }
    InvocationView v;
    v.state = e->state;
    v.action_instance_id = e->invocation->action_instance_id;
    v.result = e->result;
    v.detail = e->detail;
    v.retry_available = e->state == InvocationState::Unknown && e->retry_until && now < *e->retry_until;
    return v;
}

bool ActionInvoker::pending(std::string_view device_id) const {
    const Entry* e = find(device_id);
    return e && e->pending != 0;
}

const ActionInvoker::Entry* ActionInvoker::find(std::string_view device_id) const {
    auto it = entries_.find(std::string(device_id));
    return it == entries_.end() ? nullptr : &it->second;
}

ActionInvoker::Entry& ActionInvoker::entry_for(const std::string& device_id, TimePoint now) {
    if (!entries_.contains(device_id) && entries_.size() >= kMaxEntries) {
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
    Entry& e = entries_[device_id];
    e.last_used = now;
    return e;
}

} // namespace btxr
