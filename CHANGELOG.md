# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Removed

- S4T action presets (`network.s4t_actions`): twins now offer every property
  in their allowlist as a control (D-117). A configuration that still has the
  key fails at startup: delete it.
- The original `btxr` device-service protocol (`docs/api.md`) and its
  bearer-token authentication (`BEASTTAGXR_TOKEN`), together with
  `scripts/mock-service.bb --flavor btxr` and
  `config/beasttagxr.mock-btxr.json` (D-116). S4T is the only protocol;
  `docs/api.md` is kept for reference. A configuration that still sets
  `network.protocol` now fails at startup: delete the key.

### Changed

- The S4T client now follows the S4T team's Twin API reference
  (`docs/api-s4t.md`, D-110): writes send `{"properties": {...}}` and are
  reported as "Accepted: Waiting for the device"; refusals (`422`) show
  "Refused: <property> <reason>"; a device that has never reported (`409`)
  shows "Device has not reported yet"; `/health` expects `{"ok": true}`;
  `null` revisions, names and profiles are accepted; property names may have
  capitals and a leading underscore; presets are also checked against `enum`
  and `max_length`. The service's `correlation_id` is in the audit log.
- S4T markers no longer need a lookup route: map tags to board UUIDs in
  `network.s4t_markers` (D-113). The draft short-ID lookup is off unless
  `network.s4t_short_id_lookup` is true.

- The default device-service protocol is now S4T (D-106); the original one
  has since been removed (D-116).

### Added

- Controls built from each twin's `allowed` rules, replacing the action menu
  (spec 10, D-117): Left/Right pick a value (Shift: ten steps), Enter sends
  it, Delete withdraws the desired value, Escape closes the panel and discards
  picked values. Toggles flip, choices cycle, numbers step by a fiftieth of
  their range. Up to six controls are visible and the list scrolls; the
  highlighted one has a hint line with its description and range. Unsent
  values are shown in brackets in their own colour.
- While a picked value is unsent, the selection stays on its tag and the
  ring shows a padlock (spec 8.6, D-118).
- Sensor fields leave out the controls, put alarms and invalid values first
  in the warning colour, use two columns past eight fields, and summarize
  more than 24 as "+N more" (D-119).
- Mock twin "machining-cell" (tag 9) with eleven controls and 30 sensors in
  alarm; cnc-mill-01 reports the full `cnc_mill` telemetry.

- S4T clear presets: `{"clear": "<property>"}` withdraws a desired value with
  `DELETE /twin/{uuid}/desired/{property}` (D-111).
- While the selected twin has a pending value, the HUD polls it every
  `network.s4t_poll_interval_ms` (default 2 s) until it settles (D-114).
- S4T backend support, now the default protocol (`network.protocol`,
  `docs/api-s4t.md`, D-106 to D-109):
  - Keystone password login with `BEASTTAGXR_USERNAME` and
    `BEASTTAGXR_PASSWORD`, automatic renewal before expiry and after a `401`,
    and a "Logging in..." indicator. Wrong credentials stop requests as before.
  - Markers resolve through `GET /twin/by-short-id/{site_id}/{tag_id}`; twins
    show reported values, `reported -> desired` while pending, and a ring
    color from the property states.
  - Actions are presets per twin profile (`network.s4t_actions`) that set
    desired values with `POST /twin/{uuid}/desired`.
  - New keys `network.protocol`, `network.auth_url`, `network.keystone.*` and
    `network.s4t_actions`.
- Mock service flavors (D-105): `scripts/mock-service.bb` now imitates the
  S4T backend by default (Keystone login on port 5001, Twin API on port 8892,
  data in `scripts/mock-s4t-data.json`). The previous API is available with
  `--flavor btxr` and `config/beasttagxr.mock-btxr.json`.
- `hud.fallback_font`: a font for glyphs the main font lacks. By default
  DejaVu Sans is used when installed; `"none"` disables the fallback (D-104).
- Phase 3 mock actions (specification section 22.3):
  - Live panels show up to four actions. Up/Down (or Tab/Shift+Tab) move the
    highlight and Enter invokes the highlighted action. Commands have an
    amber bar and a `!` mark, and disabled actions are dimmed with their
    reason. Dwell never invokes an action.
  - `POST /action-invocations` with a UUIDv7 `client_request_id` and the
    action's `expected_device_version`. One invocation per device can be
    pending at a time.
  - Outcomes on the action row and in a notification naming the device:
    `Sending...`, `Accepted`/`Done` with the new state, `Failed` with the
    server message, or `Unknown outcome` after a timeout. Enter on the same
    action then retries with the identical request, which the service answers
    with its recorded result.
  - The device is refreshed after every action outcome.
  - Audit log records `action_requested` and `action_completed` with the
    fields of specification section 19.2, including the JWT subject.
  - The mock service runs actions: version binding, a 10-minute idempotency
    store, and per-action effects, delays and errors in
    `scripts/mock-service-data.json`, which gains demo actions.
- Demonstration camera feed for screen sharing: `V` toggles a greyscale
  camera image behind the HUD, drawn through the mapping so rings sit on
  the tags. It is off by default; `hud.camera_feed` or `--camera-feed`
  starts with it on, and `hud.camera_feed_brightness` (default 0.8) sets
  its brightness. The feed is hidden when camera frames stop arriving.
- HUD orientation and status aids:
  - A status dot at the top left of the safe area. It pulses while camera
    frames are being processed, and its color shows the device service state:
    gray unknown, green reachable, amber unreachable or no token, red token
    rejected.
  - `GET /health` probe (docs/api.md 10, also served by the mock service),
    sent at startup and every `network.health_interval_ms` (default 10 s).
    An invalid token is now reported at startup, before any tag is seen.
  - A faint crosshair at the mapped camera-frame center, the point that
    selection measures from (`hud.show_center_marker`).
  - Corner brackets marking the safe area in the normal HUD
    (`hud.show_safe_area`).
  - HUD-area calibration: `Tab` switches calibration between the mapping and
    the safe area; arrows move the area and Shift+arrows resize it.
- Phase 2 REST integration (specification section 22.2):
  - Formal device service API: `docs/api.md` (normative) and
    `docs/openapi.yaml`, covering marker resolution, device lookup, the
    phase 3 action endpoint, limits, errors and client behaviour.
  - Bearer authentication with the JWT from `BEASTTAGXR_TOKEN`. Non-sensitive
    claims (subject, issuer, audience, expiry) are logged for diagnostics; the
    token itself never is. Without a token the HUD runs unauthenticated, and a
    `401` hides all device data and asks for a restart.
  - Marker resolution and device lookup over HTTPS (cpr, built from the
    pinned `subprojects/cpr.wrap` 1.14.2 when not installed) on a network
    worker thread with a bounded queue, a 3 s timeout, a 64 KiB response limit
    and no redirects.
  - Typed schema validation: whole-response rejection for structural
    violations, field-level invalidation for out-of-range or mistyped values.
  - In-memory binding and device caches, shared between markers bound to the
    same device, with automatic retry of transient failures only.
  - `Refresh` (R / F5) refetches the selected device; previous data stays
    visible while it is pending or if it fails.
  - HUD: severity-colored rings, a pulsing ring while loading, a warning ring
    when unavailable, read-only device panels with status label, fields and
    update time, an explicit unavailable panel with the reason, and a global
    authentication indicator.
  - Configuration key `network.development_mode` and command-line options
    `--base-url` and `--dev-network`. Plain HTTP and disabled certificate
    verification are accepted only in development mode for a loopback host.
  - `scripts/mock-service.bb` mock device service with scenario data
    (`scripts/mock-service-data.json`) and `config/beasttagxr.mock.json`.
  - Unit tests for the API schema, response classification, HTTPS policy,
    JWT claims, device cache and scene composition.
- Phase 1 foundational prototype (specification section 22.1):
  - Meson build (C++23) with a `hud` feature option for builds without SDL
    (core and tests only) and a `tests` feature option.
  - AprilTag found via `pkg-config` or, failing that, built from the pinned
    upstream v3.4.5 release through Meson's CMake integration
    (`subprojects/apriltag.wrap`).
  - JSON configuration with defaults < file < command-line precedence,
    validation, warnings for unknown keys, and rejection of secret-looking
    keys.
  - Command-line options `--config`, `--camera`, `--camera-size`,
    `--camera-fps`, `--site`, `--calibrate`, `--windowed`/`--fullscreen`,
    `--log-level` and `--require-auth`.
  - Diagnostic commands `--list-formats`, `--print-config`, `--version` and
    `--help`.
  - V4L2 capture of packed YUV422 (YUYV, UYVY, YVYU, VYUY): non-blocking,
    newest frame only, with mode substitution, frame-rate request,
    stall detection and fatal-error display.
  - AprilTag detection adapter (`tag36h11`, `tag25h9`, `tag16h5`,
    `tagStandard41h12`) with a configurable detection region, decision-margin
    and Hamming filtering, and throttled logging of low-confidence
    detections.
  - Marker tracking: 2-of-3 temporal confirmation, smoothed centers,
    expiry, a lost grace period for the selected marker, and a capacity of
    five markers ranked by distance from center and decision margin.
  - Center-target selection with a one-second challenger delay, a 10 %
    improvement threshold, one-second dwell, and lost/restore behaviour.
  - Camera-to-HUD mapping with safe area, uniform scale, offset and
    horizontal flip, plus off-screen boundary arrows.
  - Interactive calibration mode: dimmed camera preview drawn through the
    mapping, keyboard adjustment, and a JSON mapping fragment printed to
    stdout on accept.
  - SDL3 borderless fullscreen window with an OpenGL 3.3 core renderer and
    SDL_ttf text. Draws rings, dwell arc, leader line, a top-center panel,
    notifications and global status in the specified order.
  - Input abstraction (`InputAction`, `CalibrationAction`, `InputAdapter`)
    with a fixed-binding keyboard adapter.
  - JSON Lines structured logging to stderr.
  - doctest unit tests for marker identity, confirmation, expiry, center
    scoring, hysteresis, dwell, mapping, off-screen arrows, calibration,
    keyboard bindings, text sanitizing, config parsing and precedence.
- `scripts/make-tag-sheet.bb`: generates a printable A4 PDF of AprilTag
  markers at an exact physical size, with labels, cut guides and a 100 mm
  scale bar.
- Documentation: README, configuration, calibration, demo checklist,
  architecture overview, decision log and `AGENTS.md`.
- `.clang-format` and `.clang-tidy` configuration.

### Changed

- HUD text is no longer limited to Latin: any symbol the HUD font can draw is
  shown, for example ✓ and ☕ in formatted values. Invisible, directional and
  combining characters are still shown as `?` (D-104).
- Phase 4 (glasses buttons) is dropped: the VITURE Beast's buttons report
  nothing to the host, so input stays keyboard only. Spec 9.3 and 22.4 are
  amended (D-096).
- The panel no longer shows phase 1 diagnostics (center distance, decision
  margin, camera position); it shows device data or the unavailable reason.
- `network.maximum_response_bytes` is limited to 65536 and
  `network.request_timeout_ms` to 30000.

[Unreleased]: https://example.invalid/beast-tag-xr/compare/e5e957f...HEAD
