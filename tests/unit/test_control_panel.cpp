#include "actions/control_panel.hpp"

#include "actions/controls.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>

using namespace btxr;

namespace {

DeviceControl number(const std::string& property, double lo, double hi, std::optional<FieldValue> reported,
                     std::optional<FieldValue> desired = std::nullopt) {
    DeviceControl c;
    c.property = property;
    c.rule.type = FieldType::Integer;
    c.rule.minimum = lo;
    c.rule.maximum = hi;
    c.kind = control_kind(c.rule);
    c.reported = std::move(reported);
    c.desired = std::move(desired);
    return c;
}

DeviceControl toggle(const std::string& property, bool reported) {
    DeviceControl c;
    c.property = property;
    c.rule.type = FieldType::Boolean;
    c.kind = ControlKind::Toggle;
    c.reported = reported;
    return c;
}

DeviceControl text(const std::string& property) {
    DeviceControl c;
    c.property = property;
    c.kind = ControlKind::NotEditable;
    c.not_editable_reason = "Text input not supported";
    return c;
}

// A writable twin with a spindle (800-3000, step 50), coolant and a label.
Device mill(std::int64_t spindle = 1500) {
    Device d;
    d.device_id = "mill";
    d.can_write = true;
    d.controls = {number("spindle", 800, 3000, std::int64_t{spindle}), toggle("coolant", true),
                  text("label")};
    return d;
}

Device many(std::size_t n) {
    Device d;
    d.device_id = "big";
    d.can_write = true;
    for (std::size_t i = 0; i < n; ++i) {
        d.controls.push_back(toggle("p" + std::to_string(i), false));
    }
    return d;
}

std::int64_t integer_draft(const ControlPanel& panel, std::string_view property) {
    const FieldValue* v = panel.draft(property);
    REQUIRE(v);
    REQUIRE(std::holds_alternative<std::int64_t>(*v));
    return std::get<std::int64_t>(*v);
}

} // namespace

TEST_CASE("panel: nothing is highlighted without controls") {
    ControlPanel panel;
    CHECK_FALSE(panel.highlighted());
    Device d;
    d.device_id = "empty";
    panel.sync(d);
    panel.next();
    panel.previous();
    CHECK_FALSE(panel.highlighted());
    CHECK(panel.adjust(d, +1, false).outcome == EditOutcome::NoControl);
}

TEST_CASE("panel: the highlight starts at the top, wraps, and follows its property across refreshes") {
    ControlPanel panel;
    panel.sync(mill());
    CHECK(panel.highlighted() == 0);
    panel.previous();
    CHECK(panel.highlighted() == 2);
    panel.next();
    CHECK(panel.highlighted() == 0);
    panel.next(); // coolant

    Device reordered = mill();
    std::swap(reordered.controls[0], reordered.controls[1]);
    panel.sync(reordered);
    CHECK(panel.highlighted() == 0);

    Device fewer = mill();
    fewer.controls.erase(fewer.controls.begin() + 1); // coolant is gone
    panel.sync(fewer);
    CHECK(panel.highlighted() == 0); // The position is clamped and kept.
}

TEST_CASE("panel: Left/Right edit a draft; stepping back to the current value drops it") {
    ControlPanel panel;
    const Device d = mill();
    panel.sync(d);
    CHECK_FALSE(panel.has_drafts());
    CHECK(panel.adjust(d, +1, false).outcome == EditOutcome::Changed);
    CHECK(integer_draft(panel, "spindle") == 1550);
    panel.adjust(d, +1, true);
    CHECK(integer_draft(panel, "spindle") == 2050);
    panel.adjust(d, -1, true);
    panel.adjust(d, -1, false);
    CHECK(panel.draft("spindle") == nullptr);
    CHECK_FALSE(panel.has_drafts());
}

TEST_CASE("panel: drafts start from the desired value and survive moving the highlight") {
    ControlPanel panel;
    Device d = mill();
    d.controls[0].desired = std::int64_t{1800};
    panel.sync(d);
    panel.adjust(d, +1, false);
    CHECK(integer_draft(panel, "spindle") == 1850);
    panel.next();
    panel.adjust(d, +1, false); // coolant: Yes -> No
    panel.next();
    panel.next(); // back on spindle
    CHECK(integer_draft(panel, "spindle") == 1850);
    const FieldValue* coolant = panel.draft("coolant");
    REQUIRE(coolant);
    CHECK(*coolant == FieldValue{false});
    panel.drop_draft("spindle");
    CHECK(panel.draft("spindle") == nullptr);
    CHECK(panel.has_drafts());
}

TEST_CASE("panel: read-only twins and controls that cannot be edited refuse with a reason") {
    ControlPanel panel;
    Device d = mill();
    d.can_write = false;
    panel.sync(d);
    auto e = panel.adjust(d, +1, false);
    CHECK(e.outcome == EditOutcome::ReadOnlyTwin);
    CHECK(e.reason == "Read-only twin");
    CHECK_FALSE(panel.has_drafts());

    d.can_write = true;
    panel.sync(d);
    panel.previous(); // label
    e = panel.adjust(d, +1, false);
    CHECK(e.outcome == EditOutcome::NotEditable);
    CHECK(e.reason == "Text input not supported");
}

TEST_CASE("panel: a refresh drops drafts that no longer apply (spec 10.3)") {
    ControlPanel panel;
    Device d = mill();
    panel.sync(d);
    panel.adjust(d, +1, false); // spindle 1550
    panel.next();
    panel.adjust(d, +1, false); // coolant No

    // Someone else set the spindle to 1550: the draft equals the current value.
    Device same = mill(1550);
    panel.sync(same);
    CHECK(panel.draft("spindle") == nullptr);
    CHECK(panel.draft("coolant") != nullptr);

    // The coolant control disappears.
    Device gone = mill(1550);
    gone.controls.erase(gone.controls.begin() + 1);
    panel.sync(gone);
    CHECK_FALSE(panel.has_drafts());

    // A narrowed range refuses the draft; a read-only twin drops every draft.
    panel.sync(d);
    panel.previous();
    panel.previous();          // spindle
    panel.adjust(d, +1, true); // 2000
    Device narrow = mill();
    narrow.controls[0].rule.maximum = 1800;
    panel.sync(narrow);
    CHECK(panel.draft("spindle") == nullptr);
    panel.adjust(narrow, -1, false);
    REQUIRE(panel.has_drafts());
    Device locked = narrow;
    locked.can_write = false;
    panel.sync(locked);
    CHECK_FALSE(panel.has_drafts());
}

TEST_CASE("panel: another twin or reset starts over without drafts") {
    ControlPanel panel;
    const Device d = mill();
    panel.sync(d);
    panel.next();
    panel.adjust(d, +1, false);
    Device other = mill();
    other.device_id = "other";
    panel.sync(other);
    CHECK(panel.highlighted() == 0);
    CHECK_FALSE(panel.has_drafts());

    panel.adjust(other, +1, false);
    panel.reset();
    CHECK_FALSE(panel.has_drafts());
    CHECK_FALSE(panel.device_id());
    // A device that is not the synced one is not edited.
    CHECK(panel.adjust(other, +1, false).outcome == EditOutcome::NoControl);
}

TEST_CASE("panel: six rows are visible and the window follows the highlight") {
    ControlPanel panel;
    panel.sync(many(9));
    CHECK(panel.first_visible() == 0);
    for (int i = 0; i < 6; ++i) {
        panel.next();
    }
    CHECK(panel.highlighted() == 6);
    CHECK(panel.first_visible() == 1);
    panel.next();
    panel.next();
    CHECK(panel.first_visible() == 3);
    panel.next(); // wraps to the top
    CHECK(panel.highlighted() == 0);
    CHECK(panel.first_visible() == 0);
    panel.previous(); // wraps to the bottom
    CHECK(panel.first_visible() == 3);

    panel.sync(many(4)); // Fewer rows than the window.
    CHECK(panel.first_visible() == 0);
    CHECK(panel.highlighted() == 3);
}
