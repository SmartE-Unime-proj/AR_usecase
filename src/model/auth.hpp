#pragma once

// Outcome of a Keystone password login (docs/api-s4t.md 2). The token itself
// never leaves the network worker; this carries only what may be logged.

#include <cstdint>
#include <string>
#include <vector>

namespace btxr {

struct LoginResult {
    std::string user_name;
    std::string project_id;
    std::vector<std::string> roles;
    // expires_at - issued_at, so the client does not depend on the server clock.
    std::int64_t lifetime_s = 0;
    std::string expires_at; // RFC 3339, as received; for the log.
};

} // namespace btxr
