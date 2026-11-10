#include "detection/marker_tracker.hpp"

#include "hud/mapping.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <tuple>
#include <unordered_map>

namespace btxr {
namespace {

// Distances within this band are considered similar for capacity ranking,
// so that decision margin breaks the tie.
constexpr double kSimilarDistance = 0.02;

} // namespace

double center_distance(Vec2 n) { return std::hypot(n.x - 0.5, n.y - 0.5); }

MarkerTracker::MarkerTracker(TrackerConfig config) : config_(config) {
    config_.confirmation_window = std::clamp(config_.confirmation_window, 1, 32);
    config_.confirmation_hits = std::clamp(config_.confirmation_hits, 1, config_.confirmation_window);
    config_.maximum_active = std::max(config_.maximum_active, 1);
    config_.smoothing_alpha = std::clamp(config_.smoothing_alpha, 0.0, 1.0);
}

std::uint32_t MarkerTracker::window_mask() const {
    return config_.confirmation_window >= 32 ? 0xFFFFFFFFu
                                             : ((1u << config_.confirmation_window) - 1u);
}

TrackerEvents MarkerTracker::update(std::span<const Observation> observations, const Rect& roi_px,
                                    TimePoint now) {
    TrackerEvents events;
    const std::uint32_t mask = window_mask();

    for (Track& t : tracks_) {
        t.history = (t.history << 1) & mask;
    }

    // At most one observation per identity per frame: keep the most confident.
    std::unordered_map<MarkerId, const Observation*, MarkerIdHash> best;
    for (const Observation& o : observations) {
        auto [it, inserted] = best.try_emplace(o.id, &o);
        if (!inserted && o.decision_margin > it->second->decision_margin) {
            it->second = &o;
        }
    }

    for (const auto& [id, obs] : best) {
        auto it = std::ranges::find(tracks_, id, &Track::id);
        if (it == tracks_.end()) {
            Track t;
            t.id = id;
            t.center_px = obs->center;
            t.first_seen = now;
            tracks_.push_back(std::move(t));
            it = std::prev(tracks_.end());
        } else {
            const double a = config_.smoothing_alpha;
            it->center_px = obs->center * a + it->center_px * (1.0 - a);
        }
        it->history |= 1u;
        it->last_seen = now;
        it->decision_margin = obs->decision_margin;
        it->hamming = obs->hamming;
    }

    for (Track& t : tracks_) {
        t.center_norm = normalize_to_roi(t.center_px, roi_px);
        t.present = (t.history & mask) != 0;
    }

    // Unconfirmed identities that fell out of the window are forgotten.
    std::erase_if(tracks_, [](const Track& t) { return !t.confirmed && !t.present; });

    expire(now, events);
    enforce_capacity(events);
    return events;
}

void MarkerTracker::expire(TimePoint now, TrackerEvents& events) {
    std::erase_if(tracks_, [&](const Track& t) {
        const bool retained = retained_ && *retained_ == t.id;
        const Millis limit = retained ? config_.lost_grace : config_.track_expiry;
        if (now - t.last_seen <= limit) {
            return false;
        }
        if (t.confirmed) {
            events.expired.push_back(t.id);
        }
        return true;
    });
}

void MarkerTracker::rank_for_capacity(std::vector<Track*>& tracks) const {
    // The retained (selected) track always keeps its place. Others are taken
    // greedily: the closest remaining track, unless another track within
    // kSimilarDistance of it has a higher decision margin.
    auto distance = [](const Track* t) { return center_distance(t->center_norm); };
    auto by_distance = [&](const Track* a, const Track* b) {
        return std::tuple{distance(a), a->id} < std::tuple{distance(b), b->id};
    };
    std::vector<Track*> remaining = tracks;
    std::vector<Track*> ranked;
    ranked.reserve(tracks.size());
    if (retained_) {
        if (auto it = std::ranges::find_if(remaining, [&](const Track* t) { return t->id == *retained_; });
            it != remaining.end()) {
            ranked.push_back(*it);
            remaining.erase(it);
        }
    }
    std::ranges::sort(remaining, by_distance);
    while (!remaining.empty()) {
        const double nearest = distance(remaining.front());
        auto pick = remaining.begin();
        for (auto it = remaining.begin(); it != remaining.end() && distance(*it) - nearest <= kSimilarDistance;
             ++it) {
            if ((*it)->decision_margin > (*pick)->decision_margin) {
                pick = it;
            }
        }
        ranked.push_back(*pick);
        remaining.erase(pick);
    }
    tracks = std::move(ranked);
}

void MarkerTracker::enforce_capacity(TrackerEvents& events) {
    std::vector<Track*> eligible;
    for (Track& t : tracks_) {
        const int hits = std::popcount(t.history);
        if (t.confirmed || hits >= config_.confirmation_hits) {
            eligible.push_back(&t);
        }
    }
    events.eligible_count = static_cast<int>(eligible.size());

    const auto max = static_cast<std::size_t>(config_.maximum_active);
    if (eligible.size() > max) {
        events.capacity_exceeded = true;
        rank_for_capacity(eligible);
    }

    for (std::size_t i = 0; i < eligible.size(); ++i) {
        Track& t = *eligible[i];
        const bool keep = i < max;
        if (keep && !t.confirmed) {
            t.confirmed = true;
            events.confirmed.push_back(t.id);
        } else if (!keep && t.confirmed) {
            t.confirmed = false;
            events.displaced.push_back(t.id);
        }
    }
}

std::vector<const Track*> MarkerTracker::confirmed_tracks() const {
    std::vector<const Track*> out;
    for (const Track& t : tracks_) {
        if (t.confirmed) {
            out.push_back(&t);
        }
    }
    return out;
}

const Track* MarkerTracker::find(const MarkerId& id) const {
    auto it = std::ranges::find(tracks_, id, &Track::id);
    return it == tracks_.end() ? nullptr : &*it;
}

} // namespace btxr
