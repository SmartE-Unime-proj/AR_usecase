#pragma once

// Temporal confirmation and 2D center tracking per scoped marker identity
// (spec 7.4, 7.6, 7.7).

#include "model/marker_id.hpp"
#include "model/observation.hpp"
#include "model/types.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace btxr {

struct TrackerConfig {
    int confirmation_hits = 2;
    int confirmation_window = 3;  // At most 32 processed frames.
    Millis track_expiry{500};
    Millis lost_grace{1000};      // Applies to the retained (selected) track.
    int maximum_active = 5;
    double smoothing_alpha = 0.6;
};

struct Track {
    MarkerId id;
    Vec2 center_px;        // Smoothed, full-frame camera pixels.
    Vec2 center_norm;      // Smoothed, ROI-normalized.
    double decision_margin = 0.0;
    int hamming = 0;
    TimePoint first_seen{};
    TimePoint last_seen{};
    std::uint32_t history = 0;  // Bit 0 = most recent processed frame.
    bool confirmed = false;
    // Observed at least once within the confirmation window. A confirmed
    // track that is not present is kept only until it expires.
    bool present = false;
};

struct TrackerEvents {
    std::vector<MarkerId> confirmed;
    std::vector<MarkerId> expired;
    // Confirmed identities that were demoted because of capacity limits.
    std::vector<MarkerId> displaced;
    int eligible_count = 0;
    bool capacity_exceeded = false;
};

// Normalized distance from the camera-frame center (spec 8.1).
double center_distance(Vec2 normalized);

class MarkerTracker {
public:
    explicit MarkerTracker(TrackerConfig config);

    // Processes one frame's accepted observations. `roi_px` is the detection
    // region used for normalization.
    TrackerEvents update(std::span<const Observation> observations, const Rect& roi_px,
                         TimePoint now);

    // Removes tracks that have exceeded their expiry. Must also be called
    // when no frame arrives so that timeouts progress.
    void expire(TimePoint now, TrackerEvents& events);

    // The retained identity expires after lost_grace instead of track_expiry.
    void set_retained(std::optional<MarkerId> id) { retained_ = std::move(id); }

    const std::vector<Track>& tracks() const { return tracks_; }
    std::vector<const Track*> confirmed_tracks() const;
    const Track* find(const MarkerId& id) const;

private:
    std::uint32_t window_mask() const;
    void enforce_capacity(TrackerEvents& events);
    void rank_for_capacity(std::vector<Track*>& tracks) const;

    TrackerConfig config_;
    std::vector<Track> tracks_;
    std::optional<MarkerId> retained_;
};

} // namespace btxr
