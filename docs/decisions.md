# Decision Log

A lightweight, append-only record of implementation decisions that the
[specification](BeastTagXR-Specification.md) does not dictate. Entries are
never deleted. When a decision changes, add a new entry and mark the old one
`Superseded by D-NNN`.

Entry format: **ID — title** (date, status), then *Context*, *Decision* and
*Consequences*, each in a sentence or two.

Statuses: `Accepted`, `Superseded by D-NNN`, `Proposed` (awaiting the
owner's confirmation).

---

## Process and tooling

### D-001 — Functional core, imperative shell (2026-11-10, Accepted)
*Context:* The spec requires adapter boundaries (15.2) and core unit tests (20.1).
*Decision:* Domain logic (tracking, selection, mapping, calibration, config, scene composition) consists of pure functions and value-owning classes that take `now` as a parameter, and is built as the static library `btxr_core`. I/O and third-party libraries live in thin adapters. Free functions and plain structs are preferred; classes are used only for owned state or resources.
*Consequences:* Tests need no hardware or sleeping. `Application` is the only place where subsystems meet.

### D-002 — Test-first development with doctest (2026-11-10, Accepted)
*Context:* The owner chose doctest (header-light, already installed) and TDD.
*Decision:* Every core behavior change starts with a failing doctest case in `tests/unit/`. Adapters are validated with `docs/demo-checklist.md`.
*Consequences:* Core coverage stays high; hardware paths remain manual.

### D-003 — Git workflow: feature branches and Conventional Commits (2026-11-10, Accepted)
*Decision:* Work happens on feature branches, never directly on `trunk` or `main`. Commit messages follow Conventional Commits (`feat:`, `fix:`, `docs:`, `refactor:`, `test:`, `build:`, `chore:`). The owner merges.

### D-004 — Formatting and static analysis (2026-11-10, Accepted)
*Decision:* `.clang-format` is LLVM-based with 4-space indent, 110 columns and attached braces. `.clang-tidy` is a modest profile (bugprone, performance, a few modernize/readability checks), with no warnings-as-errors. Changed code must be formatted and free of new tidy warnings.

### D-005 — Dependency policy: Gentoo system packages (2026-11-10, Accepted)
*Decision:* Dependencies come from the Gentoo tree (or guru) and are found through `pkg-config`. Meson wraps are a fallback only for unpackaged libraries, and only after the owner agrees. Adding any new dependency requires asking first.

### D-006 — Documentation upkeep (2026-11-10, Accepted)
*Decision:* Every user-visible change adds an `[Unreleased]` entry to `CHANGELOG.md` (Keep a Changelog). Every non-obvious choice adds an entry here, in the same commit. Configuration changes update `docs/configuration.md`.

## Build and dependencies

### D-010 — AprilTag via pkg-config, else a pinned CMake subproject (2026-11-10, Accepted)
*Context:* AprilTag is not packaged in any configured Gentoo overlay.
*Decision:* `meson.build` first tries `pkg-config apriltag`, adding `<includedir>/apriltag` to the include path because the installed headers include each other without a prefix. Otherwise it builds `subprojects/apriltag.wrap` (v3.4.5, SHA-256 pinned) as a static library through `cmake.subproject`, with upstream `-Werror` and warnings disabled.
*Consequences:* The first `meson setup` downloads the tarball. Code always uses `#include <apriltag.h>`.

### D-011 — `hud` feature option (2026-11-10, Accepted)
*Decision:* The application target requires SDL3, SDL3_ttf and libepoxy behind the `hud` feature (`auto`). `-Dhud=disabled` builds only `btxr_core` and the tests.
*Consequences:* Core work and continuous integration do not need a graphics stack.

### D-012 — OpenGL 3.3 core loaded through libepoxy (2026-11-10, Accepted)
*Decision:* The renderer uses a 3.3 core context and two tiny shaders (vertex-colored triangles; textured quads for text and preview). Function loading uses libepoxy, which was already installed and works with both EGL (Wayland) and GLX. 4× MSAA is requested, with a fallback to none.

### D-013 — libcurl instead of cpr for HTTPS (2026-11-10, Superseded by D-014)
*Context:* Spec 17.3 lists cpr, but cpr is not packaged in `::gentoo` or `::guru`, and D-005 forbids unpackaged dependencies without the owner's consent. libcurl (which cpr wraps) is installed system-wide.
*Decision:* `src/network/http_client.cpp` uses libcurl (>= 7.85, for `CURLOPT_PROTOCOLS_STR`) directly behind the `HttpClient` pimpl. libcurl is required only for the application target, so `-Dhud=disabled` builds still need nothing beyond the core dependencies.
*Consequences:* Spec 15.2 still holds: no curl types leave the adapter. Switching to cpr later touches only `http_client.cpp` and `meson.build`. Awaiting the owner's confirmation.

### D-014 — cpr through a pinned CMake subproject (2026-11-10, Accepted)
*Context:* The owner chose cpr, as in spec 17.3, over D-013. cpr is still not packaged in `::gentoo` or `::guru`, so the owner's choice also approves a wrap under D-005.
*Decision:* `meson.build` uses an installed cpr if Meson finds one (pkg-config or CMake). Otherwise it builds `subprojects/cpr.wrap` (1.14.2, SHA-256 pinned) as a static library through `cmake.subproject`, with `CPR_USE_SYSTEM_CURL=ON` (no bundled curl download), `CPR_CURL_NOSIGNAL=ON`, tests off and warnings silenced. `HttpClient` uses a `cpr::Session` for headers, timeouts, redirects (off), TLS options (TLS 1.2 or newer, peer and host verification), a size-limited write callback and a cancellation progress callback. Hardening that cpr does not expose (`CURLOPT_PROTOCOLS_STR`, `CURLOPT_MAXFILESIZE_LARGE`, `CURLOPT_NOPROXY` for loopback, `CURLOPT_NOSIGNAL`) is set on the session's curl handle, so the app also links libcurl directly (>= 7.85).
*Consequences:* The first `meson setup` downloads the cpr tarball, as for AprilTag. No cpr or curl types leave `http_client.cpp`. Behaviour is identical to D-013; the same mock, TLS, redirect and size-limit checks were repeated against the cpr build.

## Architecture

### D-020 — Third-party types stay out of public headers (2026-11-10, Accepted)
*Decision:* SDL, V4L2, AprilTag, OpenGL and nlohmann types appear only in adapter `.cpp` files (pimpl or opaque fields). The logger writes JSON itself instead of using nlohmann.
*Consequences:* Satisfies spec 15.2. Tests and `application.cpp` compile without third-party headers.

### D-021 — Namespace and naming (2026-11-10, Accepted)
*Decision:* Code lives in namespace `btxr`. Types are `PascalCase`; functions and variables are `snake_case`; private members have a trailing `_`; constants are `kName`; enumerators are `PascalCase`.

### D-022 — Single-threaded loop paced by vsync (2026-11-10, Accepted)
*Decision:* Following spec 15.3's preferred first implementation, events, capture, synchronous detection on the newest frame, and rendering share one loop. The loop sleeps 5 ms when vsync is unavailable. Phase 2 will add a network worker thread.

### D-023 — Toolkit-free `Scene` (2026-11-10, Accepted)
*Decision:* `build_scene()` (core) produces a plain `Scene` in normalized HUD coordinates. `Renderer` only turns it into pixels.
*Consequences:* Composition rules can be unit-tested. The renderer has no domain knowledge.

### D-024 — Keyboard adapter receives toolkit-free `KeyPress` values (2026-11-10, Accepted)
*Decision:* `HudWindow` maps SDL keycodes to a small `Key` enum. The pure `translate_key(press, mode)` holds the fixed bindings. The adapter is told the active mode because arrow keys mean different things in HUD and calibration modes.

### D-025 — One network worker thread with a bounded queue (2026-11-10, Accepted)
*Context:* Spec 15.3–15.4 require asynchronous HTTP with a bounded queue and immutable results.
*Decision:* `NetworkWorker` owns one thread and one reused HTTP session (`cpr::Session`). It takes `ApiRequest`s from a FIFO of at most 16 entries, performs them one at a time, classifies and parses the response on the worker thread (`interpret_response`), and publishes `ApiResult` values tagged with the request id. The main loop collects results once per iteration and does all logging. A full queue is reported back as a transient `QueueFull` failure. On shutdown, a progress callback aborts the transfer in flight.
*Consequences:* No shared mutable domain state between threads. Requests are serialized, so a dead service delays later lookups by up to the timeout each; this is acceptable for at most five markers.

### D-026 — Device cache and request policy in the core (2026-11-10, Accepted)
*Decision:* `DeviceDirectory` (core, pure, time injected) owns the binding cache (by `MarkerId`), the device cache (by `device_id`) and the authentication state. It decides which requests to issue and applies results. A result is applied only if its request id matches the entry's pending request; anything else is ignored as stale. `build_scene()` receives a `DeviceView` per confirmed marker.
*Consequences:* Request policy, sharing, retries and authentication loss are unit-tested without threads or sockets.

## Capture

### D-030 — Luma-only extraction from packed YUV422 (2026-11-10, Accepted)
*Decision:* YUYV, UYVY, YVYU and VYUY are accepted (preferred in that order). Only the Y plane is copied into a tightly packed `GrayFrame`, which AprilTag and the calibration preview need.

### D-031 — Mode negotiation (2026-11-10, Accepted)
*Decision:* Use the exact requested size if any YUV422 layout offers it; otherwise pass the request to a stepwise driver; otherwise use the discrete mode with the closest area, preferring the larger one on ties. The frame rate is requested with `VIDIOC_S_PARM` on a best-effort basis. A substitution is logged as `camera_size_substituted`.

### D-032 — Camera failure timing (2026-11-10, Accepted)
*Decision:* A capture error, or 5 s without a frame, is fatal. The error is displayed for 3 s, then the process exits with status 1. A "Waiting for camera frames" status appears after 1 s without frames. Each poll drains at most 16 buffers, so a device that keeps returning `EIO` cannot stall the loop.

## Detection and tracking

### D-040 — Confidence filtering in the application layer (2026-11-10, Accepted)
*Decision:* The detector adapter returns everything AprilTag decodes (bit correction is limited to `clamp(maximum_hamming, 0, 2)`). `Application` rejects detections below `minimum_decision_margin` or above `maximum_hamming`, and logs `low_confidence_detection` at most once per second per tag.
*Consequences:* Rejected detections are visible in the logs without flooding them.

### D-041 — Definition of "present" and "lost" (2026-11-10, Accepted)
*Context:* The spec says "no longer detected" without defining a threshold.
*Decision:* A track is *present* while it has at least one hit in the last `confirmation_window` processed frames. A selected track that is not present is *lost*. This avoids flicker from 2-of-3 confirmation.

### D-042 — The tracker owns grace timing (2026-11-10, Accepted)
*Decision:* The selected identity is passed to the tracker with `set_retained()`. That track expires after `lost_grace_ms` instead of `track_expiry_ms`. The selection treats its marker's disappearance from the candidates as the end of the grace period.
*Consequences:* There is one source of truth for timeouts. A marker returning within the grace period keeps its confirmed track, so it does not need to be confirmed again.

### D-043 — Capacity ranking (2026-11-10, Accepted)
*Context:* Fixed distance buckets split near-equal distances at bucket edges (a failing test showed this).
*Decision:* The retained track is ranked first. The others are picked greedily: the nearest to center, unless another track within 0.02 normalized distance has a higher decision margin. Tracks past the limit are displaced (unconfirmed) but keep tracking. `capacity_exceeded` is logged once per episode.

### D-044 — One observation per identity per frame (2026-11-10, Accepted)
*Decision:* If a frame contains duplicate detections of the same identity, the one with the highest decision margin is kept.

### D-045 — Detector defaults (2026-11-10, Accepted)
*Decision:* `quad_decimate` is 2.0, `threads` 2, `decode_sharpening` 0.25 and `refine_edges` true. The minimum margin (20) and maximum Hamming distance (1) mirror the spec's example. These AprilTag tuning keys are configuration extensions.

## Selection and input

### D-050 — Selection details (2026-11-10, Accepted)
*Decision:* A challenger must be both the best present candidate *and* at least 10 % closer, continuously, for `switch_delay`. Ties in distance are broken by `MarkerId` order. When a lost marker returns, dwell restarts if the panel was closed; an open panel stays open. Back closes the panel and restarts dwell.

### D-051 — Extra key bindings and auto-repeat (2026-11-10, Accepted)
*Decision:* `C` emits `EnterCalibration` and `Q` emits `ExitApplication`; the spec does not bind these. Auto-repeat is honored only for the calibration offset and scale keys, so a held Enter or Escape fires once.

### D-052 — Phase 1 actions without targets (2026-11-10, Superseded by D-053)
*Decision:* `NextItem`, `PreviousItem`, `Activate` and `Refresh` are accepted but do nothing (logged at debug) until phases 2 and 3.

### D-053 — Refresh in phase 2 (2026-11-10, Superseded by D-100)
*Decision:* `Refresh` acts on the selected marker, whether or not its panel is open. It fetches the device again or, if the binding failed, resolves the binding again. A transient notification confirms it. `NextItem`, `PreviousItem` and `Activate` still do nothing until phase 3.

### D-096 — Glasses buttons dropped as an input source (2026-11-18, Accepted)
*Context:* Phase 4 (spec 9.3, 22.4) planned to map the VITURE Beast's buttons to `InputEvent`s. We tested this with the Beast on firmware `20.0.01.024_20260521`:
- **HID.** The glasses (`35ca:1201`, interface 5) and the microphone (`35ca:1102`, interfaces 3 and 4) expose only vendor-defined HID reports (usage page `0xFF00`, or Consumer page usage `0x00`, as 64-byte blobs). The kernel therefore creates no `/dev/input/event*` node for them. Reading `/dev/hidraw1`–`3` and running `usbhid-dump` showed nothing while buttons were pressed. The only related evdev node belongs to the UVC camera (`0c45:6368`) and declares only `KEY_CAMERA`.
- **Vendor SDK.** VITURE's SDK 2.4.2 (`libglasses`) documents state callbacks for changes made with the buttons (brightness, volume, display mode, wear status and others). No callback fired, in native or bypass mode, with or without the IMU stream open. The SDK's debug log showed no device-initiated message at all after start-up.
- **Polling.** Only polling the SDK getters showed the button-driven changes (brightness, volume, wear status). Turning those into input would use a side effect as a signal: each press really changes brightness or volume, the volume buttons stop at their limits, and the delay depends on the polling interval.
*Decision:* The owner decided not to use the glasses' buttons as an input source. Spec 9.3 and 22.4 are amended accordingly, and the keyboard stays the only input. The `InputAdapter` interface stays, because the keyboard implements it and any later input source would plug in there. The SDK is not added as a dependency.
*Consequences:* There is no phase 4. The tools used for these tests (`scripts/install-viture-sdk.bb`, the optional `viture_sdk` Meson option and `tools/viture_probe.cpp`) are kept unmerged on branch `build/viture-sdk` (commit `566beac`), so the tests can be repeated after a firmware or SDK update. Reopening the question needs a new decision.

## Mapping, calibration and HUD

### D-060 — Calibration steps and reset semantics (2026-11-10, Accepted)
*Decision:* The offset step is 0.005 and the scale step 0.01, with values quantized to the step. Scale is clamped to 0.1–5. Reset returns scale, offset and flip to identity and keeps the safe area. Cancel restores the mapping from before calibration started. Accept prints a `{"mapping": …}` fragment to stdout, while logs go to stderr.

### D-061 — Calibration preview drawn through the mapping (2026-11-10, Accepted)
*Decision:* The dimmed luma preview of the ROI is drawn into the HUD rectangle that the current mapping assigns to the ROI, mirrored when `flip_x` is on.
*Consequences:* With correct calibration, a ring sits on the tag in the preview. Through the glasses, the user aligns rings with the real tags instead.

### D-062 — Resolution-independent sizing (2026-11-10, Accepted)
*Decision:* One UI unit is `window_height / 1000 * ui_scale`. Fonts are resized whenever the window height changes, because the user moves the window to the VITURE output after startup.

### D-063 — Phase 1 panel content (2026-11-10, Superseded by D-065)
*Decision:* With no device service, every mark uses the `unknown` (gray) severity. After dwell, the panel shows "Tag N", the scoped identity, the status "No device data" or "LOST", the center distance, the decision margin, the camera position, and the footer "Device service not connected (phase 1)". Lost marks use a dashed ring and a "LOST" label in amber.

### D-064 — HUD text repertoire (2026-11-10, Superseded by D-104)
*Decision:* Text is sanitized to printable ASCII plus U+00A0–U+017F. Invalid UTF-8, control characters and other code points become `?`. Text is truncated with `...` (at 200 code points in the renderer).

### D-065 — Phase 2 marks and panel (2026-11-10, Accepted)
*Context:* Spec 5.8 names the states but leaves their exact rendering open.
*Decision:* A live mark uses its severity color. A loading mark is neutral gray and pulses between 35 % and 100 % opacity every 1.2 s. An unavailable mark is neutral gray with an amber `!` in its center. Lost marks keep the phase 1 dashed ring and `LOST` label. A panel opens only for live or unavailable markers. A loading marker keeps `panel_open` set, so its panel appears as soon as data arrives, without another dwell. Without a token, or after a `401`, no panel opens, and a persistent indicator at the top right of the safe area explains what to do. The live panel shows the name (or `Tag N`), the scoped identity plus the device id, the status label in the severity color (`LOST  -  label` when lost), the fields (invalid ones as an amber `Invalid`), and a footer with the update time and `Refreshing...`. The unavailable panel shows `Unavailable` and the reason. The panel widens to fit its text, up to 90 % of the display, and puts a field's value on its own line if the row still does not fit.
*Consequences:* Phase 1 diagnostic rows (center distance, margin, camera position) are gone from the panel; calibration mode still shows them.

### D-066 — Status dot: liveness and service state (2026-11-12, Accepted)
*Context:* With no tag in view the HUD was blank, so a running pipeline could not be told apart from a stalled one, and service reachability was only visible after a lookup failed.
*Decision:* A small disc at the top-left corner of the safe area, before the diagnostics lines, in both modes. It pulses between 35 % and 100 % opacity once per second while a camera frame has been processed within the last second, and holds at 35 % otherwise. Its color shows the service state from the health probe (D-094): gray = unknown (no answer yet, or the last success is stale), green = reachable, amber = unreachable or no token, red = token rejected. The existing text indicators (no token, rejection, waiting for frames) stay, because color is never the only signal (spec 5.7).
*Consequences:* A frozen dot means a stalled capture or render loop, even before the "Waiting for camera frames" message appears.

### D-067 — Center marker (2026-11-12, Accepted)
*Context:* Selection measures from the camera-frame center (spec 8.1), but that point was not visible, so it was unclear where to turn to select another tag.
*Decision:* A faint open crosshair (four arms around a gap, 35 % gray) at `map_to_hud(0.5, 0.5)`, the mapped frame center, not the display center. It is drawn under the rings, in both modes, only when it lies inside the safe area. `hud.show_center_marker` (default true) turns it off.
*Consequences:* After calibration the crosshair shows the camera's aim through the glasses; a tag brought onto it becomes the selection candidate.

### D-068 — Safe-area corner brackets in the normal HUD (2026-11-12, Accepted)
*Decision:* `Scene::show_safe_area` becomes `SafeAreaStyle` (`Hidden`, `Corners`, `Outline`). Calibration keeps the full outline. The normal HUD draws short L-shaped brackets at the four corners when `hud.show_safe_area` is true (the default). A full outline would box in the wearer's view; corners are enough to show where off-screen arrows appear. Confirmed by the owner.

### D-069 — HUD-area target in calibration (2026-11-12, Accepted)
*Context:* Spec 6.4 lists scale, offset and flip only; the safe area could be changed only in the configuration file.
*Decision:* An extension to spec 6.4, confirmed by the owner. `Tab` toggles the calibration target between `Mapping` and `SafeArea` (shown as `[mapping]` / `[HUD area]`). In the `SafeArea` target, arrows move the area by 0.005, Shift+Left/Right change its width and Shift+Up/Down its height by 0.01 about the center (each edge moves one step), the area is kept on screen and at least 0.2 in each dimension, `R` restores the area from before calibration, and `F` does nothing. Shift+Up/Down do nothing in the `Mapping` target. D-060 still applies to the `Mapping` target. Cancel restores both. The accepted fragment already contains `hud_safe_area`.
*Consequences:* The documented procedure sets the area first, because the mapping is relative to it (spec 6.2) and changing the area moves every ring.

### D-095 — Demonstration camera feed (2026-11-13, Accepted)
*Context:* During remote demonstrations the owner shares the VITURE display in a video call. On a black background, viewers cannot tell what the rings point at. Spec 5.1 allowed the camera image only during calibration. The owner approved amending it.
*Decision:* An opt-in feed drawn behind the HUD in the normal mode. `V` toggles it. `hud.camera_feed` (default false) or `--camera-feed` sets the starting state. It reuses the calibration preview: the luma of the detection ROI, drawn through the mapping (D-061) so rings sit on the tags, with the tint factor taken from `hud.camera_feed_brightness` (default 0.8; calibration stays at 0.55). It is greyscale only, because the capture keeps only luma (D-030) and colour would need a second per-frame copy and a conversion. The feed is drawn only while frames are fresh, so a stalled camera never leaves a frozen image. The toggle shows a transient notification and no persistent indicator. Calibration ignores `V` and always shows its own preview.
*Consequences:* In the glasses, the feed covers the optical view of the mapped region, so it is meant for screen sharing and not for normal use. If the mapping does not cover the display, the rest of the screen stays black.

## Configuration and CLI

### D-070 — Configuration strictness (2026-11-10, Accepted)
*Decision:* `//` comments are allowed. Unknown keys produce warnings; wrong types or ranges are fatal (exit status 2), and a failed parse leaves the configuration unchanged. Keys that look like secrets (`token`, `jwt`, `authorization`, `bearer`, `password`, `secret`) are rejected. `network.allow_redirects` must be false. The default `site_id` is `"default"`.

### D-071 — Configuration extensions (2026-11-10, Accepted)
*Decision:* Added `hud.font` (empty means search a built-in list of system fonts) and the detector tuning keys (`threads`, `quad_decimate`, `quad_sigma`, `refine_edges`).

### D-072 — Exit codes and diagnostics (2026-11-10, Superseded by D-073)
*Decision:* Exit status is 0 for a normal exit, 1 for a runtime or initialization failure, and 2 for a usage or configuration error. The diagnostic commands are `--list-formats`, `--print-config`, `--version` and `--help`. `--require-auth` checks only that `BEASTTAGXR_TOKEN` is non-empty. The token's value is never read further or logged.

### D-073 — Exit codes, diagnostics and token handling in phase 2 (2026-11-10, Accepted)
*Decision:* Exit codes, diagnostic commands and `--require-auth` are unchanged from D-072. `main()` passes the token to `Application`, which hands it to `HttpClient` and then clears its own copy. Inside the client, the token exists only in the curl header list. `main()` decodes the JWT payload without verifying it and logs only `sub`, `iss`, `aud`, `exp`, `nbf` and whether `exp` has passed (`token_claims`, at warn level if it has). An expired `exp` is not treated as a rejection; only the service decides (spec 12.3). A base URL that breaks the HTTPS policy is a configuration error (exit 2).

### D-074 — Network configuration additions (2026-11-10, Accepted)
*Decision:* `network.development_mode` (default false, also `--dev-network`) is the explicit switch of spec 12.4. `--base-url` overrides `network.base_url`. `network.maximum_response_bytes` is limited to 1..65536 (spec 11.9), and `network.request_timeout_ms` to 1..30000.

### D-075 — HUD indicator and health probe settings (2026-11-12, Accepted)
*Decision:* Added `hud.show_center_marker` and `hud.show_safe_area` (both default true) and `network.health_interval_ms` (default 10000, limited to 1000..600000 so a typo cannot flood the service or disable the indicator).

## Network and device service

### D-090 — API contract details (2026-11-10, Accepted)
*Context:* Spec 3.1 asks for a formal REST API specification. Spec 11 gives examples but leaves required fields, identifier formats and rejection granularity open.
*Decision:* `docs/api.md` is the contract and `docs/openapi.yaml` its machine-readable form. The main choices are:
- `device_id` and `action_instance_id` are restricted to `[A-Za-z0-9._-]{1,64}`, so they can be put into URL paths without escaping.
- Status codes and field ids follow the action-id pattern.
- Bindings must echo the requested identity.
- `schema_version` must be 1.
- `name`, `fields`, `updated_at` and `actions` are optional.
- Length limits are counted in code points.
- An unknown severity becomes `unknown` rather than rejecting the response.
- `updated_at` must be RFC 3339.
- Structural violations (required properties, list limits, label lengths, duplicate ids) reject the whole response. Value problems (type mismatch, out of bounds, an over-long display text, an unknown field type) invalidate only that field.
- `error.message` is truncated to 256 characters instead of being rejected.
- Phase 2 parses and validates actions but does not display them.
*Consequences:* A service author can implement against `docs/api.md` alone. Changing any of these choices needs a new `schema_version` (docs/api.md 8). Confirmed by the owner.

### D-091 — Failure handling and retries (2026-11-10, Accepted)
*Context:* Spec 5.8 and 13 rule out an automatic refresh cadence but say nothing about retrying failures.
*Decision:*
- A `401` is global: all cached data is dropped, requests stop, and the HUD asks for a restart.
- A `403` or `404` affects only that marker or device.
- Timeouts, connection and TLS failures, `429`, `5xx`, `error.retryable: true` and a full queue are *transient*: they are retried automatically while the marker stays confirmed, at most every 10 s.
- All other failures (`4xx`, invalid responses, redirects, oversized bodies) are retried only by `Refresh`.
- Valid device data is never refreshed automatically. A failed refresh keeps the old data and shows a notification.
*Consequences:* The HUD recovers by itself if the service starts after the client, without polling healthy devices.

### D-092 — HTTPS policy enforcement (2026-11-10, Accepted)
*Decision:* `check_transport_policy()` (core) parses `network.base_url` (`scheme://host[:port][/path]`, without user information, query or fragment) and accepts `http` or `verify_certificate: false` only with `development_mode` and a loopback host (`localhost`, a `127.0.0.0/8` dotted quad, or `[::1]`). The HTTP adapter (D-014) pins the allowed protocol to the base URL's scheme, disables redirects, requires TLS 1.2 or newer, verifies peer and hostname unless allowed otherwise, aborts bodies above the size limit, and bypasses proxies for loopback hosts so a development token is never sent to a proxy in plaintext. Any `3xx` response is a failure.

### D-093 — Cache bounds (2026-11-10, Accepted)
*Decision:* The binding and device caches each hold at most 64 entries. When an insertion exceeds that, the least recently used entry without a pending request is evicted. An evicted marker is simply looked up again if it is confirmed later.

### D-094 — Health probe (2026-11-12, Accepted)
*Context:* Lookups are only made for confirmed markers, so with no tag in view the client knew nothing about the service. The owner chose a dedicated endpoint over inferring state from the last lookup.
*Decision:* `GET /health` (docs/api.md 10), authenticated like every endpoint, answering `{"schema_version": 1, "status": "ok"}`. The core `HealthMonitor` schedules one probe at startup and then one per `network.health_interval_ms` after each answer, keeps at most one in flight, abandons a probe without a result after three intervals, and sends nothing without a token or after a rejection. It reads `AuthState` from `DeviceDirectory` instead of tracking authentication itself. A probe's `401` is passed to `DeviceDirectory::apply`, which rejects as for any other `401`. Probe ids start at 2^62 so they never collide with directory ids in the shared worker queue or the logs. A queue-full local failure leaves the state unchanged. Only state changes are logged at info (`server_state_changed`); routine probes are logged at debug (`health_checked`).
*Consequences:* An invalid token is now detected at startup, before any tag is seen, so the rejection notice and the red dot appear immediately. A service without the endpoint shows as unreachable (amber) while lookups may still work. The probe is the one periodic request; device data is still never refreshed automatically (D-091). `scripts/mock-service.bb` answers the probe.

### D-106 — Two device-service protocols, S4T by default (2026-12-09, Partly superseded by D-116)
*Context:* The real backend is S4T: a Keystone login plus a Twin API (`docs/api-s4t.md`). Its paths, token header, error body and data model differ from `docs/api.md`, which earlier phases were built against.
*Decision:* `network.protocol` selects `"s4t"` (default) or `"btxr"`. Both protocols produce the same `MarkerBinding`, `Device`, `ServiceHealth` and `ActionResult` values, so the directory, the action invoker and the HUD do not know which one is in use. `ApiRequest` no longer builds its own path and body: `request_path()`, `request_method()` and `request_body()` take the protocol, and `interpret_response()` takes a `ProtocolContext` (protocol plus action presets) that the network worker owns. The S4T parsers live in `src/network/s4t_schema.cpp`. The short-ID lookup uses the room form `/twin/by-short-id/{site_id}/{tag_id}`; that form, the `/health` body and the `POST /desired` request and response are assumptions until the S4T team confirms them.
*Consequences:* Existing configuration files without `network.protocol` now speak S4T; files for the old service must add `"protocol": "btxr"`, as `config/beasttagxr.mock-btxr.json` does. The default `network.auth_url` is `https://example.invalid/v3` so the default configuration stays valid.

### D-107 — Keystone login inside the client (2026-12-09, Accepted)
*Context:* Spec 12.1–12.2 assume a pre-issued JWT that the client never refreshes. Keystone tokens are short-lived, and the S4T team recommends logging in again on a `401`. The owner chose credentials from the environment and automatic re-login.
*Decision:* `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD` are read in `main` and handed to the network worker, which keeps the only copy and builds the login body itself; requests never carry the password. A second HTTP client without a token header talks to `network.auth_url` and captures `X-Subject-Token`; the worker installs that token in the Twin API client (`X-Auth-Token`) before it returns the result, which carries only the user, project, roles and lifetime. The pure `AuthSession` decides when to log in: at startup, `relogin_margin_s` (default 60 s, at most half the lifetime) before expiry, and once after a Twin API `401`. Keystone `401` or a Twin `401` within 10 s of a fresh login rejects the session for good (spec 12.2 behaviour). Other login failures are retried after 2, 5, 10 and then 30 s, keeping a still-valid token. `AuthState` gains `Authenticating`: requests wait, cached data and open panels stay visible, and the HUD shows "Logging in...". In this mode the directory does not reject on a `401`; it forgets the failed request so it is repeated after the login. Because the worker is first-in, first-out and the login is queued first, every request after a login carries the new token.
*Consequences:* This supersedes "not refreshed by the application" (spec 12.2) for S4T only; the spec now has S4T variants in 11.2 and 12.1–12.5. btxr behaves as before.

### D-108 — Twins on the HUD (2026-12-09, Accepted)
*Decision:* The ring color comes from the property states (owner's choice): any `unconfirmed` is a warning ("Unconfirmed"), any unknown state is unknown, any `pending` is info ("Pending"), otherwise normal ("In sync"). Fields are the reported values in server order, then desired-only keys, with labels derived from the keys and units from the allowlist. A value that has not converged shows as `reported -> desired`. ASCII `->` is used because the HUD repertoire guarantees only Latin text (D-104). Values outside the allowlist range, objects and arrays are invalid fields; keys that are not valid field ids are skipped. `revision` becomes the device version. Responses are parsed with `nlohmann::ordered_json` to keep the server's field order.

### D-109 — S4T actions are configured presets (2026-12-09, Superseded by D-117)
*Context:* `POST /twin/{uuid}/desired` takes property values, but HUD actions are parameterless (spec 10) and the keyboard has no value entry.
*Decision:* `network.s4t_actions` maps a twin `profile` to at most four presets, each with an `action_id`, a `label`, a `kind` (default `command`) and a fixed `set` of property values (owner's choice). The parser turns a twin's presets into ordinary `DeviceAction`s, carrying the serialized `set` as an opaque `payload` that the invoker copies into the invocation and the S4T request body sends. A preset is disabled with a reason when the twin is read-only, a property is not in `allowed`, or a value fails the allowlist's type or range. The Twin API has no idempotency or version binding, so a retry after an unknown outcome resends the same values, which is harmless. A successful write reports `Accepted` while the twin is pending, `Done` when it is already in sync.

### D-110 — The Twin API reference replaces the draft (2026-12-16, Accepted)
*Context:* D-106, D-108 and D-109 were built on a draft description. The S4T team's *Twin API reference*, written from the service's source, now fixes the routes, bodies and errors. It differs from the draft in several places.
*Decision:* The client follows the reference (`docs/api-s4t.md`):
- `POST /twin/{uuid}/desired` sends `{"properties": {...}}` and answers `{ok, correlation_id, properties}`, not the status body. The client requires `ok: true`, the correlation id and the properties object, and always reports `Accepted: Waiting for the device`; the device's progress comes from fetching the twin. The correlation id goes into the `action_completed` audit record. This supersedes the last sentence of D-109.
- `/health` answers `{"ok": true, ...}`; the client requires `ok: true` and ignores the counters.
- In the status, `revision`, `name`, `board_type`, `profile` and `pending_seconds` may be `null`; a `null` revision is version 0. Every top-level field is always present, so the client requires the ones it reads (`revision`, `reported`, `desired`, `properties`, `allowed`, `can_write`); a body that lacks one is invalid. `confirm_timeout` must be a number when present.
- Field keys and preset properties follow the service's property names, `^[A-Za-z_][A-Za-z0-9_]{0,63}$`, instead of the field-id pattern of api.md; this supersedes "keys that are not valid field ids are skipped" in D-108.
- Presets are also checked against `enum` ("Not an allowed value") and `max_length`, 256 by default ("Too long"). A boolean never satisfies a number rule.
- `Device` gains `converging`, true while any property is `pending`, independent of the summary status (an unconfirmed property hides a pending one in the summary).
*Consequences:* A server still on the draft shapes is reported as an invalid response. The 422/409 and DELETE parts are D-111 and D-112.

### D-111 — Clear presets (2026-12-16, Superseded by D-117)
*Context:* The Twin API can withdraw a desired value with `DELETE /twin/{uuid}/desired/{property}`. The owner chose to offer that as a preset kind.
*Decision:* A preset has either `set` or `clear`. `clear` names exactly one property, so one activation is one HTTP request and the invoker's one-request model holds. `DeviceAction` and `ActionInvocation` carry it as `clear_property`; `request_method()` turns it into `HttpMethod::Delete` and `HttpClient::del()` sends it on the GET session (no body; cpr resets the custom method before each GET). A clear preset is enabled when the token may write and the property is in `desired`, otherwise "Nothing to withdraw"; the allowlist is not checked, because the service accepts any property. A `200` is `Done: Withdrawn`. A `404` on a clear is `Done: Nothing to withdraw`, because the outcome the preset wanted already holds; the refresh that follows still shows a twin that has vanished.
*Consequences:* Clearing several properties takes several presets. The action UI is to be reworked into controls derived from `allowed` (owner's plan), which may replace presets.

### D-112 — Write refusals (2026-12-16, Accepted)
*Decision:* A `422` body (`{"error": "refused", "details": {property: reason}}`) becomes the HUD message "Refused: <first property> <reason>" (properties in the order the service sent them) and the log detail lists every property. `409` (the device has never reported) is "Device has not reported yet". Both are failed, not retried and not unknown. `503` (audit log down) stays transient like other `5xx`. A `502`'s `detail` string goes into the log detail only.

### D-113 — Short IDs from the configuration (2026-12-16, Accepted)
*Context:* The Twin API accepts only board UUIDs and has no short IDs yet; a short-ID route will be added later. The owner chose a configured map now, keeping the HTTP lookup for that route.
*Decision:* `network.s4t_markers` maps `site_id` → tag ID → lowercase board UUID. `DirectoryConfig::static_bindings` holds it, keyed by the full `MarkerId` with the configured family. A mapped marker is bound when it is first wanted, without a request, and its twin is fetched; refresh fetches only the twin. An unmapped marker is looked up with the draft route only when `network.s4t_short_id_lookup` is true; it defaults to false because the route does not exist yet, so an unmapped marker is "Marker not registered" at once, never retried, and Refresh has nothing to request. Tag IDs in the map are decimal strings in 0..999999 without leading zeros.
*Consequences:* Moving a tag to another board means editing the configuration and restarting. When the service publishes its short-ID route, `s4t_short_id_path()` and `parse_s4t_short_id()` may need adjusting, and the default may flip.

### D-114 — Polling a converging twin (2026-12-16, Accepted)
*Context:* After a write the reference says to poll the status until the property converges. Device data was otherwise never refreshed automatically (D-091, D-094). The owner chose to poll while a value is pending.
*Decision:* `DeviceDirectory::poll()` fetches the marker's twin again when authentication is active, the twin is `converging`, no request for it is pending, and `network.s4t_poll_interval_ms` (default 2000, 0 disables, else 500..60000) has passed since its last answer, success or failure. `Application` calls it every frame for the selected marker only, so at most one twin is polled and polling stops when nothing is pending, the twin is only unconfirmed, or the selection moves. Polls are logged at debug level (`refresh_requested`, reason `converging`). A failed poll keeps the previous data (spec 15.6) and waits a full interval.
*Consequences:* A property that stays `pending` (for example of unknown age after a service restart) is polled for as long as its twin is selected: one request per interval. This is the second periodic request after the health probe, and only for S4T.

### D-115 — Ditto live streams are documented but not used (2026-12-16, Accepted)
*Context:* An S4T document written for another client (*Connecting a prediction model to Stack4Things*) describes Server-Sent Events and a WebSocket on the Ditto gateway (port 8090) that push every twin change. The owner asked to document them.
*Decision:* `docs/api-s4t.md` §10 documents both, but the client keeps reading through the Twin API status route with polling (D-114). Spec 13 defers live updates. The streams also authenticate with HTTP basic auth against the gateway's single account, which can change every twin; giving that password to a HUD would bypass the Twin API's allowlist, write roles and audit log. The same document confirms the Keystone login of D-107 (same body, `201`, `X-Subject-Token`, log in again after a `401`).
*Consequences:* Revisit when the S4T team provides a read-only gateway account and the spec gains a live-update section. The document also lists the 20 `cnc_mill` telemetry fields, more than the 16-field limit, so the HUD shows only the first 16 for such a twin.

## Actions

### D-116 — The btxr protocol is removed (2026-12-16, Accepted)
*Context:* S4T is the real backend (D-106), and the owner is reworking S4T actions into controls built from the twin's `allowed` rules. Keeping the original contract (`docs/api.md`) would mean carrying a second action model, a second mock and a second authentication path through that rework. The owner chose to phase out the btxr code and keep its documents.
*Decision:* The btxr client is removed: its parsers and paths (`api_schema.cpp` keeps only the shared bounds and text helpers), the bearer token from `BEASTTAGXR_TOKEN` and its JWT claim logging (`jwt.cpp`), `TokenHeader::Bearer`, `network.protocol` and the `Protocol` type, the btxr-only switches `HealthConfig::requires_auth` and `DirectoryConfig::reauthenticate` (their S4T behaviour is now the only one), the `--flavor btxr` mock with its data and configuration, and their tests. A configuration that still sets `network.protocol` is a startup error rather than an unknown-key warning, so an old btxr setup cannot silently talk S4T to its server. `docs/api.md` and `docs/openapi.yaml` are kept, marked historical; `api-s4t.md` still refers to their general client rules (transport, error classification, client behaviour, health dot). Spec 11 and 12 carry an amendment note that only the S4T variants apply.
*Consequences:* Supersedes the protocol choice in D-106 and the btxr flavor in D-105; D-081 and D-082 describe a mock that no longer exists. The audit log's `subject` is always the Keystone user name.

### D-117 — Controls from the twin's allowlist (2026-12-16, Accepted)
*Context:* Presets (D-109, D-111) needed one configuration entry per value, capped at four rows, and could not reach values nobody had configured. The status response already says which properties the token may set and how (`allowed`). The owner chose, in an interview, to replace presets by controls derived from it (spec 10, amended).
*Decision:* One control per `allowed` property, in server order, at most 32. The rule decides the control: `boolean` → toggle, any rule with `enum` → choice, `integer`/`number` with both bounds → number, otherwise not editable with a reason ("No range", "Text input not supported"). Left/Right edit a per-control draft; Enter sends the highlighted control's draft as a single-property `POST /desired`; Delete withdraws the desired value (`DELETE`). The owner first picked an arm-then-confirm flow and then clarified that one Enter after picking a value is what they meant: a stray Enter cannot write, because without a draft it does nothing. A draft starts from the desired value, else the reported one (owner), so retargeting a pending value steps from what was asked for. Several drafts may coexist and stay visible when the highlight moves (owner); a draft equal to the current value is dropped, so stepping back undoes it. Escape closes the panel in one press and discards all drafts (owner). A pending or unconfirmed value may be replaced directly (owner). Only the control whose own request is unanswered is blocked; requests to different properties of one twin may overlap, since each sets an absolute value. An accepted write drops the draft; after a failure or an unknown outcome it stays, so Enter resends the same body. The number step is `(max - min) / 50` rounded to 1-2-5 (spindle 800–3000 rpm: 50; feed 50–120 %: 1; nozzle 0–280: 5), at least 1 for integers; Shift steps ten times as far, and Left/Right honour key repeat. Drafts are checked against the rule before sending, so a `422` means the twin changed in between. `network.s4t_actions` is removed; a configuration that still has it fails at startup.
*Consequences:* Supersedes D-109 and D-111; spec 10.5's "parameterless actions" no longer holds. Up to six controls are visible and the list scrolls. Action kinds (acknowledge/command) and the command styling are gone: every control writes.

### D-118 — Edit lock on the selection (2026-12-16, Accepted)
*Context:* Selection follows the tag closest to the centre (spec 8). On the glasses a small head movement while stepping a number could hand the selection to a neighbouring tag and take the panel, with its draft, away.
*Decision:* While the selected twin holds any draft, `SelectionController` keeps the selection: it neither tracks nor promotes a challenger (spec 8.6, owner's choice over locking whenever the panel is open). The lock ends when the last draft is sent or dropped, when Escape closes the panel, or when the lost grace period expires; drafts are discarded in the last two cases. The ring shows a lock mark. The controller only receives a `hold` flag; the drafts stay with the control state in the application.
*Consequences:* Amends "no pinned state" (spec 5.8) for this case. A forgotten draft on another row keeps the panel on its twin until Escape; the lock mark and the draft colour are the cues, and the demo checklist covers it.

### D-119 — Sensor fields beside the controls (2026-12-16, Accepted)
*Context:* A `cnc_mill` reports 20 values against a limit of 16 fields, so values were silently dropped; five of them are also controls.
*Decision:* Properties that are controls are not repeated among the fields (owner), which brings `cnc_mill` to 15. Up to 64 reported keys are read and 24 shown; the rest are counted in a "+N more" line. Past eight fields the panel uses two columns. Alarm fields (key contains `alarm` and the value is a non-empty string, `true` or non-zero; owner: no other heuristic) and invalid fields come first in the warning colour. A label drops a trailing word that repeats its unit (`rpm`, or `pct` for `%`).
*Consequences:* Sensor order is no longer purely the server's: alarms and invalid values move up. Sensors without an `allowed` rule still have no unit.

### D-100 — Action menu and input (2026-11-19, Accepted)
*Context:* Spec 10 defines the menu and spec 9 the inputs, but not what navigation does at the edges, when activation is allowed, or how disabled actions behave.
*Decision:* The owner chose a new core module `src/actions/` (`ActionMenu`, `ActionInvoker`, UUID helper). The decisions are:
- `NextItem`/`PreviousItem` move the highlight of the open panel's menu and wrap around. The highlight starts on the first action when a panel opens. It is kept by `action_instance_id` across refreshes and clamped when that action disappears.
- `Activate` acts only on the highlighted action of an open panel with live data. It is refused with a notification while the selected tag is `lost`.
- Disabled actions can be highlighted (owner's choice). They are drawn dimmed with `disabled_reason`, and `Activate` on one shows the reason and sends nothing.
- `Refresh` is unchanged from D-053.
- This replaces the last bullet of D-090: phase 3 displays and invokes actions.
*Consequences:* With the panel closed, `NextItem`, `PreviousItem` and `Activate` still do nothing, and dwell never activates (spec 8.3).

### D-101 — Invocation lifecycle (2026-11-19, Accepted)
*Context:* Spec 11.7 covers timeouts but leaves concurrency, other failures, the retry, and what happens to cached data after an action open.
*Decision:*
- At most one invocation per device is pending; activating another on that device shows "An action is already pending". Other devices are independent (owner's choice).
- A valid `200` is *succeeded*. A timeout, a transport failure, an oversized body or an invalid `200` body is an *unknown outcome*, because the service may have run the action. HTTP errors, a redirect and a full queue are *failed*, and a `401` additionally triggers the global rejection (D-091).
- After an unknown outcome, activating the same action instance on that device within 10 minutes (the service's idempotency window) resends the identical invocation: same `client_request_id`, same `expected_device_version`, byte-identical body. Any other activation, or the window passing, drops it (owner's choice).
- After every outcome, the device is refreshed. The cached device is not patched from the response's `state`, which lacks severity, fields and actions (owner's choice).
- Action request ids start at 3·2^61, separate from the directory's and the health probe's.
*Consequences:* A second action on the same device normally finds a refreshed version and does not get a `409`. A refresh already in flight when the action completes is not restarted, so it may briefly show the old state.

### D-102 — Client request ids (2026-11-19, Accepted)
*Decision:* `client_request_id` is a UUIDv7 (docs/api.md 3.1 prefers version 7). The core function `format_uuid_v7()` builds it from a Unix time in milliseconds and 10 random bytes. `Application` supplies `system_clock` and `std::random_device`, which keeps the core pure, adds no dependency, and lets tests use fixed inputs.

### D-103 — Action feedback and audit log (2026-11-19, Accepted)
*Decision:* The action row shows the latest invocation state of the selected device: `Sending...`, `Accepted: <state label>`, `Done: <state label>`, `Failed: <message>`, or `Unknown outcome - Enter to retry`. That text replaces the disabled reason on that row. Every completed invocation also posts a notification naming the device (owner's choice; spec 11.7 requires it when the user has moved on). Command rows carry an amber bar and a `!` mark (spec 10.2). The audit log (component `action`, spec 19.2) writes `action_requested` when a request is submitted and `action_completed` when it ends. Both records carry the JWT subject (passed from `main` after decoding the claims), the device, the action and instance ids, `client_request_id`, the scoped marker and the wall-clock request time. `action_completed` adds the HTTP status, error code, correlation id, resulting device version and latency. The token is never logged.

### D-104 — Font-aware HUD text and a fallback font (2026-11-19, Accepted)
*Context:* D-064 limited HUD text to printable ASCII and U+00A0–U+017F, so symbols a service sends in formatted values, such as ✓ (U+2713) or ☕ (U+2615), showed as `?`. The default font, Fira Sans, has neither glyph. The owner asked to widen the repertoire with a fallback font.
*Decision:* Restricted Latin stays the guaranteed repertoire (spec 16). Beyond it, `sanitize_hud_text` keeps a code point when a glyph check says the font can draw it. The check is a parameter, so the sanitizer stays in the pure core; `TextRenderer` passes `TTF_FontHasGlyph`, which also searches fallback fonts. Controls, zero-width and directional formatting characters, combining marks, private-use code points, noncharacters and tag characters are always `?`, even when the font maps them, so a service cannot hide, reorder or disguise text. The emoji and text presentation selectors U+FE0E and U+FE0F are dropped and not counted, because they commonly follow symbols such as U+2615. Truncation now handles 3- and 4-byte UTF-8.
`hud.fallback_font` names a font for glyphs the main font lacks. Empty searches the usual DejaVu Sans paths and runs without a fallback if none exists; `"none"` disables it; an explicit path that cannot be opened is a startup error, like `hud.font`. A fallback equal to the main font is skipped.
SDL_ttf requirements, found by experiment with SDL_ttf 3.2.2: each role needs its own fallback font object at the same size; the fallback must be attached before the first render (earlier lookups stay cached as missing); and on resize the fallback must be resized before the main font, otherwise the main font caches the fallback's old metrics.
*Consequences:* What renders depends on the installed fonts; `renderer_ready` logs both paths. Colour emoji are not supported: neither font is a colour font, and a 4-byte emoji only renders if a font has a monochrome glyph for it.

## Tooling

### D-080 — Tag sheet generator (2026-11-10, Accepted)
*Decision:* `scripts/make-tag-sheet.bb` (babashka plus `rsvg-convert`) reads codes and bit layouts directly from the pinned AprilTag C sources, renders them exactly like `apriltag_to_image()`, and writes vector SVG pages in millimetres that are combined into an A4 PDF. The tag size is the outer edge of the black border (AprilTag convention). Each tag has a one-cell extra quiet zone, a dashed cut guide and a label, and each page has a 100 mm scale bar for checking print scaling.
*Consequences:* Any supported family and ID can be printed. Output was verified by running the detector on rasterized pages (all tags decoded with Hamming distance 0).

### D-081 — Mock device service (2026-11-10, Superseded by D-082)
*Decision:* `scripts/mock-service.bb` uses babashka's bundled http-kit and cheshire, so it needs nothing new. It listens on loopback only and serves `docs/api.md` §4–5 from `scripts/mock-service-data.json`. Per-device `_mock` options add a delay or replace the body with a raw (invalid) one. The data covers each HUD state: severities, a shared device, invalid fields, an unbound marker, a timeout and a schema violation. Any non-empty token is accepted except `expired` (`401`). `POST /action-invocations` returns `501` until phase 3.

### D-082 — Stateful mock actions (2026-11-19, Accepted)
*Decision:* The mock keeps devices in memory and implements `POST /action-invocations`. It validates the body (`400 invalid_request`), keeps a 10-minute idempotency store (same key and body: replay; different body: `400`), and enforces version binding (`409 device_version_mismatch`) and the instance's existence and enabled state (`422 action_unknown`, `422 action_disabled`). A success raises the version, rebinds every action to it and applies the action's `_mock` effects: `result`, `status`, `enable`, `disable`, `delay_ms` and `error`. The delay applies only to the first run and comes after the action has run and been recorded, so a client timeout followed by a retry demonstrates the replay. `_mock` objects are never sent to the client. Everything else in D-081 is unchanged.

### D-105 — Mock flavors: S4T by default (2026-12-09, Partly superseded by D-116)
*Context:* The real backend is S4T: an OpenStack Keystone login plus a Twin API (`docs/api-s4t.md`). Its paths, token handling, error body and data model differ from `docs/api.md`. The owner asked for a mock that imitates S4T while keeping the old contract available.
*Decision:* `scripts/mock-service.bb --flavor s4t|btxr`, with `s4t` the default. The S4T flavor listens on two loopback ports, like the real deployment: Keystone on `--auth-port` (5001) and the Twin API on `--port` (8892). Keystone checks the user, password and project against `scripts/mock-s4t-data.json` and returns an opaque `gAAAAAB…` token in `X-Subject-Token`; tokens live `--token-ttl` seconds (default 3600). `POST /mock/revoke-all` invalidates every token so a mid-session `401` can be tested. The Twin API serves `/health` without a token, and the short-ID lookup (room form), `/status` and `POST /desired` with `X-Auth-Token`. Property states are computed from the time each desired value was set and `confirm_timeout`; per-twin `_mock.converge_ms` makes the reported value follow the desired one after a delay, and `_mock.desired_age_s` backdates the initial desired values so the data shows pending and unconfirmed properties at startup. Error bodies imitate the real ones: `{"error":"…"}` for the Twin API, Keystone's `{"error":{code,title,message}}` for login. The `btxr` flavor is the unchanged D-082 mock on port 8765, run with `config/beasttagxr.mock-btxr.json`.
*Consequences:* The room-form lookup, the `/health` body and the `/desired` request and response shapes are assumptions until the server team confirms them (`docs/api-s4t.md` marks them as drafts).
