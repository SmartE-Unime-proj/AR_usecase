#include "network/endpoint.hpp"

#include <doctest/doctest.h>

using namespace btxr;

TEST_CASE("base URL parsing") {
    auto e = parse_base_url("https://devices.example.org:8443/api/v1/");
    REQUIRE(e);
    CHECK(e->scheme == "https");
    CHECK(e->host == "devices.example.org");
    CHECK(e->port == 8443);
    CHECK(e->base_path == "/api/v1");
    CHECK_FALSE(e->loopback);
    CHECK(e->url("/devices/d1") == "https://devices.example.org:8443/api/v1/devices/d1");

    auto plain = parse_base_url("HTTP://localhost");
    REQUIRE(plain);
    CHECK(plain->scheme == "http");
    CHECK(plain->loopback);
    CHECK(plain->url("/x") == "http://localhost/x");

    auto v6 = parse_base_url("http://[::1]:8765");
    REQUIRE(v6);
    CHECK(v6->host == "[::1]");
    CHECK(v6->loopback);
    CHECK(v6->url("/x") == "http://[::1]:8765/x");
}

TEST_CASE("base URL rejects unsupported forms") {
    CHECK_FALSE(parse_base_url(""));
    CHECK_FALSE(parse_base_url("devices.example.org"));
    CHECK_FALSE(parse_base_url("ftp://devices.example.org"));
    CHECK_FALSE(parse_base_url("https://"));
    CHECK_FALSE(parse_base_url("https://user:pw@devices.example.org"));
    CHECK_FALSE(parse_base_url("https://devices.example.org/api?x=1"));
    CHECK_FALSE(parse_base_url("https://devices.example.org/#frag"));
    CHECK_FALSE(parse_base_url("https://devices.example.org:0"));
    CHECK_FALSE(parse_base_url("https://devices.example.org:70000"));
    CHECK_FALSE(parse_base_url("https://devices.example.org:80a"));
    CHECK_FALSE(parse_base_url("https://dev ices.example.org"));
    CHECK_FALSE(parse_base_url("https://devices.example.org/a b"));
}

TEST_CASE("loopback hosts") {
    CHECK(is_loopback_host("localhost"));
    CHECK(is_loopback_host("LocalHost"));
    CHECK(is_loopback_host("127.0.0.1"));
    CHECK(is_loopback_host("127.10.20.30"));
    CHECK(is_loopback_host("[::1]"));
    CHECK_FALSE(is_loopback_host("127.0.0.256"));
    CHECK_FALSE(is_loopback_host("128.0.0.1"));
    CHECK_FALSE(is_loopback_host("localhost.example.org"));
    CHECK_FALSE(is_loopback_host("127.0.0.1.nip.io"));
    CHECK_FALSE(is_loopback_host("[::2]"));
}

TEST_CASE("transport policy: HTTPS is mandatory outside loopback development") {
    NetworkConfig n;
    CHECK(check_transport_policy(n)); // Default https://example.invalid

    n.base_url = "http://devices.example.org";
    CHECK_FALSE(check_transport_policy(n));
    n.development_mode = true;
    CHECK_FALSE(check_transport_policy(n)); // Not loopback.

    n.base_url = "http://127.0.0.1:8765";
    CHECK(check_transport_policy(n));
    n.development_mode = false;
    CHECK_FALSE(check_transport_policy(n));
}

TEST_CASE("transport policy: certificate verification may be disabled only for loopback development") {
    NetworkConfig n;
    n.base_url = "https://devices.example.org";
    n.verify_certificate = false;
    CHECK_FALSE(check_transport_policy(n));
    n.development_mode = true;
    CHECK_FALSE(check_transport_policy(n));
    n.base_url = "https://localhost:8443";
    CHECK(check_transport_policy(n));
}

TEST_CASE("transport policy: redirects are never allowed") {
    NetworkConfig n;
    n.allow_redirects = true;
    CHECK_FALSE(check_transport_policy(n));
}
