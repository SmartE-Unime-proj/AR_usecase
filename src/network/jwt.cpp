#include "network/jwt.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>

namespace btxr {
namespace {

using json = nlohmann::json;

constexpr std::size_t kMaxClaim = 128;
constexpr std::size_t kMaxPayload = 8192;
constexpr std::uint8_t kInvalid = 0xFF;

std::optional<std::string> base64url_decode(std::string_view in) {
    static constexpr auto kTable = [] {
        std::array<std::uint8_t, 256> t{};
        t.fill(kInvalid);
        const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        for (int i = 0; i < 64; ++i) {
            t[static_cast<unsigned char>(alphabet[i])] = static_cast<std::uint8_t>(i);
        }
        return t;
    }();
    while (in.ends_with('=')) {
        in.remove_suffix(1);
    }
    if (in.size() % 4 == 1) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(in.size() * 3 / 4);
    std::uint32_t buffer = 0;
    int bits = 0;
    for (char c : in) {
        const std::uint8_t v = kTable[static_cast<unsigned char>(c)];
        if (v == kInvalid) {
            return std::nullopt;
        }
        buffer = (buffer << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

std::optional<std::string> string_claim(const json& payload, const char* key) {
    auto it = payload.find(key);
    if (it == payload.end() || !it->is_string()) {
        return std::nullopt;
    }
    std::string s = it->get<std::string>();
    if (s.size() > kMaxClaim) {
        s.resize(kMaxClaim);
    }
    return s;
}

std::optional<std::int64_t> time_claim(const json& payload, const char* key) {
    auto it = payload.find(key);
    if (it == payload.end() || !it->is_number_integer()) {
        return std::nullopt;
    }
    return it->get<std::int64_t>();
}

} // namespace

std::optional<JwtClaims> decode_jwt_claims(std::string_view token) {
    const auto first = token.find('.');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const auto second = token.find('.', first + 1);
    if (second == std::string_view::npos || token.find('.', second + 1) != std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view encoded = token.substr(first + 1, second - first - 1);
    if (encoded.size() > kMaxPayload) {
        return std::nullopt;
    }
    auto payload_text = base64url_decode(encoded);
    if (!payload_text) {
        return std::nullopt;
    }
    json payload = json::parse(*payload_text, nullptr, /*allow_exceptions=*/false);
    if (!payload.is_object()) {
        return std::nullopt;
    }

    JwtClaims claims;
    claims.subject = string_claim(payload, "sub");
    claims.issuer = string_claim(payload, "iss");
    if (auto aud = payload.find("aud"); aud != payload.end()) {
        if (aud->is_string()) {
            claims.audience = string_claim(payload, "aud");
        } else if (aud->is_array()) {
            std::string joined;
            for (const json& a : *aud) {
                if (a.is_string()) {
                    joined += (joined.empty() ? "" : ",") + a.get<std::string>();
                }
            }
            if (joined.size() > kMaxClaim) {
                joined.resize(kMaxClaim);
            }
            claims.audience = joined;
        }
    }
    claims.expires_at = time_claim(payload, "exp");
    claims.not_before = time_claim(payload, "nbf");
    return claims;
}

} // namespace btxr
