# BeastTagXR Configuration

Configuration is merged from three sources; later sources win:

1. Built-in defaults
2. The JSON file passed with `--config PATH`
3. Command-line options

Changes require a restart, except calibration, which edits the active mapping
in memory. `beasttagxr --print-config` prints the effective merged
configuration and exits.

The file may contain `//` comments. Unknown keys are reported as
`configuration_warning` log records and otherwise ignored. A wrong type or an
out-of-range value is a startup error, and the process exits with status 2.

Secrets are never read from the file. Keys named `token`, `jwt`,
`authorization`, `bearer`, `password` or `secret` are rejected. Credentials
come only from the environment and are never logged:

| Protocol | Variables | Use |
|---|---|---|
| `s4t` (default) | `BEASTTAGXR_USERNAME`, `BEASTTAGXR_PASSWORD` | Keystone password login; the token goes in `X-Auth-Token` ([S4T](api-s4t.md) §2, D-107) |
| `btxr` | `BEASTTAGXR_TOKEN` | Pre-issued bearer token in the `Authorization` header |

Without them, the HUD runs unauthenticated: no requests, unavailable rings, no
panels (spec 12.1).

See [`config/beasttagxr.example.json`](../config/beasttagxr.example.json) for a
complete file.

## Keys

| Key | Default | Notes |
|---|---|---|
| `site_id` | `"default"` | Scopes marker identities. `[A-Za-z0-9._-]{1,64}` |
| `camera.device` | `/dev/video0` | Also `--camera`. Stable `/dev/v4l/by-id/...` paths are recommended |
| `camera.width`, `camera.height` | 1920, 1080 | Also `--camera-size WxH`. If the size is unavailable, the closest YUV422 mode is used |
| `camera.fps` | 30 | Also `--camera-fps`. Best effort |
| `camera.roi` | `[0,0,1,1]` | Detection region `[left, top, width, height]`, normalized to the frame |
| `detection.family` | `tag36h11` | Also supported: `tag25h9`, `tag16h5`, `tagStandard41h12` |
| `detection.confirmation_hits` / `confirmation_window` | 2 / 3 | Confirmation needs this many hits in the last N processed frames (N ≤ 32) |
| `detection.track_expiry_ms` | 500 | Removes a non-selected mark after this long without an observation |
| `detection.lost_grace_ms` | 1000 | How long a lost selected marker and its panel are kept |
| `detection.maximum_active_markers` | 5 | 1..5 |
| `detection.minimum_decision_margin` | 20.0 | Lower-margin detections are rejected and logged |
| `detection.maximum_hamming` | 1 | 0..2 corrected bits |
| `detection.position_smoothing_alpha` | 0.6 | EMA weight of the newest center, in (0, 1] |
| `detection.threads` | 2 | AprilTag worker threads |
| `detection.quad_decimate` | 2.0 | Higher values are faster but reduce range |
| `detection.quad_sigma` | 0.0 | Gaussian blur before quad detection |
| `detection.refine_edges` | true | |
| `selection.switch_delay_ms` | 1000 | How long a challenger must stay best before it takes the selection |
| `selection.challenger_improvement_ratio` | 0.10 | How much closer to center a challenger must be |
| `selection.dwell_ms` | 1000 | Dwell time before the panel opens |
| `mapping.*` | see [calibration](calibration.md) | |
| `hud.ui_scale` | 1.0 | Applied at startup; sizes are relative to display height |
| `hud.background` | `[0,0,0,1]` | RGBA |
| `hud.fullscreen` | true | `--windowed` / `--fullscreen` override it |
| `hud.hide_cursor` | true | |
| `hud.font` | `""` | Font file path. Empty searches Fira Sans, Source Sans 3, Liberation Sans, DejaVu Sans and Noto Sans |
| `hud.fallback_font` | `""` | Font file path for glyphs `hud.font` lacks, such as ✓ or ☕ (D-104). Empty uses DejaVu Sans if installed, otherwise no fallback. `"none"` disables it. An explicit path that cannot be opened stops startup |
| `hud.show_center_marker` | true | Faint crosshair at the mapped camera-frame center, the point selection measures from. Hidden when it falls outside the safe area |
| `hud.show_safe_area` | true | Corner brackets at the safe-area corners in the normal HUD. Calibration always draws the full outline |
| `hud.camera_feed` | false | Starts with the greyscale demonstration camera feed shown behind the HUD (D-095). `V` toggles it at runtime. Also `--camera-feed` |
| `hud.camera_feed_brightness` | 0.8 | Brightness of the demonstration feed, 0..1. The calibration preview always uses 0.55 |
| `network.protocol` | `"s4t"` | `"s4t"`: Keystone and the S4T Twin API ([S4T](api-s4t.md)). `"btxr"`: the original contract ([API](api.md)). D-106 |
| `network.base_url` | `https://example.invalid` | Twin API (s4t) or device service (btxr) base URL, `scheme://host[:port][/path]`. Also `--base-url` |
| `network.auth_url` | `https://example.invalid/v3` | s4t only: Keystone identity URL including `/v3`, like `OS_AUTH_URL`. Same HTTPS policy as `base_url` |
| `network.keystone.user_domain` | `"Default"` | s4t only: domain of `BEASTTAGXR_USERNAME` |
| `network.keystone.project` | `""` | s4t only: project to scope the token to. Required when credentials are set |
| `network.keystone.project_domain` | `"Default"` | s4t only |
| `network.keystone.relogin_margin_s` | 60 | s4t only: renew the token this long before it expires (at most half its lifetime), 0..3600 |
| `network.s4t_actions` | `{}` | s4t only: twin profile → up to four action presets `{"action_id", "label", "kind", "set": {property: value}}` (D-109) or `{"action_id", "label", "kind", "clear": "property"}` (D-111). `kind` is `command` (default) or `acknowledge`; values are booleans, numbers or strings; property names match `[A-Za-z_][A-Za-z0-9_]{0,63}`. A preset has exactly one of `set` and `clear` |
| `network.s4t_markers` | `{}` | s4t only: `site_id` → tag ID → lowercase board UUID, for example `{"building-a": {"0": "3f8a1c52-…"}}`. Mapped markers are bound without a request (D-113). Tag IDs are decimal strings in 0..999999 |
| `network.s4t_short_id_lookup` | `false` | s4t only: look unmapped markers up with the draft `GET /twin/by-short-id/{site_id}/{tag_id}` ([S4T](api-s4t.md) §4). When false they show "Marker not registered" without a request |
| `network.s4t_poll_interval_ms` | 2000 | s4t only: while the selected twin has a pending desired value, fetch it again this often until it settles (D-114). 0 disables polling; otherwise 500..60000 |
| `network.request_timeout_ms` | 3000 | Total time per request, 1..30000 |
| `network.health_interval_ms` | 10000 | Period of the `GET /health` probe that colors the status dot, 1000..600000. btxr: no probes without a token or after a `401`. s4t: the endpoint needs no token and is always probed |
| `network.maximum_response_bytes` | 65536 | Larger responses are aborted, 1..65536 |
| `network.allow_redirects` | false | Must be false; redirects are never followed |
| `network.verify_certificate` | true | `false` is accepted only with `development_mode` and a loopback host |
| `network.development_mode` | false | Also `--dev-network`. Permits `http://` and unverified TLS, but only for `localhost`, `127.0.0.0/8` or `[::1]` (spec 12.4) |
| `logging.level` | `info` | `debug`, `info`, `warn` or `error`. Also `--log-level` |
| `logging.format` | `json` | Only JSON Lines is supported |

## Command line

```text
beasttagxr [--config PATH] [--camera DEV] [--camera-size WxH] [--camera-fps N]
           [--site ID] [--calibrate] [--camera-feed] [--windowed|--fullscreen]
           [--base-url URL] [--dev-network] [--log-level LEVEL] [--require-auth]
beasttagxr --list-formats [--camera DEV]
beasttagxr --print-config [--config PATH] [...]
```

Exit status: 0 normal exit, 1 runtime or camera failure, 2 usage or
configuration error (including a base URL that breaks the HTTPS policy).

`config/beasttagxr.mock.json` is a development configuration for the S4T mock,
`scripts/mock-service.bb`; run it with `BEASTTAGXR_USERNAME=glasses
BEASTTAGXR_PASSWORD=glasses-dev`. `config/beasttagxr.mock-btxr.json` is for
`scripts/mock-service.bb --flavor btxr`.

## Logging

Logs are JSON Lines written to stderr, for example:

```json
{"timestamp":"2026-11-09T11:40:00.124Z","level":"info","component":"detection","event":"marker_confirmed","site_id":"building-a","family":"tag36h11","tag_id":125,"decision_margin":48.2,"hamming":0,"center_x":812.4,"center_y":455.0}
```

The calibration result is written to stdout, so it can be redirected
separately from the logs.

Network records use the `network` and `auth` components: `network_ready`,
`marker_resolved`, `device_loaded`, `field_invalid`, `request_failed` (with
`failure`, `http_status`, `error_code`, `correlation_id` and `latency_ms`),
`refresh_requested`, `token_claims` (subject, issuer, audience and expiry
only) and `authentication_rejected`.
