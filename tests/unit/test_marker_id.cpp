#include "model/marker_id.hpp"

#include <doctest/doctest.h>

#include <unordered_set>

using namespace btxr;

TEST_CASE("scoped marker identity formatting and equality") {
    auto id = make_marker_id("building-a", "tag36h11", 125);
    REQUIRE(id.has_value());
    CHECK(id->to_string() == "building-a / tag36h11 / 125");

    MarkerId same{"building-a", "tag36h11", 125};
    MarkerId other_site{"building-b", "tag36h11", 125};
    MarkerId other_family{"building-a", "tag25h9", 125};
    MarkerId other_tag{"building-a", "tag36h11", 126};
    CHECK(*id == same);
    CHECK(*id != other_site);
    CHECK(*id != other_family);
    CHECK(*id != other_tag);
    CHECK(*id < other_tag);
}

TEST_CASE("scoped marker identity hashing distinguishes every component") {
    std::unordered_set<MarkerId, MarkerIdHash> set;
    set.insert({"a", "tag36h11", 1});
    set.insert({"a", "tag36h11", 1});
    set.insert({"b", "tag36h11", 1});
    set.insert({"a", "tag25h9", 1});
    set.insert({"a", "tag36h11", 2});
    CHECK(set.size() == 4);
}

TEST_CASE("scoped marker identity validation") {
    CHECK_FALSE(make_marker_id("", "tag36h11", 1).has_value());
    CHECK_FALSE(make_marker_id("site/../x", "tag36h11", 1).has_value());
    CHECK_FALSE(make_marker_id("site a", "tag36h11", 1).has_value());
    CHECK_FALSE(make_marker_id("site", "tag36h11", -1).has_value());
    CHECK_FALSE(make_marker_id(std::string(65, 'a'), "tag36h11", 1).has_value());
    CHECK(make_marker_id(std::string(64, 'a'), "tag36h11", 0).has_value());
    CHECK(make_marker_id("Site_1.x-y", "tagStandard41h12", 7).has_value());
}
