#include "actions/action_menu.hpp"

#include <doctest/doctest.h>

#include <vector>

using namespace btxr;

namespace {

std::vector<DeviceAction> actions(std::initializer_list<const char*> ids) {
    std::vector<DeviceAction> out;
    for (const char* id : ids) {
        DeviceAction a;
        a.action_instance_id = id;
        out.push_back(a);
    }
    return out;
}

} // namespace

TEST_CASE("menu: nothing is highlighted without actions") {
    ActionMenu menu;
    CHECK_FALSE(menu.highlighted());
    menu.sync("d1", actions({}));
    CHECK_FALSE(menu.highlighted());
    menu.next();
    menu.previous();
    CHECK_FALSE(menu.highlighted());
}

TEST_CASE("menu: starts at the first action and wraps in both directions") {
    ActionMenu menu;
    const auto list = actions({"a", "b", "c"});
    menu.sync("d1", list);
    CHECK(menu.highlighted() == 0);
    menu.next();
    CHECK(menu.highlighted() == 1);
    menu.next();
    menu.next();
    CHECK(menu.highlighted() == 0);
    menu.previous();
    CHECK(menu.highlighted() == 2);
}

TEST_CASE("menu: a refresh keeps the highlighted action by instance id") {
    ActionMenu menu;
    menu.sync("d1", actions({"a", "b", "c"}));
    menu.next(); // b
    menu.sync("d1", actions({"x", "a", "b"}));
    CHECK(menu.highlighted() == 2);
}

TEST_CASE("menu: a vanished action clamps the highlight") {
    ActionMenu menu;
    menu.sync("d1", actions({"a", "b", "c"}));
    menu.previous(); // c
    menu.sync("d1", actions({"a", "b"}));
    CHECK(menu.highlighted() == 1);
    menu.sync("d1", actions({}));
    CHECK_FALSE(menu.highlighted());
}

TEST_CASE("menu: another device or a reset starts at the first action") {
    ActionMenu menu;
    menu.sync("d1", actions({"a", "b"}));
    menu.next();
    menu.sync("d2", actions({"a", "b"}));
    CHECK(menu.highlighted() == 0);

    menu.next();
    menu.reset();
    CHECK_FALSE(menu.highlighted());
    menu.sync("d2", actions({"a", "b"}));
    CHECK(menu.highlighted() == 0);
}
