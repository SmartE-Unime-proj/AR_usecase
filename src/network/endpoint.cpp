#include "network/endpoint.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace btxr {
namespace {

std::string lowercase(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return std::tolower(c); });
    return out;
}

bool is_host_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-';
}

bool is_path_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' || c == '~' ||
           c == '/';
}

std::optional<int> parse_octet(std::string_view s) {
    int v = -1;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || s.size() > 3 || ec != std::errc{} || ptr != s.data() + s.size() || v > 255) {
        return std::nullopt;
    }
    return v;
}

} // namespace

std::string Endpoint::url(std::string_view path) const {
    std::string out = scheme + "://" + host;
    if (port != 0) {
        out += ":" + std::to_string(port);
    }
    out += base_path;
    out += path;
    return out;
}

bool is_loopback_host(std::string_view host) {
    if (lowercase(host) == "localhost" || host == "[::1]") {
        return true;
    }
    // Dotted-quad 127.0.0.0/8.
    int parts = 0;
    int first = -1;
    std::size_t start = 0;
    while (start <= host.size()) {
        std::size_t dot = host.find('.', start);
        std::string_view part = host.substr(start, dot == std::string_view::npos ? host.npos : dot - start);
        auto octet = parse_octet(part);
        if (!octet) {
            return false;
        }
        if (parts++ == 0) {
            first = *octet;
        }
        if (dot == std::string_view::npos) {
            break;
        }
        start = dot + 1;
    }
    return parts == 4 && first == 127;
}

std::expected<Endpoint, std::string> parse_base_url(std::string_view url) {
    auto fail = [&](std::string_view why) {
        return std::unexpected("network.base_url '" + std::string(url) + "': " + std::string(why));
    };
    const auto sep = url.find("://");
    if (sep == std::string_view::npos) {
        return fail("expected scheme://host");
    }
    Endpoint e;
    e.scheme = lowercase(url.substr(0, sep));
    if (e.scheme != "https" && e.scheme != "http") {
        return fail("scheme must be https (or http in development mode)");
    }
    std::string_view rest = url.substr(sep + 3);
    if (rest.find_first_of("?#@") != std::string_view::npos) {
        return fail("user information, queries and fragments are not allowed");
    }
    const auto slash = rest.find('/');
    std::string_view authority = rest.substr(0, slash);
    std::string_view path = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash);

    std::string_view port_text;
    if (authority.starts_with('[')) {
        const auto close = authority.find(']');
        if (close == std::string_view::npos) {
            return fail("unterminated IPv6 literal");
        }
        e.host = std::string(authority.substr(0, close + 1));
        std::string_view after = authority.substr(close + 1);
        if (!after.empty()) {
            if (!after.starts_with(':')) {
                return fail("invalid host");
            }
            port_text = after.substr(1);
        }
        const std::string_view inner = authority.substr(1, close - 1);
        if (inner.empty() || !std::ranges::all_of(inner, [](char c) {
                return std::isxdigit(static_cast<unsigned char>(c)) || c == ':' || c == '.';
            })) {
            return fail("invalid IPv6 literal");
        }
    } else {
        const auto colon = authority.find(':');
        e.host = std::string(authority.substr(0, colon));
        if (colon != std::string_view::npos) {
            port_text = authority.substr(colon + 1);
        }
        if (e.host.empty() || !std::ranges::all_of(e.host, is_host_char)) {
            return fail("invalid host");
        }
    }
    if (authority.find(':') != std::string_view::npos && !authority.starts_with('[') && port_text.empty()) {
        return fail("empty port");
    }
    if (!port_text.empty()) {
        int port = 0;
        auto [ptr, ec] = std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
        if (ec != std::errc{} || ptr != port_text.data() + port_text.size() || port < 1 || port > 65535) {
            return fail("port must be in 1..65535");
        }
        e.port = port;
    }
    if (!std::ranges::all_of(path, is_path_char)) {
        return fail("path may only contain [A-Za-z0-9._~/-]");
    }
    while (path.ends_with('/')) {
        path.remove_suffix(1);
    }
    e.base_path = std::string(path);
    e.loopback = is_loopback_host(e.host);
    return e;
}

namespace {

std::expected<Endpoint, std::string> check_url_policy(const NetworkConfig& network, std::string_view url,
                                                      std::string_view key) {
    if (network.allow_redirects) {
        return std::unexpected(std::string("network.allow_redirects is not supported"));
    }
    auto endpoint = parse_base_url(url);
    if (!endpoint) {
        return std::unexpected(std::string(key) + ": " + endpoint.error());
    }
    const bool dev_loopback = network.development_mode && endpoint->loopback;
    if (endpoint->scheme == "http" && !dev_loopback) {
        return std::unexpected(std::string(key) +
                               ": plain HTTP is allowed only with network.development_mode "
                               "and a loopback host");
    }
    if (!network.verify_certificate && !dev_loopback) {
        return std::unexpected(std::string("network.verify_certificate may be false only with "
                                           "network.development_mode and a loopback host"));
    }
    return endpoint;
}

} // namespace

std::expected<Endpoint, std::string> check_transport_policy(const NetworkConfig& network) {
    return check_url_policy(network, network.base_url, "network.base_url");
}

std::expected<Endpoint, std::string> check_auth_url_policy(const NetworkConfig& network) {
    return check_url_policy(network, network.auth_url, "network.auth_url");
}

} // namespace btxr
