# BeastTagXR Architecture

This document explains how the source is organized and how a camera frame
becomes a HUD frame. The *what* and *why* of product behavior are in
[the specification](BeastTagXR-Specification.md). The reasons behind
implementation choices are in [the decision log](decisions.md).

## 1. Big picture

BeastTagXR is a single-process C++23 program built as a **functional core
with an imperative shell**. One main thread does all domain work. A network
worker thread performs HTTP requests only:

- **Core.** Domain logic: tracking, selection, mapping, calibration,
  configuration, API schema validation, the device cache, the panel's
  controls and their writes, and scene composition. It works on plain value types, never
  performs I/O, and takes the current time as a parameter. It is compiled
  into the static library `btxr_core` and is the only code linked into the
  unit tests.
- **Shell.** Thin adapters that own the external world: the V4L2 device,
  the AprilTag library, SDL3 windowing and input, OpenGL, SDL_ttf, cpr
  and its worker thread, and stderr/stdout. They convert foreign data into core types at the boundary.

```text
 SHELL (I/O, libraries)                         CORE (pure, time injected)
 ──────────────────────                         ──────────────────────────
 /dev/videoN ─► V4l2Camera ─GrayFrame─┐
                                      ▼
               AprilTagDetector ─Observation[]─┐
                                               │
 keyboard ──► HudWindow ─KeyPress─►            ▼
               KeyboardAdapter ─InputEvent─► Application ──► MarkerTracker
                                            (coordinator,  ──► SelectionController
                                             main loop)    ──► CalibrationSession
                                               │  ▲        ──► DeviceDirectory ─ApiRequest─┐
                                               │  │        ──► HealthMonitor ───ApiRequest─┤
                                               │  │        ──► ControlWriter ───ApiRequest─┤
                                               │  └─ApiResult───────────────────────────┐  │
                                               │           ──► build_scene() ─► Scene   │  │
                                               ▼                                  │     │  │
 display ◄── HudWindow ◄── Renderer (OpenGL, TextRenderer) ◄──────────────────────┘     │  │
                                                                                        │  ▼
 device service ◄─HTTPS─ HttpClient (cpr)    ◄── NetworkWorker thread, queue ≤ 16 ─────┘
 stderr  ◄── log:: JSON Lines (diagnostics, called from both sides)
 stdout  ◄── calibration fragment
```

`Application` lives in the shell: it owns every subsystem and runs the loop.
Every decision it delegates goes to the core.

## 2. Source layout

| Directory | Contents | Depends on |
|---|---|---|
| `src/model/` | `Vec2`, `Rect`, `Color`, `Severity`, clock aliases; `MarkerId` (scoped identity); `Observation` | std only |
| `src/config/` | `Config` structs, JSON parsing/validation/serialization | nlohmann/json, kept inside `config.cpp` |
| `src/diagnostics/` | JSON Lines logger (`log::info(component, event, {fields})`) | std only |
| `src/detection/` | `MarkerTracker` (confirmation, smoothing, expiry, capacity), `SelectionController` (selection, hysteresis, dwell): core. `AprilTagDetector`: shell | AprilTag, kept inside `apriltag_detector.cpp` |
| `src/hud/` | `mapping` (camera→HUD math), `CalibrationSession`, `text_sanitize`, `Scene` data: core. `HudWindow`, `Renderer`, `TextRenderer`: shell | SDL3, SDL_ttf, epoxy/OpenGL, kept inside the `.cpp` files |
| `src/input/` | `InputAction`/`CalibrationAction`/`InputEvent`, `InputAdapter` interface, `KeyboardAdapter` with pure `translate_key()` | std only |
| `src/capture/` | `GrayFrame`, `V4l2Camera` | Linux V4L2 headers, kept inside `v4l2_camera.cpp` |
| `src/model/device.hpp`, `action.hpp` | `MarkerBinding`, `Device`, `DeviceField` (sensors), `DeviceControl` and `ControlRule` (controls from `allowed`): validated service data. `ActionInvocation`, `ActionResult`: one write and its answer | std only |
| `src/actions/` | `controls` (rule checks, control kinds, number steps, draft stepping, labels, alarm test), `ControlPanel` (highlight, six-row window, drafts), `ControlWriter` (write lifecycle per twin and property, retry, results), `format_uuid_v7`: core | std only |
| `src/network/` | `api_schema` (limits, text helpers), `s4t_schema` (Keystone and Twin API requests and validation, twin → `Device`), `api_protocol` (paths and bodies, HTTP outcome → `ApiResult`), `endpoint` (base and Keystone URLs, HTTPS policy), `AuthSession` (Keystone login schedule, auth state), `DeviceDirectory` (caches, request policy, configured S4T marker bindings, polling of converging twins), `HealthMonitor` (health probe schedule, service state): core. `HttpClient`, `NetworkWorker`: shell | nlohmann/json inside `s4t_schema.cpp`; cpr and libcurl inside `http_client.cpp` |
| `src/app/` | `cli` (argument parsing) and `scene_builder`: core. `Application`, `main`: shell | everything |
| `tests/unit/` | doctest suites, one per core module | `btxr_core`, doctest |
| `scripts/` | `make-tag-sheet.bb` (printable tag PDF), `mock-service.bb` (mock device service) | babashka, rsvg-convert |

**Boundary rule.** No public header exposes SDL, V4L2, AprilTag, cpr, curl or
nlohmann types. Shell classes use a private `Impl` (pimpl) or opaque fields, so their
headers include only std and project headers. This keeps `application.cpp`
and all tests free of third-party headers.

## 3. Coordinate spaces

| Space | Units | Produced by | Used by |
|---|---|---|---|
| Camera pixels | px, full frame, y down | `AprilTagDetector` (adds the ROI offset back) | `Observation`, `Track::center_px` |
| ROI-normalized | 0..1 within the detection region | `normalize_to_roi()` in the tracker | selection distance, mapping input |
| HUD-normalized | 0..1 over the window, unclamped | `map_to_hud()` | `Scene` positions, off-screen test |
| Screen pixels | window pixels | `Renderer` (`x*W`, `y*H`) | OpenGL |

The selection distance is measured in ROI-normalized space (spec 8.1), so it
does not depend on the mapping or the calibration. Sizes on screen use a
resolution-independent unit, `u = window_height / 1000 * ui_scale`.

## 4. One loop iteration

`Application::loop()` runs until quit, paced by vsync (or a 5 ms sleep when
vsync is unavailable):

1. **Events.** `HudWindow::pump_events()` drains SDL events and pushes
   `KeyPress` values into the `KeyboardAdapter`.
2. **Input.** Every `InputAdapter` is asked for `InputEvent`s for the current
   mode. Events of the wrong type for the mode are ignored. In HUD mode Back
   closes the panel and discards its drafts, Up/Down move the control
   highlight, Left/Right edit the highlighted control's draft, Enter sends
   it, Delete withdraws its desired value, `C` enters calibration and `Q`
   quits. In calibration
   mode `CalibrationSession::apply()` changes the working mapping.
3. **Capture.** `V4l2Camera::poll()` dequeues all ready buffers without
   blocking, requeues all but the newest, and converts the newest to luma.
   An error, or 5 s without frames, puts the app into a fatal state: the
   error is shown for 3 s, then the process exits with status 1.
4. **Detection** (only when a new frame arrived). `AprilTagDetector::detect()`
   produces `Observation`s. `Application` filters them by minimum decision
   margin and maximum Hamming distance, and logs rejected detections at most
   once per second per tag. `MarkerTracker::update()` then applies them.
5. **Expiry.** `MarkerTracker::expire(now)` runs every iteration, so timeouts
   progress even when no frames arrive.
6. **Selection.** Confirmed tracks become `SelectionCandidate`s
   (distance, present). `SelectionController::update()` decides the
   selection. The result is fed back to the tracker with `set_retained()`.
7. **Devices.** Results from the network worker are applied to the
   `DeviceDirectory` and logged. Every confirmed marker is passed to
   `DeviceDirectory::want()`, and the requests it queues are submitted to the
   worker, together with a health probe when `HealthMonitor::due()` returns
   one. Health results go to the `HealthMonitor`; a probe's `401` also goes
   to the `DeviceDirectory`, which owns the authentication state. Write
   results go to the `ControlWriter`. Each one is audit-logged and
   notified, and it triggers a refresh of the twin; an accepted write drops
   its draft. `ControlPanel` is then synced with the open panel's live twin,
   and whether it holds drafts is passed to `SelectionController::hold()`,
   the edit lock (spec 8.6), which takes effect from the next iteration.
8. **Scene.** `build_scene()` turns tracker, selection, device views, auth
   and service state, frame freshness, mapping, mode, calibration target and
   notifications into a toolkit-free `Scene`, including the status dot, the
   center marker and the safe-area style.
9. **Render.** `Renderer::render()` draws the `Scene` in the specified order
   (background/preview, safe area, center marker → leader line → marks →
   panel background → panel text → overlays, including the status dot), then `HudWindow::swap()`.

All core calls receive the single `now` sampled at the top of the iteration.
`Refresh` (step 2) calls `DeviceDirectory::refresh()` for the selected marker
and submits the request immediately. `Activate` and `Withdraw` (step 2)
call `ControlWriter::set()` or `withdraw()` with a fresh UUIDv7 and submit
the request immediately.

## 5. State machines

### 5.1 Track lifecycle (`MarkerTracker`)

Each scoped identity keeps a bit history of the last
`confirmation_window` (≤ 32) processed frames.

```text
           hit                    hits ≥ confirmation_hits
  (none) ───────► unconfirmed ──────────────────────────────► confirmed
                     │  no hit in window                       │   ▲
                     ▼                                         │   │ hit
                  forgotten              no hit in window      ▼   │
                                        confirmed, !present ───────┘
                                                │ last_seen older than
                                                │ track_expiry (or lost_grace
                                                ▼ if retained/selected)
                                             expired → must re-confirm
```

**Capacity.** When more than `maximum_active` identities are eligible, the
retained track keeps its place. The rest are taken greedily: the nearest to
center, unless another within 0.02 has a higher decision margin. Confirmed
tracks that lose their place are *displaced*: they become unconfirmed but
keep tracking.

### 5.2 Selection (`SelectionController`)

```text
 none ──closest present candidate (immediate)──► selected(dwell from now)
 selected: present ──dwell ≥ dwell_ms──► panel_open
 selected: challenger best & ≥10% closer, continuously for switch_delay ──► switch (dwell reset)
 selected: !present ──► lost (dwell reset, no replacement, panel kept)
 lost: present again ──► restored (panel kept if open, else dwell restarts)
 selected id no longer among candidates (tracker expired it) ──► cleared → none
 Back ──► panel closed, dwell restarts
```

The grace period is timed by the tracker, not by the selection. The
selection only reacts to the selected marker disappearing from the
candidates.

### 5.3 Device data (`DeviceDirectory`)

The contract and the client policy are in [the API](api.md) §7.

```text
 binding (per MarkerId)                     device (per device_id, shared)
 ──────────────────────                     ──────────────────────────────
 absent ─want─► pending ─200─► resolved ──► absent ─► pending ─200─► cached (live)
                   │                                    │              │ Refresh
                   └─fail─► failed                      └─fail─► failed  ▼
                     │ transient & 10 s, or Refresh       │       pending (data kept,
                     └──────────► pending                 └─►      "refreshing")
 any 401 ──► auth Rejected: both caches cleared, no further requests
```

`view(marker)` reduces this to `Loading`, `Live` (with the device) or
`Unavailable` (with a reason). Without a token the state is `Missing`, and
every marker is unavailable without any request. Each pending entry stores its
request id, and a result whose id does not match is ignored.

### 5.3a Service state (`HealthMonitor`)

The contract is in [the API](api.md) §10.

```text
 auth Missing ──► NoToken      auth Rejected ──► Rejected       (no probes)
 auth Active:
   Unknown ─200─► Reachable ─3 intervals without success─► Unknown
      │              │ ▲
      └─failure──► Unreachable (any failure except 401 and a full queue)
```

One probe is in flight at a time; the next is due one interval after the
answer, and a probe without a result is abandoned after three intervals.

### 5.3b Control writes (`ControlWriter`)

The contract is in [S4T](api-s4t.md) §6. One entry per twin and property, so
writes to different properties of a twin may overlap (D-117):

```text
 idle ─Enter (draft) / Delete (desired)─► pending ─200 (DELETE: also 404)─► succeeded
                                            │ ├─HTTP error, redirect, queue full─► failed
                                            │ └─timeout, transport, bad 200─────► unknown
 pending: Enter or Delete on that property ──► "still waiting", nothing sent
 unknown: the same write again within 10 min ──► pending (same request id)
 any outcome ──► twin refresh; a 401 starts a new login (D-107)
```

### 5.3c Drafts (`ControlPanel`)

```text
 no draft ─Left/Right─► draft ─Left/Right back to the current value─► no draft
                          │ ├─Enter accepted (same value)───────────► no draft
                          │ ├─Delete sent────────────────────────────► no draft
                          │ ├─refresh: gone, not editable, refused, equal ─► no draft
                          │ └─Esc, another twin, lost grace expired ─► all drafts dropped
 any draft ──► SelectionController::hold(true): no challenger (spec 8.6)
```

### 5.4 Application modes

`AppMode::Hud` ⇄ `AppMode::Calibration`. Calibration starts with
`--calibrate` or `C`. It ends with Enter (apply in memory and print the
fragment to stdout) or Escape (restore). Tracking and selection keep running
in calibration mode. The scene shows the preview, the safe-area outline, the
center marker, the rings and the readout, but no panel. `Tab` switches the
`CalibrationSession` target between the mapping and the HUD safe area.

In `AppMode::Hud`, `V` toggles the demonstration camera feed (D-095). While it
is on and frames are fresh, `build_scene()` adds the same mapped preview
behind the HUD at `hud.camera_feed_brightness`. `Application` uploads the
preview texture only while calibration or the feed needs it.

## 6. Errors and failure handling

- **Recoverable** operations return `std::expected<T, std::string>`: config
  parsing, CLI parsing, camera open/poll, detector and renderer creation, API
  response parsing, base URL parsing, and HTTP client creation.
- **REST failures** never stop detection or rendering. Each request ends as a
  typed `ApiResult`: a binding, a device, or an `ApiFailure` with a kind, a
  short HUD message and a log detail. Malformed responses are rejected
  atomically, and cached data stays as it was (spec 15.6).
- **Startup** failures print to stderr, log, and exit (status 2 for usage
  or configuration, 1 for hardware or initialization). The camera is opened
  *before* the window, so a bad device never flashes a window.
- **Runtime camera failure** is shown as a global status for 3 s, then the
  process exits with status 1. There are no reconnect attempts in the
  prototype.
- Exceptions are not used for control flow. The JSON reader uses an internal
  exception that is converted to `std::expected` at its boundary.

## 7. Threading and resources

- The main thread runs everything except HTTP. AprilTag uses its own worker
  pool (`detection.threads`) inside `detect()`.
- With S4T (D-106, D-107) the worker owns a second `HttpClient` for Keystone,
  the credentials and the `ProtocolContext`. A `Login` request is built and
  answered there; the token goes straight into the Twin API client and never
  reaches the main thread. `AuthSession` (core) decides when to log in, and
  `Application` mirrors its state into the directory.
- The `NetworkWorker` thread owns the `HttpClient`. It pops `ApiRequest`
  values from a queue of at most 16 entries, runs one blocking request at a
  time, and pushes immutable `ApiResult` values that the main loop collects
  once per iteration. Only these two queues are shared, both behind one mutex.
  On shutdown, a cpr progress callback aborts the request in flight.
- Memory is bounded. The loop keeps one `GrayFrame`, at most 32 history bits
  per track, at most 3 notifications and at most 512 cached text textures
  (unused textures are evicted after 120 frames).
- The binding and device caches hold at most 64 entries each (LRU), and
  response bodies are at most 64 KiB.

## 8. Logging

`log::write(level, component, event, {fields})` serializes one JSON object
per line to stderr, with its own escaping. Field values are typed
(`bool`/integer/`double`/string/`null`). Components in use: `app`, `auth`,
`action`, `capture`, `calibration`, `config`, `detection`, `hud`, `input`, `network`,
`selection`. Raw tokens must never be passed to the logger. The `auth`
component logs whether `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD` are
present, each login's user, project, roles and expiry, and authentication
rejection. All logging happens on the main thread.

## 9. Testing strategy

- Every core module has a doctest suite in `tests/unit/`. Time is injected,
  so dwell and timeouts are tested without sleeping.
- Shell adapters (V4L2, AprilTag, SDL/OpenGL) are checked manually with
  [the demo checklist](demo-checklist.md).
- Development follows TDD: write a failing test for the behavior, then
  implement it.

## 10. Extension points

| Future work | Where it plugs in |
|---|---|
| Text entry or multi-property writes | `ControlKind` and `ControlPanel` would gain an input mode; `ActionInvocation` holds one property today |
| Other input sources | A new `InputAdapter` implementation registered in `Application::input_adapters_`. The glasses' buttons are not usable (D-096) |
| Pose estimation | A new adapter step after `detect()` using the `Observation` corners. The mapping stays in `hud/mapping` |
| Additional tag families | `kFamilies` in `apriltag_detector.cpp` |
