#pragma once

// Service base URL parsing and the HTTPS policy (spec 12.4, docs/api.md 1).

#include "config/config.hpp"

#include <expected>
#include <string>
#include <string_view>

namespace btxr {

struct Endpoint {
    std::string scheme;    // "https" or "http", lowercase.
    std::string host;      // IPv6 literals keep their brackets.
    int port = 0;          // 0: scheme default.
    std::string base_path; // Without a trailing slash; may be empty.
    bool loopback = false;

    // Base URL plus `path`, which must start with '/'.
    std::string url(std::string_view path) const;
};

// Accepts scheme://host[:port][/path] with an http or https scheme. Rejects
// user information, queries and fragments.
std::expected<Endpoint, std::string> parse_base_url(std::string_view url);

bool is_loopback_host(std::string_view host);

// Parses `network.base_url` and enforces the transport policy: plain HTTP or
// disabled certificate verification only with development mode on a loopback
// host.
std::expected<Endpoint, std::string> check_transport_policy(const NetworkConfig& network);

// The same policy for `network.auth_url`, the Keystone endpoint (s4t).
std::expected<Endpoint, std::string> check_auth_url_policy(const NetworkConfig& network);

} // namespace btxr
