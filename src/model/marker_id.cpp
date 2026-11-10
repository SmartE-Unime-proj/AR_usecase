#include "model/marker_id.hpp"

#include <functional>

namespace btxr {

std::string MarkerId::to_string() const {
    return site_id + " / " + family + " / " + std::to_string(tag_id);
}

std::size_t MarkerIdHash::operator()(const MarkerId& id) const noexcept {
    std::size_t h = std::hash<std::string>{}(id.site_id);
    auto mix = [&h](std::size_t v) { h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); };
    mix(std::hash<std::string>{}(id.family));
    mix(std::hash<int>{}(id.tag_id));
    return h;
}

bool is_valid_scope_token(std::string_view token) {
    if (token.empty() || token.size() > 64) {
        return false;
    }
    for (char c : token) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::expected<MarkerId, std::string> make_marker_id(std::string_view site_id,
                                                    std::string_view family,
                                                    int tag_id) {
    if (!is_valid_scope_token(site_id)) {
        return std::unexpected("invalid site id '" + std::string(site_id) + "'");
    }
    if (!is_valid_scope_token(family)) {
        return std::unexpected("invalid tag family '" + std::string(family) + "'");
    }
    if (tag_id < 0) {
        return std::unexpected("tag id must be non-negative");
    }
    return MarkerId{std::string(site_id), std::string(family), tag_id};
}

} // namespace btxr
