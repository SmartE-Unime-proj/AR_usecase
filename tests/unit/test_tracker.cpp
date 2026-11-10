#include "detection/marker_tracker.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <vector>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

const Rect kRoi{0, 0, 1000, 1000};

Observation obs(int tag, double x = 500, double y = 500, double margin = 50.0) {
    Observation o;
    o.id = {"site", "tag36h11", tag};
    o.center = {x, y};
    o.decision_margin = margin;
    return o;
}

struct Harness {
    MarkerTracker tracker;
    TimePoint now{};
    std::uint64_t seq = 0;

    explicit Harness(TrackerConfig cfg = {}) : tracker(cfg) {}

    TrackerEvents frame(std::vector<Observation> observations, Millis dt = 33ms) {
        now += dt;
        ++seq;
        return tracker.update(observations, kRoi, now);
    }

    bool confirmed(int tag) const {
        const Track* t = tracker.find({"site", "tag36h11", tag});
        return t && t->confirmed;
    }
    bool exists(int tag) const { return tracker.find({"site", "tag36h11", tag}) != nullptr; }
};

} // namespace

TEST_CASE("temporal confirmation requires two hits in the last three frames") {
    Harness h;
    auto e1 = h.frame({obs(1)});
    CHECK(e1.confirmed.empty());
    CHECK_FALSE(h.confirmed(1));

    auto e2 = h.frame({obs(1)});
    REQUIRE(e2.confirmed.size() == 1);
    CHECK(e2.confirmed[0].tag_id == 1);
    CHECK(h.confirmed(1));
}

TEST_CASE("temporal confirmation accepts a gap inside the window") {
    Harness h;
    h.frame({obs(1)});
    h.frame({});
    CHECK_FALSE(h.confirmed(1));
    h.frame({obs(1)});
    CHECK(h.confirmed(1));
}

TEST_CASE("isolated detections are rejected and forgotten") {
    Harness h;
    h.frame({obs(1)});
    h.frame({});
    h.frame({});
    CHECK_FALSE(h.confirmed(1));
    h.frame({});
    CHECK_FALSE(h.exists(1));
    // A later single hit starts over rather than combining with old history.
    h.frame({obs(1)});
    CHECK_FALSE(h.confirmed(1));
}

TEST_CASE("configurable confirmation policy") {
    TrackerConfig cfg;
    cfg.confirmation_hits = 3;
    cfg.confirmation_window = 4;
    Harness h(cfg);
    h.frame({obs(1)});
    h.frame({obs(1)});
    h.frame({});
    CHECK_FALSE(h.confirmed(1));
    h.frame({obs(1)});
    CHECK(h.confirmed(1));
}

TEST_CASE("duplicate observations in one frame count once") {
    Harness h;
    h.frame({obs(1, 100, 100, 10.0), obs(1, 900, 900, 80.0)});
    CHECK_FALSE(h.confirmed(1));
    const Track* t = h.tracker.find({"site", "tag36h11", 1});
    REQUIRE(t);
    CHECK(t->center_px == Vec2{900, 900});
}

TEST_CASE("center smoothing uses an exponential moving average") {
    TrackerConfig cfg;
    cfg.smoothing_alpha = 0.5;
    Harness h(cfg);
    h.frame({obs(1, 100, 200)});
    h.frame({obs(1, 300, 400)});
    const Track* t = h.tracker.find({"site", "tag36h11", 1});
    REQUIRE(t);
    CHECK(t->center_px.x == doctest::Approx(200));
    CHECK(t->center_px.y == doctest::Approx(300));
    CHECK(t->center_norm.x == doctest::Approx(0.2));
    CHECK(t->center_norm.y == doctest::Approx(0.3));
}

TEST_CASE("confirmed markers expire after track_expiry without observations") {
    Harness h;
    h.frame({obs(1)});
    h.frame({obs(1)});
    REQUIRE(h.confirmed(1));

    // Absent from the window but not yet expired: still confirmed, not present.
    for (int i = 0; i < 3; ++i)
        h.frame({}, 100ms);
    REQUIRE(h.exists(1));
    CHECK_FALSE(h.tracker.find({"site", "tag36h11", 1})->present);

    auto e = h.frame({}, 250ms); // 550 ms since the last observation.
    REQUIRE(e.expired.size() == 1);
    CHECK_FALSE(h.exists(1));
}

TEST_CASE("expiry progresses without new frames") {
    Harness h;
    h.frame({obs(1)});
    h.frame({obs(1)});
    TrackerEvents events;
    h.tracker.expire(h.now + 400ms, events);
    CHECK(h.exists(1));
    h.tracker.expire(h.now + 501ms, events);
    CHECK_FALSE(h.exists(1));
    CHECK(events.expired.size() == 1);
}

TEST_CASE("retained marker uses the lost grace period") {
    Harness h;
    h.frame({obs(1)});
    h.frame({obs(1)});
    h.tracker.set_retained(MarkerId{"site", "tag36h11", 1});
    TrackerEvents events;
    h.tracker.expire(h.now + 900ms, events);
    CHECK(h.exists(1));
    h.tracker.expire(h.now + 1001ms, events);
    CHECK_FALSE(h.exists(1));
}

TEST_CASE("returning after expiry requires confirmation again") {
    Harness h;
    h.frame({obs(1)});
    h.frame({obs(1)});
    h.frame({}, 600ms);
    REQUIRE_FALSE(h.exists(1));
    h.frame({obs(1)});
    CHECK_FALSE(h.confirmed(1));
    h.frame({obs(1)});
    CHECK(h.confirmed(1));
}

TEST_CASE("capacity keeps at most five confirmed markers, preferring the center") {
    Harness h;
    std::vector<Observation> many;
    for (int i = 0; i < 7; ++i) {
        // Tag i is placed progressively farther from the center.
        many.push_back(obs(i, 500 + i * 60.0, 500));
    }
    h.frame(many);
    auto e = h.frame(many);
    CHECK(e.capacity_exceeded);
    CHECK(e.eligible_count == 7);
    CHECK(h.tracker.confirmed_tracks().size() == 5);
    for (int i = 0; i < 5; ++i)
        CHECK(h.confirmed(i));
    CHECK_FALSE(h.confirmed(5));
    CHECK_FALSE(h.confirmed(6));
}

TEST_CASE("capacity ties at similar distance prefer higher decision margin") {
    TrackerConfig cfg;
    cfg.maximum_active = 1;
    Harness h(cfg);
    std::vector<Observation> two{obs(1, 600, 500, 30.0), obs(2, 400, 501, 90.0)};
    h.frame(two);
    h.frame(two);
    CHECK(h.confirmed(2));
    CHECK_FALSE(h.confirmed(1));
}

TEST_CASE("center distance scoring") {
    CHECK(center_distance({0.5, 0.5}) == doctest::Approx(0.0));
    CHECK(center_distance({0.8, 0.5}) == doctest::Approx(0.3));
    CHECK(center_distance({0.5, 0.1}) == doctest::Approx(0.4));
    CHECK(center_distance({0.8, 0.9}) == doctest::Approx(0.5));
    CHECK(center_distance({0.0, 0.0}) == doctest::Approx(std::sqrt(0.5)));
}
