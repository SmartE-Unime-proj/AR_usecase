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

### D-052 — Phase 1 actions without targets (2026-11-10, Accepted)
*Decision:* `NextItem`, `PreviousItem`, `Activate` and `Refresh` are accepted but do nothing (logged at debug) until phases 2 and 3.

## Mapping, calibration and HUD

### D-060 — Calibration steps and reset semantics (2026-11-10, Accepted)
*Decision:* The offset step is 0.005 and the scale step 0.01, with values quantized to the step. Scale is clamped to 0.1–5. Reset returns scale, offset and flip to identity and keeps the safe area. Cancel restores the mapping from before calibration started. Accept prints a `{"mapping": …}` fragment to stdout, while logs go to stderr.

### D-061 — Calibration preview drawn through the mapping (2026-11-10, Accepted)
*Decision:* The dimmed luma preview of the ROI is drawn into the HUD rectangle that the current mapping assigns to the ROI, mirrored when `flip_x` is on.
*Consequences:* With correct calibration, a ring sits on the tag in the preview. Through the glasses, the user aligns rings with the real tags instead.

### D-062 — Resolution-independent sizing (2026-11-10, Accepted)
*Decision:* One UI unit is `window_height / 1000 * ui_scale`. Fonts are resized whenever the window height changes, because the user moves the window to the VITURE output after startup.

### D-063 — Phase 1 panel content (2026-11-10, Accepted)
*Decision:* With no device service, every mark uses the `unknown` (gray) severity. After dwell, the panel shows "Tag N", the scoped identity, the status "No device data" or "LOST", the center distance, the decision margin, the camera position, and the footer "Device service not connected (phase 1)". Lost marks use a dashed ring and a "LOST" label in amber.

### D-064 — HUD text repertoire (2026-11-10, Accepted)
*Decision:* Text is sanitized to printable ASCII plus U+00A0–U+017F. Invalid UTF-8, control characters and other code points become `?`. Text is truncated with `...` (at 200 code points in the renderer).

## Configuration and CLI

### D-070 — Configuration strictness (2026-11-10, Accepted)
*Decision:* `//` comments are allowed. Unknown keys produce warnings; wrong types or ranges are fatal (exit status 2), and a failed parse leaves the configuration unchanged. Keys that look like secrets (`token`, `jwt`, `authorization`, `bearer`, `password`, `secret`) are rejected. `network.allow_redirects` must be false. The default `site_id` is `"default"`.

### D-071 — Configuration extensions (2026-11-10, Accepted)
*Decision:* Added `hud.font` (empty means search a built-in list of system fonts) and the detector tuning keys (`threads`, `quad_decimate`, `quad_sigma`, `refine_edges`).

### D-072 — Exit codes and diagnostics (2026-11-10, Accepted)
*Decision:* Exit status is 0 for a normal exit, 1 for a runtime or initialization failure, and 2 for a usage or configuration error. The diagnostic commands are `--list-formats`, `--print-config`, `--version` and `--help`. `--require-auth` checks only that `BEASTTAGXR_TOKEN` is non-empty. The token's value is never read further or logged.

## Tooling

### D-080 — Tag sheet generator (2026-11-10, Accepted)
*Decision:* `scripts/make-tag-sheet.bb` (babashka plus `rsvg-convert`) reads codes and bit layouts directly from the pinned AprilTag C sources, renders them exactly like `apriltag_to_image()`, and writes vector SVG pages in millimetres that are combined into an A4 PDF. The tag size is the outer edge of the black border (AprilTag convention). Each tag has a one-cell extra quiet zone, a dashed cut guide and a label, and each page has a 100 mm scale bar for checking print scaling.
*Consequences:* Any supported family and ID can be printed. Output was verified by running the detector on rasterized pages (all tags decoded with Hamming distance 0).
