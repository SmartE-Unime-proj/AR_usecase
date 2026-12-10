# AGENTS.md

Guidance for AI coding agents (and humans) working on BeastTagXR. Read this
first, then the documents it links to.

## Project in one paragraph

BeastTagXR is a native C++23 HUD for VITURE Beast XR glasses on Linux
(Wayland, River compositor). It captures YUV422 frames from the glasses'
V4L2 camera, detects AprilTags (`tag36h11`), confirms and tracks them, and
draws status-colored rings at their approximate direction on a borderless
fullscreen SDL3/OpenGL window. The tag closest to the frame center is
selected, and after a one-second dwell a top-center panel opens. Later
phases add authenticated REST device data (phase 2) and typed parameterless
mock actions (phase 3). Input is keyboard only: the glasses' buttons report
nothing to the host (D-096). This is a 2D HUD, **not** spatial AR. It is a demo-grade prototype, not safety-critical.

**Current status: phase 3 complete** (see `CHANGELOG.md`). All planned
phases are implemented.

## Key documents

| Document | Purpose |
|---|---|
| `docs/BeastTagXR-Specification.md` | Authoritative requirements. Phases are in section 22 |
| `docs/api-s4t.md` | The S4T backend (Keystone + Twin API), the default protocol |
| `docs/api.md` | Formal REST API contract of the `btxr` protocol (`docs/openapi.yaml` is the machine-readable form) |
| `docs/architecture.md` | How the code is structured and how data flows |
| `docs/decisions.md` | Log of implementation decisions (D-NNN) |
| `docs/configuration.md` | Every config key and CLI option |
| `docs/calibration.md` | Mapping model and calibration procedure |
| `docs/demo-checklist.md` | Manual hardware/integration validation |
| `CHANGELOG.md` | Keep a Changelog, `[Unreleased]` section on top |

## Environment

- Gentoo Linux, Wayland/River, Meson 1.12, Clang 22 (preferred; GCC 16 must
  also build), C++23 (`std::expected`, ranges, `<=>`).
- System dependencies: SDL3, SDL3_ttf, libepoxy, libcurl (>= 7.85),
  nlohmann_json, doctest, V4L2 headers. AprilTag comes from `pkg-config` or
  the pinned CMake subproject `subprojects/apriltag.wrap` (v3.4.5). cpr
  likewise comes from an installed copy or the pinned CMake subproject
  `subprojects/cpr.wrap` (1.14.2, built against the system libcurl; D-014).
- Dev cameras on the reference laptop: `/dev/video0` is a YUYV webcam
  (640x480 and 640x360 only). `/dev/video2` is a GREY IR camera and is
  rejected (no YUV422). The VITURE camera path differs; use
  `/dev/v4l/by-id/...`.

## Commands

```sh
CC=clang CXX=clang++ meson setup build      # -Dhud=disabled: core + tests only (no SDL needed)
meson compile -C build
meson test -C build                         # or: build/unit_tests  (doctest flags, e.g. -tc="*dwell*")
clang-format -i <changed files>             # style: .clang-format
run-clang-tidy -quiet -p build <changed .cpp files>   # profile: .clang-tidy
build/beasttagxr --camera /dev/video0 --windowed --calibrate --log-level debug
build/beasttagxr --list-formats --camera /dev/video0
build/beasttagxr --print-config --config config/beasttagxr.example.json
scripts/make-tag-sheet.bb --ids 0-11 --size 50 --site building-a --output tags.pdf
scripts/mock-service.bb                      # S4T mock: Keystone :5001, Twin API :8892 (docs/api-s4t.md 9)
BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev build/beasttagxr --config config/beasttagxr.mock.json
scripts/mock-service.bb --flavor btxr        # mock of the docs/api.md contract
BEASTTAGXR_TOKEN=dev-token build/beasttagxr --config config/beasttagxr.mock-btxr.json
```

Before handing work back: the build must succeed with **both** Clang and
GCC (`CXX=g++ meson setup build-gcc -Dhud=disabled`) with no warnings,
`meson test` must pass, changed files must be clang-formatted, and
clang-tidy must report no new warnings.

## Architecture rules (do not break without asking)

- **Functional core, imperative shell** (D-001). Domain logic lives in
  `btxr_core` (see `core_sources` in `meson.build`). It is pure, never does
  I/O, and takes the current time as a `TimePoint now` parameter. It never
  calls `Clock::now()` itself. Adapters (V4L2, AprilTag, SDL, OpenGL,
  SDL_ttf, cpr) stay thin and translate to project types at the
  boundary.
- **No third-party types in public headers** (D-020, spec 15.2). Use pimpl
  or opaque fields. nlohmann/json is used only in `src/config/config.cpp`
  and the network parsers (`src/network/api_schema.cpp`, `src/network/jwt.cpp`).
  Do not use it in the logger.
- `Application` is the only coordinator. Composition logic belongs in
  `build_scene()` (core), drawing in `Renderer` (shell).
- Prefer free functions and plain structs. Use classes only for owned state
  or resources. Use `std::expected<T, std::string>` for recoverable errors;
  exceptions only for unrecoverable or invariant failures, and never across
  module boundaries.
- Keep work bounded: newest frame only, bounded queues and caches.
- New input sources implement `InputAdapter` and emit the existing
  `InputEvent` values.

## Coding conventions

- Namespace `btxr`. Types are `PascalCase`; functions and variables
  `snake_case`; private members end in `_`; constants are `kName`;
  enumerators are `PascalCase`.
- Include order: own header, then project headers, then third-party, then
  std, each block separated by a blank line. Project includes are
  rooted at `src/` (`#include "detection/selection.hpp"`).
- Comment density: a short header comment per file or class with a spec
  reference (`(spec 8.2)`); comment *why*, not *what*. Match surrounding code.
- Logging: `log::info("component", "snake_case_event", {{"key", value}})`.
  Events are past-tense facts (`marker_confirmed`). **Never** log the raw
  JWT, Authorization headers, Keystone tokens, the login body or secret
  environment values.
- Text shown on the HUD must go through `sanitize_hud_text` (the
  `TextRenderer` already does this).

## Development process

- **TDD** (D-002). For any core behavior change, first add or adjust a
  doctest case in `tests/unit/` that fails, then implement. Inject time
  instead of sleeping. Adapters are validated through
  `docs/demo-checklist.md`; add checklist items for new hardware behavior.
- **Git** (D-003). Never commit to `trunk` or `main`; create a feature
  branch (`feat/…`, `fix/…`, `docs/…`). Use Conventional Commits
  (`feat(detection): …`, `fix: …`, `docs: …`, `test: …`, `build: …`,
  `refactor: …`, `chore: …`). The owner merges. Do not push or open PRs
  unless asked.
- **Docs upkeep** (D-006). In the same commit as the change:
  - add an entry under `[Unreleased]` in `CHANGELOG.md` for user-visible
    changes;
  - add a `D-NNN` entry to `docs/decisions.md` for any non-obvious choice
    (entries are append-only; supersede rather than edit);
  - update `docs/configuration.md` and `config/beasttagxr.example.json`
    for config/CLI changes, and `docs/architecture.md` when structure
    changes.
- **Autonomy.** Proceed on routine work. **Ask the owner first** before
  deviating from or interpreting a gap in the specification, adding a
  dependency, changing module boundaries or the core/shell split, or
  changing user-facing behavior the spec defines. Record minor judgment
  calls in the decision log.
- **Dependencies** (D-005). Only Gentoo-packaged libraries found via
  `pkg-config`. Meson wraps only for unpackaged libraries, and only after
  asking.
- Out of scope unless asked: spatial AR, pose estimation, compositor
  automation (`wlr-randr`), persistent caches, writing the config file at
  runtime, configurable key bindings (see spec 3.2 and 3.3).

## Gotchas

- An existing `build/` configured with `-Dhud=disabled` will not build the
  app; reconfigure (`meson configure build -Dhud=auto`) or wipe it.
- Installed AprilTag headers live in `<includedir>/apriltag` and include
  each other without a prefix; `meson.build` handles this. Always
  `#include <apriltag.h>`.
- AprilTag's CMake build enables `-Werror`; the subproject options disable
  it. Do not re-enable it.
- cpr must be configured with `CPR_USE_SYSTEM_CURL=ON`; otherwise its CMake
  build downloads and builds its own curl. `http_client.cpp` also sets a few
  options directly on cpr's curl handle (protocol pinning, size limit,
  `NOPROXY`) that cpr does not expose.
- In `.bb` scripts, `babashka.fs/glob` does not match a plain
  `"apriltag-*"` pattern as expected; use `fs/list-dir`. Pass
  `:coerce :string` for CLI options that may look numeric.
- `clang-format` merges adjacent string literals awkwardly; avoid
  `"\x.." "..."` splits unless needed.
- The VITURE display is a plain video output at 3840x2160@30 Hz. The user
  moves the window there manually; the renderer rescales fonts when the
  window height changes.
