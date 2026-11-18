# BeastTagXR

BeastTagXR is a native C++23 HUD for VITURE Beast XR glasses. It detects
AprilTags in the glasses' V4L2 camera and draws status-colored rings at their
approximate direction on a borderless fullscreen SDL3/OpenGL window. Tags are
resolved to devices through an authenticated REST service, and a
center-selected tag gets a read-only device panel after a one-second dwell.

The full design is in [docs/BeastTagXR-Specification.md](docs/BeastTagXR-Specification.md).

**Status: phase 2 (REST integration).** Phase 1 covers configuration, V4L2
YUV422 capture, AprilTag detection, temporal confirmation, center tracking,
camera-to-HUD mapping, interactive calibration, center selection with
hysteresis, dwell feedback, and structured JSON logging. Phase 2 adds the
[device service API](docs/api.md), JWT bearer authentication from the
environment, marker resolution and device lookup on a network worker thread,
typed schema validation, an in-memory cache, and read-only device panels with
loading and unavailable states. Actions (phase 3) and glasses buttons
(phase 4) come later.

## Dependencies (Gentoo)

```sh
emerge --ask media-libs/libsdl3 media-libs/sdl3-ttf media-libs/libepoxy \
             net-misc/curl dev-cpp/nlohmann_json dev-cpp/doctest \
             dev-build/meson dev-build/cmake
```

AprilTag is not packaged in Gentoo. If `pkg-config apriltag` finds an
installed copy, that copy is used. Otherwise Meson downloads the pinned
upstream release (v3.4.5, see `subprojects/apriltag.wrap`) and builds it as a
static library through its CMake integration.

cpr, the HTTP client, is not packaged in Gentoo either and is handled the same
way: an installed copy is used if Meson finds one; otherwise the pinned release
(1.14.2, see `subprojects/cpr.wrap`) is built against the system libcurl
(`net-misc/curl` with TLS support).

The VITURE glasses SDK is optional and proprietary, so it is not in the
repository. To build the SDK tools, install it from the official zip and
point Meson at the generated `viture-glasses.pc`:

```sh
scripts/install-viture-sdk.bb --zip ../VITURE_XR_Glasses_SDK_for_Linux_x86_64.zip
meson configure build --pkg-config-path=$HOME/.local/opt/viture-sdk/lib/pkgconfig -Dviture_sdk=enabled
build/viture_probe                 # prints state changes as the glasses' buttons are pressed
```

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

Device data needs a bearer token in `BEASTTAGXR_TOKEN`. Without it, the HUD
still detects tags but shows them as unavailable and opens no panels. For
development, run the mock service and point the client at it:

```sh
scripts/mock-service.bb                      # http://127.0.0.1:8765, data in scripts/mock-service-data.json
BEASTTAGXR_TOKEN=dev-token build/beasttagxr --config config/beasttagxr.mock.json --camera /dev/video0
```

| Key | HUD | Calibration |
|---|---|---|
| Arrows | Up/Down: previous/next item | Offset, or move the HUD area |
| Shift + Left/Right | | Scale, or HUD-area width |
| Shift + Up/Down | | HUD-area height |
| Tab / Shift+Tab | Next / previous item | Switch between mapping and HUD area (Tab) |
| Enter / Space | Activate | Accept (Enter) |
| Escape / Backspace | Back (close panel) | Cancel (Escape) |
| R / F5 | Refresh selected device | Reset (R) |
| F | | Toggle horizontal flip |
| C | Enter calibration | |
| V | Toggle the demonstration camera feed | |
| Q | Quit | |

Until phase 3, item navigation and Activate have nothing to act on.

The dot at the top left pulses while camera frames are processed. Its color
shows the device service: gray unknown, green reachable, amber unreachable or
no token, red token rejected. The faint crosshair marks the camera-frame
center: the tag closest to it is selected. See
[calibration](docs/calibration.md#orientation-aids).

## Printing tags

```sh
scripts/make-tag-sheet.bb --ids 0-11 --size 50 --site building-a --output tags.pdf
```

The script writes an A4 PDF with six 50 mm `tag36h11` markers per page, plus
labels, cut guides and a 100 mm scale bar. Print at 100 % on matte paper and
check the bar with a ruler. Run `--help` for the other families and options.
It requires babashka and `rsvg-convert` (`gnome-base/librsvg`).

## Documentation

- [Device service API](docs/api.md) ([OpenAPI](docs/openapi.yaml))
- [Architecture](docs/architecture.md)
- [Decision log](docs/decisions.md)
- [Configuration](docs/configuration.md)
- [Calibration](docs/calibration.md)
- [Demo checklist](docs/demo-checklist.md)
- [Changelog](CHANGELOG.md)
- [Agent and contributor guide](AGENTS.md)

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
src/network      API schema, HTTPS policy, device cache (core); cpr client, worker (shell)
tests/unit       doctest unit tests for the core logic
scripts          make-tag-sheet.bb (printable AprilTag PDF), mock-service.bb (mock REST API)
```

Only the core logic (`btxr_core`) is linked into the unit tests. SDL, V4L2,
AprilTag, cpr/libcurl and nlohmann/json are each kept behind an adapter or parser.
