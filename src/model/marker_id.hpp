#pragma once

#include <compare>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

namespace btxr {

// Scoped marker identity: site-id / tag-family / tag-id (spec 2.3).
struct MarkerId {
    std::string site_id;
    std::string family;
    int tag_id = 0;

    // "building-a / tag36h11 / 125"
    std::string to_string() const;

    friend bool operator==(const MarkerId&, const MarkerId&) = default;
    friend auto operator<=>(const MarkerId&, const MarkerId&) = default;
};

struct MarkerIdHash {
    std::size_t operator()(const MarkerId& id) const noexcept;
};

// Site ids and family names are later used as URL path segments, so they are
// restricted to [A-Za-z0-9._-]{1,64}.
bool is_valid_scope_token(std::string_view token);

std::expected<MarkerId, std::string> make_marker_id(std::string_view site_id,
                                                    std::string_view family,
                                                    int tag_id);

} // namespace btxr
