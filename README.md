# BeastTagXR

BeastTagXR is a native C++23 HUD for VITURE Beast XR glasses. It detects
AprilTags in the glasses' V4L2 camera and draws status-colored rings at their
approximate direction on a borderless fullscreen SDL3/OpenGL window. A
center-selected tag gets an information panel after a one-second dwell.

The full design is in [docs/BeastTagXR-Specification.md](docs/BeastTagXR-Specification.md).

**Status: phase 1 (foundational prototype).** It covers configuration, V4L2
YUV422 capture, AprilTag detection, temporal confirmation, center tracking,
camera-to-HUD mapping, interactive calibration, center selection with
hysteresis, dwell feedback, and structured JSON logging. REST device data
(phase 2), actions (phase 3) and glasses buttons (phase 4) come later.

## Dependencies (Gentoo)

```sh
emerge --ask media-libs/libsdl3 media-libs/sdl3-ttf media-libs/libepoxy \
             dev-cpp/nlohmann_json dev-cpp/doctest dev-build/meson dev-build/cmake
```

AprilTag is not packaged in Gentoo. If `pkg-config apriltag` finds an
installed copy, that copy is used. Otherwise Meson downloads the pinned
upstream release (v3.4.5, see `subprojects/apriltag.wrap`) and builds it as a
static library through its CMake integration.

## Build

```sh
meson setup build                  # add -Dhud=disabled for core + tests only
meson compile -C build
meson test -C build
```

Clang is preferred: `CC=clang CXX=clang++ meson setup build`.

## Run

```sh
build/beasttagxr --list-formats --camera /dev/video2
build/beasttagxr --camera /dev/video2 --calibrate
build/beasttagxr --config config/beasttagxr.example.json --windowed
```

Move the window to the VITURE output yourself. BeastTagXR does not change the
compositor configuration.

| Key | HUD | Calibration |
|---|---|---|
| Arrows | Up/Down: previous/next item | Offset |
| Shift + Left/Right | | Scale |
| Tab / Shift+Tab | Next / previous item | |
| Enter / Space | Activate | Accept (Enter) |
| Escape / Backspace | Back (close panel) | Cancel (Escape) |
| R / F5 | Refresh | Reset (R) |
| F | | Toggle horizontal flip |
| C | Enter calibration | |
| Q | Quit | |

In phase 1, item navigation, Activate and Refresh have nothing to act on.

## Documentation

- [Configuration](docs/configuration.md)
- [Calibration](docs/calibration.md)
- [Demo checklist](docs/demo-checklist.md)

## Layout

```text
src/app          lifecycle, main loop, CLI, scene composition
src/capture      V4L2 YUV422 capture -> luminance frames
src/detection    AprilTag adapter, temporal confirmation/tracking, selection
src/hud          SDL3 window, OpenGL renderer, SDL_ttf text, mapping, calibration
src/input        input action model, keyboard adapter (HID adapter later)
src/model        scoped marker identity, observations, shared types
src/config       JSON parsing, validation, defaults
src/diagnostics  JSON Lines logging
src/network      (phase 2)
tests/unit       doctest unit tests for the core logic
```

Only the core logic (`btxr_core`) is linked into the unit tests. SDL, V4L2,
AprilTag and nlohmann/json are each kept behind an adapter or parser.
