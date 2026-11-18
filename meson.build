project(
  'beasttagxr',
  ['cpp', 'c'],
  version: '0.1.0',
  license: 'proprietary',
  meson_version: '>= 1.3.0',
  default_options: [
    'cpp_std=c++23',
    'warning_level=3',
    'buildtype=debugoptimized',
    'b_ndebug=if-release',
  ],
)

src_inc = include_directories('src')

json_dep = dependency('nlohmann_json', version: '>= 3.10')
threads_dep = dependency('threads')

# ---------------------------------------------------------------------------
# Core library: domain logic with no SDL, V4L2, or AprilTag dependency.
# nlohmann/json is confined to src/config/config.cpp and the network
# parsing files (api_schema.cpp, jwt.cpp).
# ---------------------------------------------------------------------------
core_sources = files(
  'src/app/cli.cpp',
  'src/app/scene_builder.cpp',
  'src/config/config.cpp',
  'src/detection/marker_tracker.cpp',
  'src/detection/selection.cpp',
  'src/diagnostics/log.cpp',
  'src/hud/calibration.cpp',
  'src/hud/mapping.cpp',
  'src/hud/text_sanitize.cpp',
  'src/input/keyboard_adapter.cpp',
  'src/model/marker_id.cpp',
  'src/network/api_protocol.cpp',
  'src/network/api_schema.cpp',
  'src/network/device_directory.cpp',
  'src/network/endpoint.cpp',
  'src/network/health_monitor.cpp',
  'src/network/jwt.cpp',
)

core_lib = static_library(
  'btxr_core',
  core_sources,
  include_directories: src_inc,
  dependencies: [json_dep],
)
core_dep = declare_dependency(
  link_with: core_lib,
  include_directories: src_inc,
)

# ---------------------------------------------------------------------------
# Application: V4L2 capture, AprilTag adapter, SDL3/OpenGL HUD, cpr/libcurl.
# ---------------------------------------------------------------------------
hud_opt = get_option('hud')
sdl3_dep = dependency('sdl3', version: '>= 3.2.0', required: hud_opt)
sdl3_ttf_dep = dependency('sdl3-ttf', version: '>= 3.2.0', required: hud_opt)
epoxy_dep = dependency('epoxy', required: hud_opt)
# cpr wraps libcurl; the adapter also sets a few curl options directly.
# 7.85 adds CURLOPT_PROTOCOLS_STR, used to pin the request scheme.
curl_dep = dependency('libcurl', version: '>= 7.85.0', required: hud_opt)

if sdl3_dep.found() and sdl3_ttf_dep.found() and epoxy_dep.found() and curl_dep.found()
  # Prefer a system AprilTag; otherwise build the pinned upstream release
  # through Meson's CMake integration (subprojects/apriltag.wrap).
  apriltag_sys = dependency('apriltag', method: 'pkg-config', required: false)
  if apriltag_sys.found()
    # The installed headers live in <includedir>/apriltag and include each
    # other without that prefix, so expose that directory directly.
    apriltag_dep = declare_dependency(
      dependencies: apriltag_sys,
      compile_args: '-I' + (apriltag_sys.get_variable(pkgconfig: 'includedir') / 'apriltag'),
    )
  else
    cmake = import('cmake')
    apriltag_opts = cmake.subproject_options()
    apriltag_opts.add_cmake_defines({
      'BUILD_SHARED_LIBS': false,
      'BUILD_EXAMPLES': false,
      'BUILD_PYTHON_WRAPPER': false,
      'BUILD_TESTING': false,
      'CMAKE_POSITION_INDEPENDENT_CODE': true,
    })
    apriltag_opts.set_override_option('warning_level', '0')
    apriltag_opts.set_override_option('werror', 'false')
    apriltag_opts.append_compile_args('c', '-Wno-error', '-w')
    apriltag_proj = cmake.subproject('apriltag', options: apriltag_opts)
    apriltag_dep = apriltag_proj.dependency('apriltag')
  endif

  # cpr (spec 17.3) is not packaged in Gentoo: prefer an installed copy,
  # otherwise build the pinned release (subprojects/cpr.wrap) against the
  # system libcurl (D-014).
  cpr_dep = dependency('cpr', required: false)
  if not cpr_dep.found()
    cmake = import('cmake')
    cpr_opts = cmake.subproject_options()
    cpr_opts.add_cmake_defines({
      'BUILD_SHARED_LIBS': false,
      'CMAKE_POSITION_INDEPENDENT_CODE': true,
      'CPR_USE_SYSTEM_CURL': true,
      'CPR_CURL_NOSIGNAL': true,
      'CPR_BUILD_TESTS': false,
      'CPR_ENABLE_LINTING': false,
    })
    cpr_opts.set_override_option('warning_level', '0')
    cpr_opts.set_override_option('werror', 'false')
    cpr_opts.append_compile_args('cpp', '-w')
    cpr_proj = cmake.subproject('cpr', options: cpr_opts)
    cpr_dep = cpr_proj.dependency('cpr')
  endif

  app_sources = files(
    'src/app/application.cpp',
    'src/app/main.cpp',
    'src/capture/v4l2_camera.cpp',
    'src/detection/apriltag_detector.cpp',
    'src/hud/hud_window.cpp',
    'src/hud/renderer.cpp',
    'src/hud/text_renderer.cpp',
    'src/network/http_client.cpp',
    'src/network/network_worker.cpp',
  )

  executable(
    'beasttagxr',
    app_sources,
    include_directories: src_inc,
    dependencies: [
      core_dep,
      apriltag_dep,
      sdl3_dep,
      sdl3_ttf_dep,
      epoxy_dep,
      cpr_dep,
      curl_dep,
      threads_dep,
    ],
    cpp_args: '-DBTXR_VERSION="' + meson.project_version() + '"',
    install: true,
  )
else
  message('HUD dependencies not found: building core library and tests only')
endif

# ---------------------------------------------------------------------------
# VITURE glasses SDK (libglasses): a proprietary binary that is not packaged.
# scripts/install-viture-sdk.bb installs it into a local prefix together with
# viture-glasses.pc (D-096). include_type 'system' keeps warnings from its
# headers out of our build.
# ---------------------------------------------------------------------------
viture_dep = dependency(
  'viture-glasses',
  version: '>= 2.4.0',
  required: get_option('viture_sdk'),
  include_type: 'system',
)
if viture_dep.found()
  executable(
    'viture_probe',
    files('tools/viture_probe.cpp'),
    dependencies: [viture_dep],
    install: false,
  )
endif

# ---------------------------------------------------------------------------
# Unit tests
# ---------------------------------------------------------------------------
doctest_dep = dependency('doctest', required: get_option('tests'))
if doctest_dep.found()
  test_exe = executable(
    'unit_tests',
    files(
      'tests/unit/main.cpp',
      'tests/unit/test_api_protocol.cpp',
      'tests/unit/test_api_schema.cpp',
      'tests/unit/test_calibration.cpp',
      'tests/unit/test_config.cpp',
      'tests/unit/test_device_directory.cpp',
      'tests/unit/test_endpoint.cpp',
      'tests/unit/test_health_monitor.cpp',
      'tests/unit/test_jwt.cpp',
      'tests/unit/test_keyboard.cpp',
      'tests/unit/test_mapping.cpp',
      'tests/unit/test_marker_id.cpp',
      'tests/unit/test_scene_builder.cpp',
      'tests/unit/test_selection.cpp',
      'tests/unit/test_text_sanitize.cpp',
      'tests/unit/test_tracker.cpp',
    ),
    dependencies: [core_dep, doctest_dep],
  )
  test('unit', test_exe)
endif
