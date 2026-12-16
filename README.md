# BeastTagXR

BeastTagXR is a native C++23 HUD for VITURE Beast XR glasses. It detects
AprilTags in the glasses' V4L2 camera and draws status-colored rings at their
approximate direction on a borderless fullscreen SDL3/OpenGL window. Tags are
resolved to devices through an authenticated REST service, and a
center-selected tag gets a device panel after a one-second dwell, with
controls for the properties the service allows the user to set.

The full design is in [docs/BeastTagXR-Specification.md](docs/BeastTagXR-Specification.md).

**Status: phase 5 (S4T controls).** Phase 1 covers configuration, V4L2
YUV422 capture, AprilTag detection, temporal confirmation, center tracking,
camera-to-HUD mapping, interactive calibration, center selection with
hysteresis, dwell feedback, and structured JSON logging. Phase 2 adds the
device service API, authentication from the environment, marker
resolution and device lookup on a network worker thread,
typed schema validation, an in-memory cache, and read-only device panels with
loading and unavailable states. Phase 3 adds the panel's action menu,
idempotent version-bound action invocation, result notifications and a
stateful mock service. Phase 5 replaces the action menu with controls built
from the twin's allowlist: pick a value with Left/Right, send it with Enter,
withdraw it with Delete (D-117). The S4T backend
([docs/api-s4t.md](docs/api-s4t.md)) is the only protocol. The glasses'
buttons report nothing to the host, so input is keyboard only
([D-096](docs/decisions.md)).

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

Device data comes from the S4T backend ([docs/api-s4t.md](docs/api-s4t.md)).
The client logs in to Keystone with `BEASTTAGXR_USERNAME` and
`BEASTTAGXR_PASSWORD`. Without them, the HUD still detects tags but shows them
as unavailable and opens no panels. For development, run the mock service and
point the client at it:

```sh
scripts/mock-service.bb                      # Keystone :5001, Twin API :8892, data in scripts/mock-s4t-data.json
BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev \
  build/beasttagxr --config config/beasttagxr.mock.json --camera /dev/video0
```

The original contract ([docs/api.md](docs/api.md)) and its bearer-token
client were removed (D-116); the document is kept for reference.

| Key | HUD | Calibration |
|---|---|---|
| Arrows | Up/Down: previous/next control; Left/Right: change its value | Offset, or move the HUD area |
| Shift + Left/Right | Change the value ten steps | Scale, or HUD-area width |
| Shift + Up/Down | | HUD-area height |
| Tab / Shift+Tab | Next / previous item | Switch between mapping and HUD area (Tab) |
| Enter / Space | Send the picked value | Accept (Enter) |
| Delete | Withdraw the desired value | |
| Escape / Backspace | Back (close panel, discard picked values) | Cancel (Escape) |
| R / F5 | Refresh selected device | Reset (R) |
| F | | Toggle horizontal flip |
| C | Enter calibration | |
| V | Toggle the demonstration camera feed | |
| Q | Quit | |

In an open panel, Up/Down select a control, Left/Right pick a new value
(shown in brackets until it is sent) and Enter sends it. While a picked value
is unsent, the panel stays on its tag. Nothing is ever written by dwell.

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

- [Original device service API](docs/api.md) ([OpenAPI](docs/openapi.yaml)), historical: not implemented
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
src/input        input action model, keyboard adapter
src/model        scoped marker identity, observations, shared types
src/config       JSON parsing, validation, defaults
src/diagnostics  JSON Lines logging
src/network      API schema, HTTPS policy, device cache (core); cpr client, worker (shell)
tests/unit       doctest unit tests for the core logic
scripts          make-tag-sheet.bb (printable AprilTag PDF), mock-service.bb (mock REST API)
```

Only the core logic (`btxr_core`) is linked into the unit tests. SDL, V4L2,
AprilTag, cpr/libcurl and nlohmann/json are each kept behind an adapter or parser.
