#include "detection/selection.hpp"

#include <doctest/doctest.h>

#include <vector>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

MarkerId id(int tag) {
    return {"site", "tag36h11", tag};
}

SelectionCandidate cand(int tag, double distance, bool present = true) {
    return {id(tag), distance, present};
}

struct Harness {
    SelectionController ctl{SelectionConfig{}};
    TimePoint now{};

    SelectionEvents step(std::vector<SelectionCandidate> c, Millis dt = 100ms) {
        now += dt;
        return ctl.update(now, c);
    }
    const SelectionState& s() const { return ctl.state(); }
};

} // namespace

TEST_CASE("first selection is immediate and picks the closest marker") {
    Harness h;
    auto e = h.step({cand(1, 0.3), cand(2, 0.1), cand(3, 0.2)});
    CHECK(e.selection_changed);
    REQUIRE(h.s().selected);
    CHECK(*h.s().selected == id(2));
    CHECK(h.s().dwell_progress == 0.0);
}

TEST_CASE("absent markers are not selected initially") {
    Harness h;
    h.step({cand(1, 0.05, false), cand(2, 0.3)});
    CHECK(*h.s().selected == id(2));
}

TEST_CASE("dwell opens the panel after one second") {
    Harness h;
    std::vector c{cand(1, 0.1)};
    h.step(c);
    h.step(c, 500ms);
    CHECK(h.s().dwell_progress == doctest::Approx(0.5));
    CHECK_FALSE(h.s().panel_open);
    auto e = h.step(c, 500ms);
    CHECK(e.panel_opened);
    CHECK(h.s().panel_open);
}

TEST_CASE("challenger must be best for one continuous second") {
    Harness h;
    h.step({cand(1, 0.20), cand(2, 0.30)});
    REQUIRE(*h.s().selected == id(1));

    // Marker 2 becomes clearly closer.
    h.step({cand(1, 0.20), cand(2, 0.05)});
    CHECK(*h.s().challenger == id(2));
    h.step({cand(1, 0.20), cand(2, 0.05)}, 900ms);
    CHECK(*h.s().selected == id(1));
    auto e = h.step({cand(1, 0.20), cand(2, 0.05)}, 100ms);
    CHECK(e.selection_changed);
    CHECK(*h.s().selected == id(2));
}

TEST_CASE("challenger timer restarts when the challenger is interrupted") {
    Harness h;
    h.step({cand(1, 0.20), cand(2, 0.30)});
    h.step({cand(1, 0.20), cand(2, 0.05)});
    h.step({cand(1, 0.20), cand(2, 0.05)}, 600ms);
    h.step({cand(1, 0.20), cand(2, 0.25)}, 100ms); // Interruption.
    CHECK_FALSE(h.s().challenger);
    h.step({cand(1, 0.20), cand(2, 0.05)}, 100ms);
    h.step({cand(1, 0.20), cand(2, 0.05)}, 900ms);
    CHECK(*h.s().selected == id(1));
    h.step({cand(1, 0.20), cand(2, 0.05)}, 100ms);
    CHECK(*h.s().selected == id(2));
}

TEST_CASE("challenger must be at least ten percent closer") {
    Harness h;
    h.step({cand(1, 0.20), cand(2, 0.30)});
    // 0.185 is closer but by less than 10 percent.
    for (int i = 0; i < 30; ++i)
        h.step({cand(1, 0.20), cand(2, 0.185)});
    CHECK(*h.s().selected == id(1));
    CHECK_FALSE(h.s().challenger);
    // 0.18 is exactly 10 percent closer.
    h.step({cand(1, 0.20), cand(2, 0.18)});
    CHECK(*h.s().challenger == id(2));
}

TEST_CASE("dwell resets when the selection changes") {
    Harness h;
    h.step({cand(1, 0.20), cand(2, 0.30)});
    h.step({cand(1, 0.20), cand(2, 0.05)}, 100ms);
    h.step({cand(1, 0.20), cand(2, 0.05)}, 800ms);
    CHECK(h.s().dwell_progress == doctest::Approx(0.9));
    h.step({cand(1, 0.20), cand(2, 0.05)}, 200ms);
    REQUIRE(*h.s().selected == id(2));
    CHECK(h.s().dwell_progress == 0.0);
    CHECK_FALSE(h.s().panel_open);
}

TEST_CASE("changing challenger does not reset dwell") {
    Harness h;
    h.step({cand(1, 0.30), cand(2, 0.40), cand(3, 0.40)});
    h.step({cand(1, 0.30), cand(2, 0.10), cand(3, 0.40)}, 300ms);
    h.step({cand(1, 0.30), cand(2, 0.40), cand(3, 0.10)}, 300ms);
    CHECK(*h.s().challenger == id(3));
    CHECK(h.s().dwell_progress == doctest::Approx(0.6));
}

TEST_CASE("dwell resets immediately when the selected marker is lost") {
    Harness h;
    h.step({cand(1, 0.1)});
    h.step({cand(1, 0.1)}, 700ms);
    CHECK(h.s().dwell_progress == doctest::Approx(0.7));
    auto e = h.step({cand(1, 0.1, false)});
    CHECK(e.became_lost);
    CHECK(h.s().lost);
    CHECK(h.s().dwell_progress == 0.0);
    h.step({cand(1, 0.1)}); // Return: dwell restarts now.
    CHECK_FALSE(h.s().lost);
    h.step({cand(1, 0.1)}, 500ms);
    CHECK(h.s().dwell_progress == doctest::Approx(0.5));
}

TEST_CASE("lost selection holds through grace and blocks replacement") {
    Harness h;
    h.step({cand(1, 0.1), cand(2, 0.3)});
    h.step({cand(1, 0.1), cand(2, 0.3)}, 1000ms);
    REQUIRE(h.s().panel_open);

    for (int i = 0; i < 9; ++i) {
        h.step({cand(1, 0.1, false), cand(2, 0.01)});
        CHECK(*h.s().selected == id(1));
        CHECK(h.s().lost);
        CHECK(h.s().panel_open);
    }

    // Returning restores the selection without another dwell.
    auto e = h.step({cand(1, 0.1), cand(2, 0.3)});
    CHECK(e.restored);
    CHECK(h.s().panel_open);
    CHECK_FALSE(h.s().lost);
}

TEST_CASE("selection moves on after the lost marker is removed") {
    Harness h;
    h.step({cand(1, 0.1), cand(2, 0.3)});
    h.step({cand(1, 0.1), cand(2, 0.3)}, 1000ms);
    h.step({cand(1, 0.1, false), cand(2, 0.3)});
    auto e = h.step({cand(2, 0.3)});
    CHECK(e.cleared);
    CHECK(e.selection_changed);
    CHECK(*h.s().selected == id(2));
    CHECK_FALSE(h.s().panel_open);
}

TEST_CASE("closing the panel restarts dwell") {
    Harness h;
    h.step({cand(1, 0.1)});
    h.step({cand(1, 0.1)}, 1000ms);
    REQUIRE(h.s().panel_open);
    h.ctl.close_panel(h.now);
    CHECK_FALSE(h.s().panel_open);
    h.step({cand(1, 0.1)}, 400ms);
    CHECK(h.s().dwell_progress == doctest::Approx(0.4));
}

TEST_CASE("the edit lock keeps the selection while drafts exist (spec 8.6)") {
    Harness h;
    h.step({cand(1, 0.2), cand(2, 0.5)});
    h.step({cand(1, 0.2), cand(2, 0.5)}, 1000ms);
    REQUIRE(h.s().panel_open);
    h.ctl.hold(true);
    CHECK(h.s().locked);

    // A much closer challenger for far longer than the switch delay.
    for (int i = 0; i < 30; ++i) {
        auto e = h.step({cand(1, 0.2), cand(2, 0.01)});
        CHECK_FALSE(e.selection_changed);
        CHECK_FALSE(h.s().challenger);
    }
    CHECK(h.s().selected == id(1));
    CHECK(h.s().panel_open);

    // Releasing the lock lets hysteresis run again, from the start.
    h.ctl.hold(false);
    CHECK_FALSE(h.s().locked);
    h.step({cand(1, 0.2), cand(2, 0.01)});
    CHECK(h.s().selected == id(1));
    h.step({cand(1, 0.2), cand(2, 0.01)}, 1000ms);
    CHECK(h.s().selected == id(2));
}

TEST_CASE("the edit lock ends when the lost grace period expires") {
    Harness h;
    h.step({cand(1, 0.2), cand(2, 0.5)});
    h.ctl.hold(true);
    h.step({cand(1, 0.2, false), cand(2, 0.01)});
    CHECK(h.s().locked);
    CHECK(h.s().selected == id(1));
    auto e = h.step({cand(2, 0.01)}); // The tracker dropped marker 1.
    CHECK(e.cleared);
    CHECK(h.s().selected == id(2));
    CHECK_FALSE(h.s().locked);
    // Without a selection there is nothing to lock.
    SelectionController empty{SelectionConfig{}};
    empty.hold(true);
    CHECK_FALSE(empty.state().locked);
}
