#pragma once

// Requests and response validation for the S4T backend: Keystone login and
// the Twin API (docs/api-s4t.md, D-106). Twins are mapped onto the existing
// Device model so the HUD stays protocol-agnostic. nlohmann/json stays inside
// s4t_schema.cpp.

#include "config/config.hpp"
#include "model/action.hpp"
#include "model/auth.hpp"
#include "model/device.hpp"
#include "model/marker_id.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace btxr {

using S4tActionProfiles = std::map<std::string, std::vector<S4tActionPreset>>;

// Keystone password credentials. The user name and password come from the
// environment (spec 12.1); the rest from network.keystone.
struct KeystoneCredentials {
    std::string user_name;
    std::string password;
    std::string user_domain = "Default";
    std::string project;
    std::string project_domain = "Default";
};

// Lowercase canonical UUID, as the Twin API uses for boards.
bool is_lowercase_uuid(std::string_view s);

// Seconds since the Unix epoch, or nothing if `s` is not RFC 3339.
std::optional<std::int64_t> rfc3339_to_unix(std::string_view s);

// Paths. The Twin API paths are relative to network.base_url, the login path
// to network.auth_url (which includes /v3).
std::string s4t_short_id_path(const MarkerId& marker); // /twin/by-short-id/{site_id}/{tag_id}
std::string s4t_status_path(std::string_view uuid);    // /twin/{uuid}/status
std::string s4t_desired_path(std::string_view uuid);   // /twin/{uuid}/desired
std::string s4t_health_path();                         // /health
std::string keystone_tokens_path();                    // /auth/tokens

// The password-method login body with a project scope. It contains the
// password: never log it.
std::string serialize_keystone_login(const KeystoneCredentials& credentials);

// The flat `POST /twin/{uuid}/desired` body (draft, docs/api-s4t.md 6).
std::string serialize_desired(const std::vector<std::pair<std::string, FieldValue>>& values);

// `{"short_id", "room", "uuid", "name"}`; short_id and room must echo the request.
std::expected<MarkerBinding, std::string> parse_s4t_short_id(std::string_view body,
                                                             const MarkerId& requested);

// `GET /twin/{uuid}/status` as a Device: revision becomes the version, the
// property states give the status, reported values the fields, and the
// presets for the twin's profile its actions.
std::expected<Device, std::string> parse_twin_status(std::string_view body, std::string_view requested_uuid,
                                                     const S4tActionProfiles& presets);

// `{"status": "ok"}` (draft).
std::expected<ServiceHealth, std::string> parse_s4t_health(std::string_view body);

// The body of a 201 from `POST /v3/auth/tokens`.
std::expected<LoginResult, std::string> parse_keystone_login(std::string_view body);

// `POST /twin/{uuid}/desired` answers with the status body (draft).
std::expected<ActionResult, std::string> parse_desired_result(std::string_view body,
                                                              const ActionInvocation& requested);

// The message of a Twin API error (`{"error": "..."}`) or a Keystone error
// (`{"error": {"code", "title", "message"}}`), truncated to 256 code points.
std::optional<std::string> parse_s4t_error(std::string_view body);

} // namespace btxr
