#include "network/device_directory.hpp"

#include <utility>

namespace btxr {
namespace {

// Removes least recently used entries without a pending request until the
// map fits. Pending entries are kept so that their results still match.
template <typename Map>
void evict_lru(Map& map, std::size_t max_entries) {
    while (map.size() > max_entries) {
        auto victim = map.end();
        for (auto it = map.begin(); it != map.end(); ++it) {
            if (it->second.pending == 0 &&
                (victim == map.end() || it->second.last_used < victim->second.last_used)) {
                victim = it;
            }
        }
        if (victim == map.end()) {
            return;
        }
        map.erase(victim);
    }
}

DeviceView unavailable(std::string reason, std::string device_id = {}) {
    DeviceView v;
    v.state = DeviceViewState::Unavailable;
    v.reason = std::move(reason);
    v.device_id = std::move(device_id);
    return v;
}

} // namespace

DeviceDirectory::DeviceDirectory(DirectoryConfig config, bool token_present)
    // config_ is declared, and so initialized, before auth_.
    : config_(std::move(config)), auth_(!token_present           ? AuthState::Missing
                                        : config_.reauthenticate ? AuthState::Authenticating
                                                                 : AuthState::Active) {}

void DeviceDirectory::clear() {
    bindings_.clear();
    devices_.clear();
    queued_.clear();
}

void DeviceDirectory::set_auth(AuthState state) {
    if (state == AuthState::Rejected && auth_ != AuthState::Rejected) {
        clear();
    }
    auth_ = state;
}

void DeviceDirectory::forget(const ApiResult& result) {
    if (result.kind == ApiRequestKind::ResolveMarker) {
        auto it = bindings_.find(result.marker);
        if (it != bindings_.end() && it->second.pending == result.request_id) {
            bindings_.erase(it);
        }
        return;
    }
    auto it = devices_.find(result.device_id);
    if (it == devices_.end() || it->second.pending != result.request_id) {
        return;
    }
    if (it->second.device) {
        it->second.pending = 0; // Keep the data; the refresh is simply lost.
    } else {
        devices_.erase(it);
    }
}

void DeviceDirectory::bind(const MarkerId& marker, BindingEntry& entry, TimePoint now) {
    if (auto it = config_.static_bindings.find(marker); it != config_.static_bindings.end()) {
        entry.device_id = it->second;
        touch_device(marker, it->second, now);
        return;
    }
    if (config_.lookup_unmapped) {
        resolve(marker, entry);
        return;
    }
    ApiFailure f;
    f.kind = FailureKind::NotFound;
    f.message = "Marker not registered";
    f.detail = "not in network.s4t_markers";
    entry.failure = std::move(f);
    entry.failed_at = now;
}

void DeviceDirectory::resolve(const MarkerId& marker, BindingEntry& entry) {
    entry.pending = next_id_++;
    entry.failure.reset();
    queued_.push_back({entry.pending, ApiRequestKind::ResolveMarker, marker, {}});
}

void DeviceDirectory::fetch(const MarkerId& marker, const std::string& device_id, DeviceEntry& entry) {
    entry.pending = next_id_++;
    queued_.push_back({entry.pending, ApiRequestKind::FetchDevice, marker, device_id});
}

bool DeviceDirectory::retry_due(const std::optional<ApiFailure>& failure, TimePoint failed_at,
                                TimePoint now) const {
    return failure && failure->transient && now - failed_at >= config_.retry_after;
}

DeviceDirectory::DeviceEntry& DeviceDirectory::touch_device(const MarkerId& marker,
                                                            const std::string& device_id, TimePoint now) {
    auto [it, inserted] = devices_.try_emplace(device_id);
    DeviceEntry& entry = it->second;
    entry.last_used = now;
    if (inserted) {
        fetch(marker, device_id, entry);
        // The new entry is pending, so eviction cannot remove it.
        evict_lru(devices_, config_.max_entries);
    }
    return entry;
}

void DeviceDirectory::want(const MarkerId& marker, TimePoint now) {
    if (auth_ != AuthState::Active) {
        return;
    }
    auto [it, inserted] = bindings_.try_emplace(marker);
    BindingEntry& b = it->second;
    b.last_used = now;
    if (inserted) {
        bind(marker, b, now);
        evict_lru(bindings_, config_.max_entries);
        return;
    }
    if (b.pending != 0) {
        return;
    }
    if (!b.device_id) {
        if (retry_due(b.failure, b.failed_at, now)) {
            resolve(marker, b);
        }
        return;
    }
    DeviceEntry& d = touch_device(marker, *b.device_id, now);
    if (d.pending == 0 && !d.device && retry_due(d.failure, d.failed_at, now)) {
        fetch(marker, *b.device_id, d);
    }
}

bool DeviceDirectory::refresh(const MarkerId& marker, TimePoint now) {
    if (auth_ != AuthState::Active) {
        return false;
    }
    auto it = bindings_.find(marker);
    if (it == bindings_.end()) {
        want(marker, now);
        return true;
    }
    BindingEntry& b = it->second;
    b.last_used = now;
    if (b.pending != 0) {
        return true;
    }
    if (!b.device_id) {
        if (!config_.lookup_unmapped) {
            return false;
        }
        resolve(marker, b);
        return true;
    }
    DeviceEntry& d = touch_device(marker, *b.device_id, now);
    if (d.pending == 0) {
        fetch(marker, *b.device_id, d);
    }
    return true;
}

bool DeviceDirectory::poll(const MarkerId& marker, TimePoint now) {
    if (auth_ != AuthState::Active || config_.poll_interval <= Millis{0}) {
        return false;
    }
    auto b = bindings_.find(marker);
    const std::string* device_id =
        b != bindings_.end() && b->second.device_id ? &*b->second.device_id : nullptr;
    if (!device_id) {
        return false;
    }
    auto d = devices_.find(*device_id);
    if (d == devices_.end()) {
        return false;
    }
    DeviceEntry& entry = d->second;
    const Device* device = entry.device ? &*entry.device : nullptr;
    if (entry.pending != 0 || !device || !device->converging ||
        now - entry.answered_at < config_.poll_interval) {
        return false;
    }
    entry.last_used = now;
    fetch(marker, *device_id, entry);
    return true;
}

std::vector<ApiRequest> DeviceDirectory::take_requests() {
    return std::exchange(queued_, {});
}

DirectoryUpdate DeviceDirectory::apply(const ApiResult& result, TimePoint now) {
    DirectoryUpdate update;
    if (auth_ == AuthState::Missing || auth_ == AuthState::Rejected) {
        update.stale = true;
        return update;
    }
    const ApiFailure* failure = result.failure();
    if (failure && failure->kind == FailureKind::Unauthenticated) {
        if (config_.reauthenticate) {
            // Keep the data and request again once the new login succeeds.
            forget(result);
            if (auth_ == AuthState::Active) {
                auth_ = AuthState::Authenticating;
                update.auth_lost = true;
            }
            return update;
        }
        // The token is no longer accepted: hide every sensitive value and stop
        // issuing requests (spec 12.2).
        auth_ = AuthState::Rejected;
        clear();
        update.auth_rejected = true;
        return update;
    }

    if (result.kind == ApiRequestKind::ResolveMarker) {
        auto it = bindings_.find(result.marker);
        if (it == bindings_.end() || it->second.pending != result.request_id) {
            update.stale = true;
            return update;
        }
        BindingEntry& b = it->second;
        b.pending = 0;
        if (const auto* binding = std::get_if<MarkerBinding>(&result.outcome)) {
            b.device_id = binding->device_id;
            b.failure.reset();
            DeviceEntry& d = touch_device(result.marker, binding->device_id, now);
            if (d.pending == 0 && !d.device) {
                fetch(result.marker, binding->device_id, d);
            }
        } else if (failure) {
            b.device_id.reset();
            b.failure = *failure;
            b.failed_at = now;
        }
        return update;
    }

    auto it = devices_.find(result.device_id);
    if (it == devices_.end() || it->second.pending != result.request_id) {
        update.stale = true;
        return update;
    }
    DeviceEntry& d = it->second;
    d.pending = 0;
    d.answered_at = now;
    if (const auto* device = std::get_if<Device>(&result.outcome)) {
        d.device = *device;
        d.failure.reset();
    } else if (failure) {
        if (d.device) {
            // Keep the previous valid data (spec 15.6).
            update.refresh_failed = true;
        } else {
            d.failure = *failure;
            d.failed_at = now;
        }
    }
    return update;
}

DeviceView DeviceDirectory::view(const MarkerId& marker) const {
    if (auth_ == AuthState::Missing) {
        return unavailable("Not authenticated");
    }
    if (auth_ == AuthState::Rejected) {
        return unavailable("Authentication rejected");
    }
    DeviceView loading;
    auto b = bindings_.find(marker);
    if (b == bindings_.end()) {
        return loading;
    }
    if (!b->second.device_id) {
        if (b->second.pending == 0 && b->second.failure) {
            return unavailable(b->second.failure->message);
        }
        return loading;
    }
    loading.device_id = *b->second.device_id;
    auto d = devices_.find(*b->second.device_id);
    if (d == devices_.end()) {
        return loading;
    }
    if (d->second.device) {
        DeviceView live;
        live.state = DeviceViewState::Live;
        live.device = &*d->second.device;
        live.device_id = loading.device_id;
        live.refreshing = d->second.pending != 0;
        return live;
    }
    if (d->second.pending == 0 && d->second.failure) {
        return unavailable(d->second.failure->message, loading.device_id);
    }
    return loading;
}

} // namespace btxr
