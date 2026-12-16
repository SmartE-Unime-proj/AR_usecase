#include "actions/controls.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>

using namespace btxr;

namespace {

ControlRule integer_rule(double lo, double hi, std::string unit = "") {
    ControlRule r;
    r.type = FieldType::Integer;
    r.minimum = lo;
    r.maximum = hi;
    r.unit = std::move(unit);
    return r;
}

ControlRule number_rule(double lo, double hi) {
    ControlRule r = integer_rule(lo, hi);
    r.type = FieldType::Float;
    return r;
}

ControlRule bool_rule() {
    ControlRule r;
    r.type = FieldType::Boolean;
    return r;
}

ControlRule enum_rule() {
    ControlRule r;
    r.type = FieldType::String;
    r.choices = {std::string("auto"), std::string("manual"), std::string("maintenance")};
    return r;
}

DeviceControl control(ControlRule rule, std::optional<FieldValue> reported,
                      std::optional<FieldValue> desired = std::nullopt) {
    DeviceControl c;
    c.property = "p";
    c.kind = control_kind(rule);
    c.not_editable_reason = not_editable_reason(rule);
    c.rule = std::move(rule);
    c.reported = std::move(reported);
    c.desired = std::move(desired);
    return c;
}

template <typename T>
T as(const std::optional<FieldValue>& v) {
    REQUIRE(v.has_value());
    const FieldValue value = v.value_or(FieldValue{T{}});
    REQUIRE(std::holds_alternative<T>(value));
    return std::get<T>(value);
}

} // namespace

TEST_CASE("control kinds follow the rule (spec 10.2)") {
    CHECK(control_kind(bool_rule()) == ControlKind::Toggle);
    CHECK(control_kind(enum_rule()) == ControlKind::Choice);
    CHECK(control_kind(integer_rule(800, 3000)) == ControlKind::Number);
    CHECK(control_kind(number_rule(0, 280)) == ControlKind::Number);

    ControlRule open = integer_rule(0, 1);
    open.maximum.reset();
    CHECK(control_kind(open) == ControlKind::NotEditable);
    CHECK(not_editable_reason(open) == "No range");

    ControlRule text;
    text.type = FieldType::String;
    CHECK(control_kind(text) == ControlKind::NotEditable);
    CHECK(not_editable_reason(text) == "Text input not supported");

    // An enum makes any type a choice, even a number without bounds.
    ControlRule speeds;
    speeds.type = FieldType::Integer;
    speeds.choices = {std::int64_t{1}, std::int64_t{2}};
    CHECK(control_kind(speeds) == ControlKind::Choice);
    CHECK(not_editable_reason(speeds).empty());
}

TEST_CASE("values are checked against the rule") {
    CHECK_FALSE(value_problem(integer_rule(800, 3000), std::int64_t{1500}));
    CHECK(value_problem(integer_rule(800, 3000), std::int64_t{5000}) == "Out of range");
    CHECK(value_problem(integer_rule(800, 3000), 1500.0) == "Wrong type");
    CHECK(value_problem(integer_rule(800, 3000), true) == "Wrong type");
    CHECK_FALSE(value_problem(number_rule(0, 280), std::int64_t{200})); // An integer is a number.
    CHECK(value_problem(number_rule(0, 280), false) == "Wrong type");   // A boolean is not.
    CHECK_FALSE(value_problem(enum_rule(), std::string("manual")));
    CHECK(value_problem(enum_rule(), std::string("off")) == "Not an allowed value");
    ControlRule text;
    text.max_length = 3;
    CHECK_FALSE(value_problem(text, std::string("abc")));
    CHECK(value_problem(text, std::string("abcd")) == "Too long");
    CHECK(value_problem(text, std::string("\xC2\xB0\xC2\xB0\xC2\xB0")) == std::nullopt); // Code points.
}

TEST_CASE("the number step is a fiftieth of the range, rounded to 1-2-5 (D-117)") {
    CHECK(number_step(integer_rule(800, 3000)) == 50.0); // 44
    CHECK(number_step(integer_rule(50, 120)) == 1.0);    // 1.4
    CHECK(number_step(number_rule(0, 280)) == 5.0);      // 5.6
    CHECK(number_step(number_rule(0, 100)) == 2.0);      // 2
    CHECK(number_step(number_rule(0, 1)) == doctest::Approx(0.02));
    CHECK(number_step(number_rule(0, 0.4)) == doctest::Approx(0.01)); // 0.008
    CHECK(number_step(integer_rule(0, 10)) == 1.0);                   // Integers step at least 1.
    CHECK(number_step(integer_rule(5, 5)) == 1.0);
}

TEST_CASE("stepping a number: clamped, large steps, integer type kept") {
    const DeviceControl spindle = control(integer_rule(800, 3000), std::int64_t{1500});
    CHECK(as<std::int64_t>(step(spindle, std::int64_t{1500}, +1, false)) == 1550);
    CHECK(as<std::int64_t>(step(spindle, std::int64_t{1500}, -1, true)) == 1000);
    CHECK(as<std::int64_t>(step(spindle, std::int64_t{2990}, +1, false)) == 3000);
    CHECK(as<std::int64_t>(step(spindle, std::int64_t{850}, -1, true)) == 800);

    const DeviceControl nozzle = control(number_rule(0, 280), 205.5);
    CHECK(as<double>(step(nozzle, 205.5, +1, false)) == doctest::Approx(210.5));
    // A reported integer on a number rule steps as a number.
    CHECK(as<double>(step(nozzle, std::int64_t{200}, -1, false)) == doctest::Approx(195.0));

    const DeviceControl fine = control(number_rule(0, 1), 0.1);
    // Rounded to the step's precision: no 0.12000000000000001.
    CHECK(as<double>(step(fine, 0.1, +1, false)) == 0.12);
}

TEST_CASE("stepping toggles and choices") {
    const DeviceControl coolant = control(bool_rule(), true);
    CHECK(as<bool>(step(coolant, true, +1, false)) == false);
    CHECK(as<bool>(step(coolant, false, -1, true)) == true);

    const DeviceControl mode = control(enum_rule(), std::string("auto"));
    CHECK(as<std::string>(step(mode, std::string("auto"), +1, false)) == "manual");
    CHECK(as<std::string>(step(mode, std::string("auto"), -1, false)) == "maintenance"); // Wraps.
    CHECK(as<std::string>(step(mode, std::string("maintenance"), +1, false)) == "auto");
    // A value that is not in the list starts from the first choice.
    CHECK(as<std::string>(step(mode, std::string("legacy"), +1, false)) == "auto");

    ControlRule text;
    CHECK_FALSE(step(control(text, std::string("x")), std::string("x"), +1, false));
}

TEST_CASE("a draft starts from desired, then reported, then a default (spec 10.3)") {
    CHECK(as<std::int64_t>(draft_base(
              control(integer_rule(800, 3000), std::int64_t{1500}, FieldValue{std::int64_t{1800}}))) == 1800);
    CHECK(as<std::int64_t>(draft_base(control(integer_rule(800, 3000), std::int64_t{1500}))) == 1500);
    CHECK(as<std::int64_t>(draft_base(control(integer_rule(800, 3000), std::nullopt))) == 800);
    CHECK(as<double>(draft_base(control(number_rule(0, 280), std::nullopt))) == 0.0);
    CHECK(as<bool>(draft_base(control(bool_rule(), std::nullopt))) == false);
    CHECK(as<std::string>(draft_base(control(enum_rule(), std::nullopt))) == "auto");
}

TEST_CASE("values are formatted with their unit") {
    CHECK(format_value(true, "") == "Yes");
    CHECK(format_value(false, "") == "No");
    CHECK(format_value(std::int64_t{1500}, "rpm") == "1500 rpm");
    CHECK(format_value(205.5, "C") == "205.5 C");
    CHECK(format_value(std::string("auto"), "") == "auto");
    CHECK(same_value(std::int64_t{2}, 2.0));
    CHECK_FALSE(same_value(true, std::int64_t{1}));
    CHECK(same_value(std::string("a"), std::string("a")));
}

TEST_CASE("labels drop a trailing unit word (D-119)") {
    CHECK(control_label("spindle_speed_setpoint_rpm", "rpm") == "Spindle speed setpoint");
    CHECK(control_label("feed_override_pct", "%") == "Feed override");
    CHECK(control_label("nozzle_temp_c", "C") == "Nozzle temp");
    CHECK(control_label("coolant_on", "") == "Coolant on");
    CHECK(control_label("rpm", "rpm") == "Rpm"); // Never empty.
    CHECK(control_label("torque_nm", "") == "Torque nm");
}

TEST_CASE("alarm fields: key contains alarm and the value is set (D-119)") {
    CHECK(is_alarm("alarm_code", std::string("TWF")));
    CHECK_FALSE(is_alarm("alarm_code", std::string("")));
    CHECK(is_alarm("door_alarm", true));
    CHECK_FALSE(is_alarm("door_alarm", false));
    CHECK(is_alarm("alarm_count", std::int64_t{2}));
    CHECK_FALSE(is_alarm("alarm_count", std::int64_t{0}));
    CHECK_FALSE(is_alarm("restart_interlock", true));
    CHECK(is_alarm("Alarm_Text", std::string("Tool worn")));
}
