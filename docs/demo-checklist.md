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
- [ ] With `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD` set, only their presence is logged, never the values
- [ ] `--require-auth` without the variables exits with status 2

## Phase 2: REST panel display

Start the S4T mock first: `scripts/mock-service.bb` (it logs every request to
stderr). Print tags 0–8 with `--site building-a`. Unless stated otherwise, run
`BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev build/beasttagxr --config config/beasttagxr.mock.json --camera /dev/videoN`.
The btxr items of this section were removed with that protocol (D-116); the
per-tag data checks are in the S4T section below.

### Configuration and authentication

- [ ] `--base-url http://example.org` exits with status 2 and explains the HTTPS policy
- [ ] `--base-url http://127.0.0.1:8892` without `--dev-network` exits with status 2
- [ ] A configuration that still sets `network.protocol` exits with status 2 and says the key was removed

### Device data

- [ ] A selected tag whose panel was dwell-opened while loading shows its panel as soon as the data arrives
- [ ] `R` on a live tag shows "Refreshing tag N", keeps the data visible, and the mock logs a new `/status` request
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
- [ ] Without the credentials the dot is amber, but `--log-level debug` still shows `/health` requests (the endpoint needs no token); with a wrong password it is red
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
- [ ] Tag 0 (cnc-mill-01): blue ring, status "Pending", control "Spindle speed setpoint 1500 -> 1800 rpm"; the mock logs no `by-short-id` request for tags 0–3
- [ ] Keep tag 0 selected: the mock logs a `/status` request about every 2 s; after about 30 s "1800 rpm" and a green ring "In sync" appear without `R`, and the requests stop
- [ ] Select another tag while tag 0 is pending: polling of tag 0 stops
- [ ] Tag 3 resolves to the same twin; the mock logs one `/status` request for both
- [ ] Tag 1 (printer-3d): green, "In sync"
- [ ] Tag 2 (compressor): amber ring, "Unconfirmed", control "Pressure 6.5 -> 8 bar"
- [ ] Tag 7 (notice-board): "Controls  Read-only"; "Display on" and "Message" are dimmed; Left/Right show "Display on: Read-only twin" and nothing changes
- [ ] Tag 4: "Unavailable", reason "no twin with this short id" (looked up: tag 4 is not mapped)
- [ ] Tag 5: loading, then "Service timed out"; tag 6: "Invalid service response"
- [ ] Tag 8 (cnc-mill-02, never reported, `null` revision): no fields, "In sync"; controls "Spindle speed setpoint - rpm" and "Coolant on -"; Delete shows "Nothing to withdraw"
- [ ] With `"s4t_short_id_lookup": false`: tag 4 shows "Marker not registered" at once and the mock logs no lookup; `R` does nothing

### Controls (phase 5, D-117 to D-119)

- [ ] Tag 0: the panel lists 15 sensor fields in two columns and five controls ("Run", "Mode", "Spindle speed setpoint", "Feed override", "Coolant on"); none of the five appears among the fields
- [ ] The footer reads "Up/Down  Left/Right: change  Enter: send  Del: withdraw  Esc: close"; the hint under the list follows the highlight, for example "Spindle speed setpoint. 800-3000 rpm, step 50"
- [ ] Tag 0, Right on "Spindle speed setpoint" (pending at 1800): the row shows "[1850 rpm]" in the draft colour with a bar, the hint "Now 1500 -> 1800 rpm. Enter: send", and the ring a padlock; the mock logs no request
- [ ] Shift+Right steps 500 rpm; holding Right repeats and stops at "[3000 rpm]"; Left back to 1800 removes the brackets and the padlock
- [ ] Enter with a draft: "Sending...", then a notification "cnc-mill-01: Spindle speed setpoint - Accepted: Waiting for the device"; the draft disappears and the row shows `1500 -> 1850 rpm` until the mock converges. The mock logged `{"properties": {"spindle_speed_setpoint_rpm": 1850}}` with a single property
- [ ] Enter without a draft does nothing (no request, no notification)
- [ ] Tag 0, Right on "Mode" cycles auto → manual → maintenance → auto without any request; Enter on "[manual]" sends only `manual`, which converges after about 4 s
- [ ] Tag 0, "Coolant on": Right shows "[No]"; Enter: `Yes -> No`, then "No" after about 3 s
- [ ] Drafts on two rows: move the highlight away and back; both drafts stay. Enter sends only the highlighted one
- [ ] Escape with drafts: the panel closes, `panel_closed` logs `drafts_discarded` true; after dwell the panel reopens without drafts
- [ ] Edit lock: with a draft, turn so another tag is clearly closer to the centre for several seconds; the selection and panel stay, and the ring keeps its padlock. Without a draft the selection moves after about 1 s
- [ ] Forgotten draft: leave a draft on one row, highlight another, and look at another tag; the panel stays until Escape. The padlock and the draft colour make the reason visible
- [ ] Cover the locked tag past the lost grace: the selection moves on and `drafts_discarded` is logged
- [ ] Tag 0, Delete on "Spindle speed setpoint" while pending: `Done: Withdrawn`; the arrow disappears. Delete again: "Spindle speed setpoint: Nothing to withdraw" without a request
- [ ] Tag 0, Enter on a draft, then Enter or Delete on the same row before the answer: "still waiting for the last request"; another row can still be sent
- [ ] Tag 1, "Nozzle temp": steps of 5 from 205.5 (210.5, 215.5, ...), capped at 280
- [ ] Tag 8, a coolant draft and Enter: red "Failed: Device has not reported yet"; the draft stays, and Enter sends it again
- [ ] Tag 9 (machining-cell): fields in two columns, "Alarm text" and "Alarm code" first in amber, and "+6 more"; "Controls" shows "1/11" and a mark below the six visible rows
- [ ] Tag 9: Down through all rows scrolls the window (marks above and below, "7/11", ...) and wraps to the top; "Operator note" shows "Text input not supported" and "Spindle override" "No range" in the hint, and Left/Right on them only notify
- [ ] Tag 9, "Chuck pressure": steps of 0.2 bar without rounding noise (6.7, 6.9, ...); "Work offset" cycles 54 → 55 → 56 → 57
- [ ] A refusal: `curl` a `POST /desired` with `{"properties": {"spindle_speed_setpoint_rpm": 5000}}` returns `422` with `details`; the client never sends it because Left/Right stop at the bounds
- [ ] The audit log's `subject` is `glasses`; `action_requested` and `action_completed` carry `operation` (`set` or `withdraw`), `property`, `value` and, when completed, a `correlation_id`
- [ ] A configuration with `network.s4t_actions` exits with status 2 and says the key was removed

## Phase 3: mock actions

The btxr action items were removed with that protocol (D-116); action
invocation against the S4T mock is in the S4T section above. These still
apply:

- [ ] Dwell never invokes anything: the mock logs no `POST` while tags are only looked at
- [ ] Down/Up (and Tab/Shift+Tab) move the highlight and wrap around; with the panel closed they do nothing
- [ ] Cover the selected tag (LOST) with a draft and press Enter: "Tag lost: not sent", no `POST`; the draft stays

### Audit log

- [ ] `action_requested` and `action_completed` (component `action`) include subject, device id and name, operation, property, value, client request id, site/family/tag, requested_at, outcome, HTTP status, device version and latency
- [ ] `client_request_id` values are lowercase UUIDv7 (`xxxxxxxx-xxxx-7xxx-[89ab]xxx-xxxxxxxxxxxx`) and the retry reuses the original one
- [ ] Neither the Keystone token nor `BEASTTAGXR_PASSWORD` appears in the logs
