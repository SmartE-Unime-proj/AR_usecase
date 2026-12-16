# BeastTagXR Demo Checklist

This checklist is the integration and hardware validation record (spec 20.2).
Record the date, commit, camera, and display for each run.

| Run | Date | Commit | Camera | Display | Tester |
|---|---|---|---|---|---|
| | | | | | |

## Phase 1: foundational prototype

### Build

- [ ] `meson setup build && meson compile -C build` succeeds with Clang 22 (or 20+)
- [ ] `meson test -C build` passes
- [ ] `beasttagxr --version` and `--help` work

### Camera startup (ordinary webcam)

- [ ] `beasttagxr --list-formats --camera /dev/videoN` lists the YUV422 modes
- [ ] Startup with a YUV422 webcam logs `camera_opened` with the negotiated size and fps
- [ ] An unsupported size request logs `camera_size_substituted` and still starts
- [ ] A nonexistent device exits with status 1 **before** any window appears
- [ ] A device with no YUV422 mode (e.g. an IR-only node) exits with a clear error
- [ ] Unplugging the camera while running shows an error on the HUD, then exits with status 1 within about 3 s

### Window and display (Wayland / River)

- [ ] Window opens borderless fullscreen; `--windowed` opens a normal window
- [ ] Window can be moved manually to the VITURE output; the HUD rescales to 3840x2160
- [ ] Primary monitor stays usable for the terminal and logs
- [ ] Background is black; the camera feed is not shown outside calibration

### Detection and tracking

- [ ] Tags printed with `scripts/make-tag-sheet.bb`; the 100 mm scale bar measures 100 mm
- [ ] A printed 50 mm `tag36h11` tag at 1–2 m produces a ring and its tag ID
- [ ] The ring appears within about 2–3 frames (2-of-3 confirmation)
- [ ] `marker_confirmed` is logged with margin and hamming
- [ ] Partially covering the tag logs `low_confidence_detection` or makes the mark expire after about 0.5 s (`marker_expired`)
- [ ] Five tags show five rings; a sixth logs `capacity_exceeded` and is not shown
- [ ] The ring position is stable and does not jitter at rest

### Mapping and off-screen arrows

- [ ] A tag near the frame edge with `scale > 1` shows a boundary arrow in its color, with its ID
- [ ] The arrow points toward the tag's direction

### Calibration

- [ ] `--calibrate` starts in calibration mode with the dimmed preview and readout
- [ ] Arrow keys, Shift+Left/Right, `F` and `R` change the mapping immediately (`[mapping]` target)
- [ ] `Enter` prints a `{"mapping": ...}` fragment to stdout and returns to the HUD
- [ ] `Escape` restores the previous mapping
- [ ] `C` re-enters calibration from the HUD
- [ ] After pasting the fragment into the config and restarting, alignment is preserved
- [ ] Alignment checked at ~1.5 m on the VITURE glasses: rings visually surround the tags

### Selection and dwell

- [ ] The tag closest to the frame center is selected immediately (white outer ring)
- [ ] A radial dwell arc fills over 1 s; then the top-center panel opens with a leader line
- [ ] The panel is drawn over the leader line
- [ ] Moving a second tag to the center switches selection only after about 1 s
- [ ] Two tags at nearly equal distance (< 10 % difference) do not switch
- [ ] Covering the selected tag shows `LOST` on the ring and panel; no other tag is selected for 1 s
- [ ] Uncovering it within 1 s restores the panel without another dwell
- [ ] Keeping it covered for more than 1 s removes the panel; selection moves to another tag
- [ ] `Escape` closes the panel; dwell restarts
- [ ] `Q` or closing the window exits with status 0

### Logging

- [ ] All stderr lines are valid JSON (`beasttagxr ... 2>&1 >/dev/null | jq -c .`)
- [ ] `--log-level debug` adds `pipeline_stats` records every 10 s
- [ ] With `BEASTTAGXR_TOKEN` set, only `"present": true` is logged and never the value
- [ ] `--require-auth` without the variable exits with status 2

## Phase 2: REST panel display

Start the mock service first: `scripts/mock-service.bb --flavor btxr` (it logs every
request to stderr). Print tags 0–7 with `--site building-a`. Unless stated
otherwise, run
`BEASTTAGXR_TOKEN=dev-token build/beasttagxr --config config/beasttagxr.mock-btxr.json --camera /dev/videoN`.

### Configuration and authentication

- [ ] `--base-url http://example.org` exits with status 2 and explains the HTTPS policy
- [ ] `--base-url http://127.0.0.1:8765` without `--dev-network` exits with status 2
- [ ] Without `BEASTTAGXR_TOKEN`: `network_disabled` is logged, rings have an amber `!`, no panel opens after dwell, and the top-right indicator asks for `BEASTTAGXR_TOKEN`
- [ ] With a real JWT, `token_claims` logs subject, issuer, audience and expiry, and never the token (`grep` the logs for its first characters)
- [ ] `BEASTTAGXR_TOKEN=expired`: the startup health probe logs `authentication_rejected` before any tag is seen, all rings are unavailable, no panel opens, and the indicator asks to reauthenticate and restart

### Device data

- [ ] Tag 0 (laser cutter): green ring, and after dwell a panel titled "Laser Cutter" with status "Available", four fields and "Updated 2026-11-09 11:40:00Z"
- [ ] Tag 1 (3D printer): amber ring and status "Filament low"
- [ ] Tag 2 (compressor): red ring; "Pressure" and "Operating hours" show an amber `Invalid`; `field_invalid` is logged twice
- [ ] Tag 3 resolves to the same laser cutter: the mock logs only one `GET /devices/laser-cutter`
- [ ] Tag 7 (notice board, no name): blue ring, panel titled "Tag 7"
- [ ] Tag 4 (unbound): warning ring; panel "Unavailable" with reason "Tag 4 is not registered"
- [ ] Tag 5 (slow device): pulsing gray ring and no panel while loading; after about 3 s, "Service timed out"; after about 10 s more it is retried automatically
- [ ] Tag 6 (broken response): "Invalid service response"; `request_failed` logs `device.status is required`
- [ ] A selected tag whose panel was dwell-opened while loading shows its panel as soon as the data arrives
- [ ] `R` on a live tag shows "Refreshing tag N", keeps the data visible, and the mock logs a new device request
- [ ] Stopping the mock service, then pressing `R` on a live tag: the data stays and a "Refresh failed" notification appears
- [ ] Starting the client before the mock service: rings recover within about 10 s once the service is up
- [ ] Detection, rendering and selection stay fluid while requests time out
- [ ] Shutdown (`Q`) during a slow request exits promptly with status 0
- [ ] `renderer_ready` logs `fallback_font` as the DejaVu Sans path (or `""` with `hud.fallback_font: "none"`)
- [ ] A formatted value containing ✓ (U+2713) and ☕ (U+2615) shows both symbols at the size of the surrounding text with Fira Sans as `hud.font`; with `hud.fallback_font: "none"` both show as `?`
- [ ] Symbols stay correctly sized after the window moves to the VITURE display (fonts rescale)

### Status dot, center marker and HUD area

- [ ] With no tag in view, the dot at the top left of the safe area pulses about once per second
- [ ] With the mock running, the dot turns from gray to green within a second of startup (`server_state_changed` `reachable`)
- [ ] Stopping the mock turns the dot amber within one `network.health_interval_ms`; restarting it turns it green again
- [ ] Without `BEASTTAGXR_TOKEN` the dot is amber and `--log-level debug` shows no `/health` requests; with `expired` it is red
- [ ] Covering the camera does not stop the pulse; unplugging it stops the pulse before the camera error appears
- [ ] The crosshair sits at the mapped frame center: a tag placed on it is selected, and it moves with offset and scale in calibration
- [ ] Faint corner brackets mark the safe area; `hud.show_safe_area: false` and `hud.show_center_marker: false` hide them
- [ ] In calibration, `Tab` shows `[HUD area]`; arrows move and Shift+arrows resize the outline; `R` restores it; `Tab` returns to `[mapping]`
- [ ] `Enter` prints a fragment with the new `hud_safe_area`; `Escape` restores both the area and the mapping
- [ ] On the VITURE, the HUD area can be fitted to the comfortably visible part of the display

### Demonstration camera feed

- [ ] `V` shows the greyscale feed behind the HUD with a "Camera feed on" notification; `V` again hides it ("Camera feed off"); `camera_feed_toggled` is logged
- [ ] Rings sit on the printed tags in the feed; with `flip_x` the feed is mirrored consistently
- [ ] Rings, labels, the panel and notifications stay readable over the feed at the default brightness; `hud.camera_feed_brightness` changes it
- [ ] Unplugging or covering-and-stalling the camera hides the feed instead of freezing it
- [ ] `--camera-feed` (or `hud.camera_feed: true`) starts with the feed on; `C` shows the dimmer calibration preview and leaving calibration restores the feed state
- [ ] Sharing the VITURE display in a Zoom call shows the feed, rings and panel to remote viewers

### Real service (HTTPS)

- [ ] Against the real HTTPS service, certificate and hostname verification succeed and the panels match the service data
- [ ] The real service answers `GET /health`; the dot is green
- [ ] A redirecting endpoint is reported as "Redirect rejected" and is not followed

## S4T backend (D-106 to D-114)

Start the S4T mock: `scripts/mock-service.bb` (Keystone on 5001, Twin API on
8892). Unless stated otherwise, run
`BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev build/beasttagxr --config config/beasttagxr.mock.json --camera /dev/videoN`.

### Login

- [ ] `credentials_status` logs presence only; `login_succeeded` logs user `glasses`, the project id, roles and `expires_at`; a "Logged in as glasses" notification appears
- [ ] `grep gAAAA` and `grep glasses-dev` over the client log find nothing
- [ ] Without the variables: `network_disabled` `no_credentials`, the indicator asks for `BEASTTAGXR_USERNAME`, and the status dot is amber
- [ ] `BEASTTAGXR_PASSWORD=wrong`: `authentication_rejected`, "Login rejected", no panels, the indicator says to check the credentials and restart
- [ ] Credentials without `network.keystone.project`: startup exits with status 2
- [ ] Mock started after the client: "Logging in..." until the mock is up, then the login succeeds within about 30 s
- [ ] `scripts/mock-service.bb --token-ttl 90`: a second `login_succeeded` follows about 45 s after the first, with no gap in the data
- [ ] `curl -X POST http://127.0.0.1:5001/mock/revoke-all` with a panel open: the next request logs `token_rejected`, "Logging in..." shows briefly, the panel stays, and the data reloads after the new login

### Twins

- [ ] `network_ready` logs `mapped_markers` 4 and `short_id_lookup` true
- [ ] Tag 0 (cnc-mill-01): blue ring, status "Pending", "Spindle speed setpoint rpm 1500 -> 1800 rpm"; the mock logs no `by-short-id` request for tags 0–3
- [ ] Keep tag 0 selected: the mock logs a `/status` request about every 2 s; after about 30 s "1800 rpm" and a green ring "In sync" appear without `R`, and the requests stop
- [ ] Select another tag while tag 0 is pending: polling of tag 0 stops
- [ ] Tag 3 resolves to the same twin; the mock logs one `/status` request for both
- [ ] Tag 1 (printer-3d): green, "In sync"
- [ ] Tag 2 (compressor): amber ring, "Unconfirmed", "Pressure bar 6.5 -> 8 bar"
- [ ] Tag 7 (notice-board): read-only; its preset is disabled with "Read-only twin"
- [ ] Tag 4: "Unavailable", reason "no twin with this short id" (looked up: tag 4 is not mapped)
- [ ] Tag 5: loading, then "Service timed out"; tag 6: "Invalid service response"
- [ ] Tag 8 (cnc-mill-02, never reported, `null` revision): no fields, "In sync"; "Coolant off" and "Spindle 900 rpm" are enabled, "Manual mode" shows "Not allowed: mode" and "Withdraw speed" "Nothing to withdraw"
- [ ] With `"s4t_short_id_lookup": false`: tag 4 shows "Marker not registered" at once and the mock logs no lookup; `R` does nothing

### Actions

- [ ] Tag 0, "Coolant off": `Accepted: Waiting for the device`; "Coolant on Yes -> No" while pending, then "No" after about 3 s without `R` (the spindle may still be pending)
- [ ] Tag 0, "Manual mode": "Mode auto -> manual", then "manual" after about 4 s
- [ ] Tag 0, "Withdraw speed" while the speed is pending: `Done: Withdrawn`; the arrow disappears and "Withdraw speed" becomes disabled with "Nothing to withdraw"
- [ ] Tag 1, "Nozzle 300 C" is disabled with "Out of range: nozzle_temp_c"
- [ ] Tag 1, "Withdraw fan": `Done: Withdrawn`
- [ ] Tag 8, "Coolant off": red "Failed: Device has not reported yet"
- [ ] Tag 2, "Stop": accepted; the property shows `Yes -> No` and never converges (the mock has no convergence for it); the ring stays amber and polling continues only while "Stop" is pending (about 60 s)
- [ ] A refusal: `curl` a `POST /desired` with `{"properties": {"spindle_speed_setpoint_rpm": 5000}}` returns `422` with `details`; the client never sends it because the preset would be disabled
- [ ] The audit log's `subject` is `glasses` and `action_completed` has a `correlation_id`

## Phase 3: mock actions

Same setup as phase 2. The mock keeps device state in memory, so restart it
to start over. Device versions and statuses below assume a fresh mock.

### Menu and styling

- [ ] Tag 0 (laser cutter): the panel lists "Start test", "Stop test" and "Log daily inspection", with the first highlighted and the footer hint "Up/Down, Enter: run"
- [ ] "Start test" and "Stop test" have an amber bar and `!` (command); "Log daily inspection" has neither (acknowledge)
- [ ] "Stop test" is dimmed with "No test running"
- [ ] Down/Up (and Tab/Shift+Tab) move the highlight and wrap around; with the panel closed they do nothing
- [ ] Tags 2 and 7: the compressor shows two actions (one disabled, "Pressure too high"); the notice board has no menu and no hint
- [ ] Dwell never invokes anything: the mock logs no `POST` while tags are only looked at

### Invocation

- [ ] Enter on "Start test": the row shows "Sending..." then "Accepted: Test running"; a green notification "Laser Cutter: Start test - Accepted: Test running" appears; the mock logs a `new` action and a following `GET /devices/laser-cutter`
- [ ] After the refresh the ring turns blue, the status is "Test running", "Start test" is disabled and "Stop test" is enabled; the highlight stays on the same action
- [ ] Enter on "Stop test" works without a `409` (the refresh rebound the version); the status returns to "Available"
- [ ] Enter on a disabled action shows "Action disabled: <reason>" and the mock logs no `POST`
- [ ] Tag 1 (3D printer), "Pause print": the row and notification show "Failed: Printer is changing layers; try again" in red
- [ ] Tag 1, "Request filament": after about 3 s the row shows "Unknown outcome - Enter to retry" in amber, and the notification never reports success
- [ ] Enter again on "Request filament": the mock logs `replayed` with the same key, and the row shows "Accepted: Filament ordered"
- [ ] Activate "Request filament" (on a fresh mock), then turn to another tag before it times out: the notification names "3D Printer"
- [ ] Enter twice quickly on the same device: the second shows "An action is already pending on ..."
- [ ] Cover the selected tag (LOST) and press Enter: "Tag lost: action not sent", no `POST`
- [ ] After running an action, restart the mock (versions reset) and press Enter on an enabled action without refreshing: a `409` "Device state has changed; refresh and retry" failure, followed by a refresh

### Audit log

- [ ] `action_requested` and `action_completed` (component `action`) include subject, device id and name, action id, instance id, client request id, site/family/tag, requested_at, outcome, HTTP status, device version and latency
- [ ] `client_request_id` values are lowercase UUIDv7 (`xxxxxxxx-xxxx-7xxx-[89ab]xxx-xxxxxxxxxxxx`) and the retry reuses the original one
- [ ] `BEASTTAGXR_TOKEN` never appears in the logs
