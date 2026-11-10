# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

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

[Unreleased]: https://example.invalid/beast-tag-xr/compare/e5e957f...HEAD
