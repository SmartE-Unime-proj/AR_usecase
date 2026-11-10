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
- [ ] Arrow keys, Shift+Left/Right, `F` and `R` change the mapping immediately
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

## Phase 2+: REST panel display and mock actions

Added when those phases are implemented.
