# BeastTagXR Specification

## 1. Purpose

BeastTagXR is a lightweight native C++ application for VITURE Beast XR glasses. It:

1. Captures video from the glasses’ standard V4L2 camera.
2. Detects AprilTag markers in the current camera frame.
3. Maps detected tag locations approximately onto a 2D HUD.
4. Resolves tag identifiers to devices through an authenticated REST service.
5. Displays device information and typed actions.
6. Allows interaction through keyboard input.

The VITURE display is treated as a standard video output. The application presents a borderless fullscreen window on that output while VITURE Smooth Follow keeps the display centered in the user’s field of view.

BeastTagXR does not initially provide spatially registered augmented reality. Its annotations indicate the approximate visual direction of tagged objects.

---

## 2. Terminology

### 2.1 Observation

A single AprilTag detection in one processed camera frame.

### 2.2 Confirmed marker

A marker identity that has satisfied temporal confirmation requirements.

### 2.3 Marker identity

A scoped identifier consisting of:

```text
site-id / tag-family / tag-id
```

Example:

```text
building-a / tag36h11 / 125
```

### 2.4 Device

The logical resource to which a marker resolves.

Multiple observations or markers may resolve to the same device.

### 2.5 Selected marker

The confirmed marker currently chosen for the expanded information panel.

### 2.6 HUD mark

A status-colored ring indicating the approximate position of a confirmed tag.

### 2.7 Action

A write the user makes from the panel. Since phase 5 (section 10, D-117)
every action is a control: setting one property of a twin to a value the
service allows, or withdrawing a value set earlier.

### 2.8 Control

A panel row for one property the service allows this token to set on this
twin (the twin's `allowed` rules, `docs/api-s4t.md` 5). Its type comes from
the rule: toggle (boolean), choice (enumerated values) or number (bounded
range).

### 2.9 Draft

A value picked on a control with Left/Right but not sent yet.

---

## 3. Scope

### 3.1 Prototype scope

The initial prototype shall include:

- Linux support
- Wayland operation
- V4L2 camera capture
- YUV422 camera format
- AprilTag detection
- Temporal detection confirmation
- Tracking of tag center positions in image coordinates
- Approximate camera-to-HUD mapping
- Interactive calibration of HUD scale and offset
- Up to five simultaneously confirmed tags
- One expanded device panel
- Center-target selection
- One-second selection hysteresis
- Dwell-based panel opening
- Keyboard input
- Common input abstraction (input adapters)
- Authenticated HTTPS REST access
- Static pre-issued JWT authentication
- In-memory caching
- Typed, bounded device data
- Controls built from the service's typed allowlist (section 10)
- Control writes against a mock service
- Structured JSON logging
- CLI diagnostics
- Meson build files
- Formal REST API specification
- Ordinary webcam support for development

The prototype is delivered incrementally according to the phases in section 22.  In
particular, the Phase 1 demonstration does not require REST access or actions;
those are required only for the completed prototype acceptance criteria.

### 3.2 Deferred features

The following are deferred:

- Persistent caching
- Android support
- Multiple expanded panels
- Head-tracking integration
- Markerless object recognition
- Real operational equipment control
- Extended recording and replay tooling
- Graphical laptop operator interface
- Automatic window placement on the VITURE output
- Full camera-to-eye calibration
- Depth-dependent HUD correction
- Configurable keyboard bindings
- Calibration persistence by runtime file writing
- Extended recording tooling

### 3.3 Explicit non-goals

The initial system does not provide:

- Spatially registered AR
- World locking
- Stereoscopic rendering
- Eye tracking
- Precise object localization in the user’s visual field
- Accurate physical alignment between the HUD mark and the real tag
- General-purpose JSON rendering
- General-purpose web content rendering
- Arbitrary server-provided URLs or HTTP methods
- State-changing commands triggered by dwell
- Safety-critical machine control
- Uploading camera frames to the remote service
- Long-term unattended service operation

---

## 4. Pose and Depth Estimation

Pose and depth estimation are deferred research. A future implementation may
derive camera-relative pose from known tag size, camera calibration, and tag
corners. It will still require camera-to-eye/display calibration for accurate
HUD alignment and does not by itself provide spatial AR.

---

## 5. User Experience

### 5.1 Display model

The normal glasses display shall contain:

- A black background
- Status-colored tag rings
- Tag IDs
- One expanded information panel
- A straight leader line between the selected ring and panel
- Dwell progress
- Transient notifications
- Global connection or authentication indicators when necessary

The camera feed shall not normally be displayed.

A camera-preview mode may be used during configuration or calibration.

For demonstrations shown to remote viewers, the operator may enable a
greyscale camera feed behind the HUD. It is off by default and is drawn
through the camera-to-HUD mapping, so rings sit on the tags in the image.

### 5.2 Window behavior

The application shall open a borderless fullscreen SDL3 window.

For the initial prototype:

- The user is responsible for moving the window to the VITURE output.
- BeastTagXR shall not invoke `wlr-randr`.
- BeastTagXR shall not assume ownership of compositor configuration.
- The primary monitor remains available for terminals, logs, and other applications.
- Automatic output selection may be added later.
- Manual output or window placement remains the authoritative fallback.

The initial target environment is Wayland under the River compositor.

### 5.3 Resolution independence

The reference display mode is:

```text
3840 x 2160 at 30 Hz
```

The HUD shall use logical coordinates rather than hard-coded pixels.

UI scale shall be:

- Configurable in the JSON configuration
- Applied at startup

The renderer shall define a normalized HUD coordinate space:

```text
x: 0.0 to 1.0
y: 0.0 to 1.0
```

### 5.4 Tag marks

Every confirmed marker shall be represented by:

- A ring centered on its mapped HUD position
- The numeric tag ID
- A color determined by device severity
- An optional dwell-progress arc
- An off-screen arrow when the mapped position lies outside the safe area

A ring is deliberately used instead of a transformed tag rectangle because the mapping is approximate.

### 5.5 Panel placement

The expanded panel is fixed at top center. It does not follow the tag. Other
anchors and panel-placement rules are deferred.

### 5.6 Leader line

A straight line shall connect the selected marker ring to the center of the panel.

Rendering order shall be:

1. Background
2. Leader line
3. Marker rings and arrows
4. Panel background
5. Panel text and controls
6. Notifications and global status

The panel is therefore drawn over the line, preventing the line from crossing visible text.

### 5.7 Status colors

The client controls the color palette.

The initial semantic severities are:

| Severity | Default presentation |
|---|---|
| `normal` | Green |
| `info` | Blue |
| `warning` | Amber |
| `critical` | Red |
| `unknown` | Gray |

Color shall not be the only signal. Where space permits, the panel shall also show a textual status label.

### 5.8 Panel states

A marker has only these visible states in the prototype:

- `loading`
- `live`
- `unavailable`
- `lost`

`loading` is indicated on the marker but does not create an expanded data panel
until sufficient information is available. `unavailable` covers network,
authentication, and response-validation failures; details are logged but not
represented as separate UI states. Previously valid device data may remain
visible while a refresh is pending, but the prototype has no stale-data state or
automatic refresh cadence.

**S4T variant (D-114).** While the selected twin has a pending desired value,
the client fetches it again every `network.s4t_poll_interval_ms` until the
value settles.

`loading` uses a pulsing neutral ring. `unavailable` uses a neutral warning
ring; `lost` uses the same ring with a lost indicator.

There is no pinned state in the prototype. The one exception is the edit
lock of section 8.6: while the panel holds a draft, the selection stays on its
marker.

### 5.9 Panel contents

The expanded panel shall show:

- Device name, if available
- Scoped tag identity
- Device status
- Bounded list of typed data fields (sensors): the reported values that are
  not controls. Alarm and invalid fields come first in the warning colour.
  More than eight fields are laid out in two columns. At most 24 are shown;
  the rest are summarized as "+N more".
- Last update time, if supplied
- Controls (section 10), with the highlighted control's description and
  range on a hint line beneath it
- Current request state per control

The compact marker label shall show:

- Numeric tag ID
- Status through ring color

### 5.10 Marker disappearance

When a selected tag is no longer detected:

1. Its panel remains visible during a one-second grace period.
2. The panel enters the `lost` state.
3. No replacement is selected during that grace period.
4. If the tag returns, normal operation resumes.
5. If it does not return, the panel disappears.
6. Selection may then move to another confirmed marker.

The grace duration shall be configurable.

---

## 6. Camera-to-HUD Mapping

### 6.1 Mapping objective

The mapping is intended to make marks feel visually associated with detected objects.

It is not expected to produce exact physical registration.

### 6.2 Base mapping

Let the detected tag center be:

```text
camera_x
camera_y
```

After normalization to the detection camera region:

```text
normalized_x = (camera_x - roi_left) / roi_width
normalized_y = (camera_y - roi_top) / roi_height
```

Let `raw_x` and `raw_y` be:

```text
raw_x = normalized_x * scale + offset_x
raw_y = normalized_y * scale + offset_y
```

The configured safe area is `[left, top, width, height]`.  The final unclamped
HUD coordinates are:

```text
hud_x = safe_left + raw_x * safe_width
hud_y = safe_top + raw_y * safe_height
```

Off-screen testing uses these unclamped coordinates.  A visible ring uses them
unchanged when they lie within the safe area; otherwise it is replaced by the
boundary arrow described in section 6.6.  Coordinates are never silently
clamped into a ring position.

### 6.3 Configuration model

```json
{
  "mapping": {
    "hud_safe_area": [0.05, 0.05, 0.90, 0.90],
    "scale": 1.0,
    "offset": [0.0, 0.0],
    "flip_x": false,
    "nominal_distance_m": 1.5
  }
}
```

Coordinates are normalized.

### 6.4 Calibration mode

The application shall provide a special calibration mode before normal operation.

Calibration mode shall:

- Show the camera preview or tag location diagnostics
- Detect a calibration tag
- Display the mapped HUD ring
- Allow adjustment of uniform scale
- Allow adjustment of horizontal offset
- Allow adjustment of vertical offset
- Allow horizontal flipping
- Display the resulting configuration values
- Allow the values to be saved or copied into the JSON configuration

The first implementation uses keyboard controls and applies its changes in
memory immediately.  It may print a JSON configuration fragment for manual
copying; writing the configuration file is deferred.  Per-axis scale and
vertical flipping are deferred until calibration data shows they are necessary.

Suggested controls:

| Input | Effect |
|---|---|
| Arrow keys | Adjust offset |
| `Shift` plus left/right | Adjust uniform scale |
| `F` | Toggle horizontal flip |
| `R` | Reset mapping |
| `Enter` | Accept calibration |
| `Escape` | Cancel |

### 6.5 Nominal-distance limitation

Calibration shall be optimized for a nominal distance of approximately 1.5 metres.

Documentation shall state that alignment error may increase at substantially shorter or longer distances because the application does not compensate for camera-to-eye parallax.

### 6.6 Off-screen markers

If a mapped tag lies outside the configured safe area:

- The ring is replaced by an arrow at the safe-area boundary.
- The arrow points toward the unclamped mapped position.
- The tag ID remains visible if space permits.
- The arrow retains the device severity color.

---

## 7. Tag Detection

### 7.1 Tag family

The initial tag family shall be:

```text
tag36h11
```

Reasons:

- Large ID space
- Strong error characteristics
- Common AprilTag support
- Appropriate for newly created marker installations

The family shall be configurable, but the prototype need only instantiate one family at a time.

### 7.2 Physical assumptions

The initial operating assumptions are:

- Tag size: approximately 50 mm
- Distance: approximately 1 to 2 metres
- Tags are stationary
- Tags may be dirty
- Tags may be partially occluded
- Up to five tags may be visible
- Camera and tags are not expected to move rapidly relative to each other

The final printed tags should include a quiet white border and use a non-glossy surface where possible.

### 7.3 Capture region

Detection shall operate over a configurable camera region of interest.

The implementation may initially process the full configured region.

The architecture shall permit later:

- Frame downscaling
- Multiple regions
- Adaptive regions
- Separate detection and preview resolutions

### 7.4 Temporal confirmation

A marker shall become confirmed when detected in at least two of the last three processed frames.

This policy prioritizes quick appearance while rejecting isolated detections.

The values shall be configurable:

```json
{
  "detection": {
    "confirmation_hits": 2,
    "confirmation_window": 3,
    "lost_grace_ms": 1000
  }
}
```

### 7.5 Detection confidence

The detector shall retain:

- Tag family
- Tag ID
- Corner coordinates
- Center coordinates
- Hamming correction count
- Decision margin
- Frame sequence number
- Capture timestamp

The prototype shall use permissive defaults to prioritize fast appearance, while exposing minimum decision margin and maximum Hamming correction as configuration settings.

Low-confidence detections shall be logged.

### 7.6 Position tracking

The tracking subsystem shall maintain a short-lived track for each scoped marker identity.

It shall smooth or stabilize:

- Tag center

The initial implementation may use an exponential moving average for the center:

```text
smoothed = alpha * current + (1 - alpha) * previous
```

The value of `alpha` shall be configurable.

Tracking is used for visual stability and selection. It does not imply physical pose tracking.

A non-selected confirmed track expires when it has no accepted observation for
`track_expiry_ms`, which defaults to 500 ms.  Expiry removes its HUD mark and
does not create a `lost` panel.  The selected track instead uses the configured
`lost_grace_ms` policy in section 8.5.  A new observation after expiry must pass
temporal confirmation again.

### 7.7 Capacity

The prototype shall support at most five active confirmed marker identities.

Unconfirmed identities do not consume this capacity. If more than five
confirmed identities are eligible, prefer markers closer to the image center,
then higher-confidence detections when distances are similar, and log that
capacity was exceeded.

---

## 8. Selection and Dwell

### 8.1 Center-target selection

Selection is based on the tag center’s Euclidean distance from the camera-frame center.

For normalized coordinates:

```text
distance = sqrt((x - 0.5)^2 + (y - 0.5)^2)
```

The marker with the lowest distance is the selection candidate.

This is called center-target selection, not gaze tracking.

### 8.2 Selection hysteresis

A candidate replaces the current selected marker only if:

- It remains the best candidate for one continuous second.
- It is at least 10 percent closer to the center than the current selection.

Both values shall be configurable.

The 10 percent margin prevents rapid switching between neighboring markers.

When there is no current selection, the closest confirmed marker becomes
selected immediately. The challenger delay applies only to replacement. Dwell
begins after selection, so the first panel can open after one continuous dwell
interval rather than after both timers.

### 8.3 Dwell behavior

Dwell has only one purpose in the prototype:

- A one-second center dwell opens or focuses the selected marker’s information panel.

Dwell shall never:

- Activate a menu item
- Send a REST action
- Send a command
- Confirm an equipment-control operation

### 8.4 Dwell feedback

The selected ring shall show radial progress.

If the selected marker changes or becomes lost, dwell progress resets
immediately. A challenger changing while hysteresis retains the current
selection does not reset its dwell progress.

No decay or tolerance period is required in the prototype.

### 8.5 Lost selection

If the selected marker disappears:

- Selection remains bound to it for the lost grace period.
- Its panel remains visible with a lost indicator.
- Another marker is not selected until the grace period expires.
- A returning observation restores the previous selection without requiring another dwell.

### 8.6 Edit lock

While any control of the selected marker's panel holds a draft (section
10.3), the selection does not move to another marker: challenger hysteresis
(8.2) is suspended and a challenger is not tracked. The ring shows a lock
mark. The lock ends when the last draft is sent or dropped, when the panel is
closed with `Back`, or when the lost grace period (8.5) expires; drafts are
discarded in the last two cases. Losing the marker for less than the grace
period keeps the drafts. Amendment D-118.

---

## 9. Input System

### 9.1 Common actions

All input adapters shall emit one of two mode-specific action types:

```cpp
enum class InputAction {
    NextItem,
    PreviousItem,
    Activate,
    Back,
    Refresh,
    EnterCalibration,
    ToggleCameraFeed,
    ExitApplication,
    // Phase 5 (D-117): edit the highlighted control's draft.
    IncreaseValue,
    DecreaseValue,
    IncreaseValueLarge,
    DecreaseValueLarge,
    Withdraw
};

enum class CalibrationAction {
    OffsetLeft,
    OffsetRight,
    OffsetUp,
    OffsetDown,
    IncreaseScale,
    DecreaseScale,
    ToggleFlipX,
    Reset,
    Accept,
    Cancel
};

using InputEvent = std::variant<InputAction, CalibrationAction>;
```

The normal HUD handles `InputAction`; calibration mode handles
`CalibrationAction`. An event inappropriate for the active mode is ignored. All
adapters use `InputEvent`.

### 9.2 Keyboard

The prototype shall support keyboard input.

Suggested bindings:

| Key | Action |
|---|---|
| Down or Tab | `NextItem` |
| Up or Shift+Tab | `PreviousItem` |
| Enter or Space | `Activate` |
| Escape or Backspace | `Back` |
| Right / Left | `IncreaseValue` / `DecreaseValue` |
| Shift+Right / Shift+Left | `IncreaseValueLarge` / `DecreaseValueLarge` |
| Delete | `Withdraw` |
| R or F5 | `Refresh` |
| V | `ToggleCameraFeed` (demonstration feed, section 5.1) |

Holding Left or Right repeats it; auto-repeat is ignored for every other key
so that `Activate` and `Back` never fire twice.

In calibration mode, arrow keys emit offset actions, Shift plus left/right emit
scale actions, `F` toggles horizontal flip, `R` resets, Enter accepts, and
Escape cancels.

Keyboard bindings are fixed in the prototype.

### 9.3 VITURE glasses buttons

The glasses' buttons are not an input source. Testing showed that they report
nothing to the host: no Linux input device and no HID reports, and the vendor
SDK delivers no notifications for them. They only change device settings such
as brightness and volume (decision D-096).

The architecture keeps an input-adapter interface. Any later input source
shall translate its events into the same `InputEvent` values used by the
keyboard.

---

## 10. Controls

Amended for phase 5 (D-117). The earlier menu of at most four parameterless
actions, configured as presets (D-109, D-111), is replaced by controls built
from the twin's allowlist.

### 10.1 Presentation

The expanded panel contains a vertical list of controls, one per property in
the twin's `allowed` object, in the service's order.

- At most 32 controls per twin; further properties are logged and dropped.
- Up to six controls are visible at once. The list scrolls with the
  highlight; marks above and below show hidden rows, and a position such as
  `3/9` is shown when the list scrolls.
- One highlighted control. `NextItem` and `PreviousItem` move the highlight
  and wrap around.
- A property shown as a control is not repeated among the data fields.
- A row shows the label, the current value with its unit, and while the
  property is not converged, `reported -> desired`. A row with a draft shows
  the draft in a distinct colour, whether or not it is highlighted.
- The highlighted control has a hint line: the rule's description, its range
  or values, and for numbers the step.
- The label is derived from the property name; a trailing word that repeats
  the unit (such as `rpm`, or `pct` for `%`) is dropped.

### 10.2 Control types

| Rule in `allowed` | Control | `IncreaseValue` / `DecreaseValue` |
|---|---|---|
| `boolean` | Toggle | Flip the draft |
| Any type with `enum` | Choice | Next / previous value, wrapping |
| `integer` or `number` with both `min` and `max` | Number | Add / subtract the step, clamped to the range |
| `integer` or `number` without both bounds | Not editable: "No range" | - |
| `string` without `enum` | Not editable: "Text input not supported" | - |

The number step is `(max - min) / 50` rounded to the nearest of 1, 2 or 5
times a power of ten; for an integer it is at least 1 and whole. The `Large`
variants step ten times as far. A step smaller than 1 rounds the draft to its
decimal places, so repeated steps do not accumulate floating-point noise.

A twin whose token cannot write (`can_write: false`) shows its controls with
a "Read-only" note; nothing can be edited.

### 10.3 Drafts and sending

A draft starts from the property's desired value if there is one, otherwise
from its reported value. Without either, a toggle starts from `false`, a
choice from its first value and a number from `min`.

- Several controls may hold drafts at once; moving the highlight keeps them.
- A draft that equals the current value is dropped, so stepping back
  undoes it.
- `Activate` sends the highlighted control's draft as one
  `POST /twin/{uuid}/desired` with that single property. Without a draft it
  does nothing.
- A pending or unconfirmed value can be replaced: a new draft is sent like any
  other and replaces the desired value.
- `Withdraw` sends `DELETE /twin/{uuid}/desired/{property}` for the
  highlighted control when the property has a desired value, and also drops
  its draft. Otherwise it reports "Nothing to withdraw".
- While a control's own request is unanswered, that control can neither send
  nor withdraw. Other controls stay usable.
- An accepted write drops the draft. After a failure or an unknown outcome
  the draft stays, so `Activate` repeats the same request.
- `Back` closes the panel and discards every draft of the twin.
- A refresh drops drafts whose control has disappeared, is no longer
  editable, or whose value the rule no longer allows.

Dwell never edits or sends anything. `Refresh` is a fixed local input action,
not a control.

### 10.4 Confirmation policy

There is no separate confirmation dialog. A write is deliberate because it
requires:

1. Opening or focusing the panel.
2. Highlighting a control.
3. Picking a different value with Left/Right.
4. Pressing `Activate`.

A single accidental key press cannot write: `Activate` without a draft does
nothing, and a draft alone sends nothing. `Withdraw` is a single key press;
it only removes a request and does not change what the device does. This
policy applies only to the prototype and its mock service. Dangerous or
safety-critical actions are out of scope.

### 10.5 Server trust model

The client offers only what the service's `allowed` rules permit for this
token and checks drafts against them before sending (type, `min`/`max`,
`enum`, `max_length`). The service checks again and may refuse (`422`). The
client has no local allowlist of its own.

The service may not supply URLs, HTTP methods, scripts or HTML. Free text
entry, multi-property forms and arbitrary set points beyond the rules remain
deferred.

---

## 11. REST API

**Amendment (D-116).** The client implements only the S4T backend
([`docs/api-s4t.md`](api-s4t.md)). Where this section and the "S4T variant"
paragraphs differ, the S4T variant applies; the bearer-token contract described
here (`docs/api.md`) is kept for reference but no longer implemented.

### 11.1 General rules

The API shall:

- Use HTTPS
- Use JSON request and response bodies
- Require bearer-token authentication
- Use UTF-8
- Reject oversized messages
- Use a bounded typed schema
- Reject redirects
- Return structured errors

An API version prefix is optional. The reference paths below omit it because API versioning is not required for the prototype.

### 11.2 Authentication

Every protected request includes:

```http
Authorization: Bearer <JWT>
```

All marker resolution, device lookup, refresh, and action operations require authentication.

**S4T variant (D-106, D-107).** With `network.protocol: "s4t"` (the default),
the device service is the S4T Twin API ([`docs/api-s4t.md`](api-s4t.md)).
Every protected request then carries `X-Auth-Token: <token>`, where the token
comes from an OpenStack Keystone password login. The endpoints and response
formats of sections 11.3–11.8 are replaced by those of `docs/api-s4t.md`; the
bounds of 11.9 still apply. Markers are bound to twins by the configured map
`network.s4t_markers`, and looked up only when `network.s4t_short_id_lookup`
is enabled (D-113).

### 11.3 Marker resolution

#### Request

```http
GET /sites/{site_id}/markers/{family}/{tag_id}
```

Example:

```http
GET /sites/building-a/markers/tag36h11/125
```

#### Response

```json
{
  "schema_version": 1,
  "site_id": "building-a",
  "family": "tag36h11",
  "tag_id": 125,
  "device_id": "device-91",
  "binding_version": 3
}
```

No expiry is required for the binding in the prototype.  The client caches it
in memory for the process lifetime.  Device representations are cached by
`device_id`, so multiple markers resolving to one device share one lookup and
one in-memory representation.

### 11.4 Device lookup

#### Request

```http
GET /devices/{device_id}
```

#### Response

```json
{
  "schema_version": 1,
  "device_id": "device-91",
  "version": 42,
  "name": "Laser Cutter",
  "status": {
    "code": "available",
    "severity": "normal",
    "label": "Available"
  },
  "fields": [
    {
      "id": "temperature",
      "label": "Temperature",
      "type": "float",
      "value": 28.4,
      "formatted": "28.4 C",
      "minimum": 0.0,
      "maximum": 80.0
    },
    {
      "id": "ready",
      "label": "Ready",
      "type": "boolean",
      "value": true,
      "formatted": "Yes"
    }
  ],
  "updated_at": "2026-11-09T11:40:00Z",
  "actions": [
    {
      "action_instance_id": "act-7f31",
      "action_id": "test.start",
      "label": "Start test",
      "kind": "command",
      "enabled": true,
      "disabled_reason": null,
      "expected_device_version": 42
    }
  ]
}
```

### 11.5 Field types

Supported field types are:

- `boolean`
- `integer`
- `float`
- `string`

Numeric fields may include:

- `minimum`
- `maximum`

A numeric value outside its declared bounds shall cause that field to be rejected or marked invalid. The rest of the device response may remain usable if field-level validation is implemented safely.

The number of fields shall be bounded. The initial maximum is 16.

### 11.6 Action invocation

Actions shall use one fixed endpoint.

#### Request

```http
POST /action-invocations
```

#### Body

```json
{
  "action_instance_id": "act-7f31",
  "device_id": "device-91",
  "expected_device_version": 42,
  "client_request_id": "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
  "marker": {
    "site_id": "building-a",
    "family": "tag36h11",
    "tag_id": 125
  }
}
```

`client_request_id` acts as an idempotency key.

#### Success response

```json
{
  "client_request_id": "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
  "device_id": "device-91",
  "device_name": "Laser Cutter",
  "action_id": "test.start",
  "result": "accepted",
  "device_version": 43,
  "state": {
    "status_code": "starting",
    "status_label": "Starting"
  }
}
```

The server returns the resolved target name and resulting state.

### 11.7 Timeouts and ambiguous results

If an action request times out:

- The client shall report `Unknown outcome`.
- It shall not report success.
- It shall issue a device refresh.
- It may allow a retry using the same `client_request_id`.
- The server must return the previously recorded result rather than execute the action twice.

If the user selects another marker while the request is pending:

- The action continues.
- Its result appears in a transient notification.
- The notification identifies the original device.

### 11.8 Error schema

```json
{
  "error": {
    "code": "device_state_conflict",
    "message": "Device state has changed",
    "retryable": true,
    "correlation_id": "srv-83d1"
  }
}
```

Server error messages may be displayed directly in the prototype.

They remain subject to the maximum message length.

### 11.9 Defensive bounds

| Item | Limit |
|---|---:|
| Device name | 80 characters |
| Status label | 40 characters |
| Formatted field value | 40 characters |
| Data fields read | 64 |
| Data fields shown | 24 |
| Controls | 32 (6 visible) |
| HTTP response body | 64 KiB |
| Error message | 256 characters |
| Active markers | 5 |
| Request timeout | 3 seconds |
| Redirects | 0 |

Unknown JSON properties shall be ignored unless they conflict with known fields.

Missing required fields shall cause the corresponding response to be rejected.

---

## 12. Authentication and Transport Security

**Amendment (D-116).** Only the Keystone login of the "S4T variant"
paragraphs is implemented; `BEASTTAGXR_TOKEN` and the JWT handling below are
no longer used. The logging and transport rules apply to the Keystone token
and password in the same way.

### 12.1 Token provisioning

The JWT shall be supplied through an environment variable.

Default name:

```text
BEASTTAGXR_TOKEN
```

If the variable is absent, the application starts in an explicitly
unauthenticated state. It continues camera detection and HUD rendering but does
not issue protected requests, shows rings as unavailable, and does not open data
panels. A command-line `--require-auth` option may instead make a missing token
a startup failure for deployment checks.

**S4T variant (D-107).** The Keystone user name and password are supplied
through `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD`. The user domain and
project are non-secret configuration (`network.keystone`). Without both
variables the application starts unauthenticated as above; `--require-auth`
then requires both.

### 12.2 Token model

The token is:

- Pre-issued externally
- Time-limited
- Received directly by the C++ application
- Not refreshed by the application

When the token expires:

- Sensitive values are hidden.
- Action menus are disabled.
- The HUD displays a message instructing the user to reauthenticate externally.
- The application must be restarted with a new token.

**S4T variant (D-107).** The application logs in to Keystone itself and
renews the token before it expires and once after a `401` from the Twin API.
While it logs in again, cached values stay visible and requests wait. The
rules above apply when Keystone rejects the credentials, or when a token is
refused right after a successful login: values are hidden, actions disabled,
and the HUD asks the user to check the credentials and restart.

### 12.3 Validation

The client does not need to verify the JWT signature locally.

The HTTPS service is responsible for validating:

- Signature
- Expiration
- Not-before time
- Issuer
- Audience
- Authorization scopes

The client may decode non-sensitive claims for diagnostics, but it must not treat locally decoded claims as proof of authorization.

**S4T variant.** Keystone tokens are opaque. The client logs only the user
name, project id, roles and expiry from the login response, and the Twin API
validates the token on every request.

### 12.4 HTTPS policy

HTTPS is mandatory except for an explicitly configured local development endpoint.

Plain HTTP is permitted only when development mode is explicitly enabled and
the host is an IP loopback address or `localhost`.  Certificate verification
may be disabled only in that same mode.  The application rejects plaintext or
disabled verification for all other hosts.

For real services:

- Certificate verification is enabled.
- Hostname verification is enabled.
- Redirects are rejected.
- The bearer token is never forwarded to another host.

With S4T the same policy applies to the Keystone URL (`network.auth_url`).
The password is sent only to Keystone and the token only to the Twin API.

### 12.5 Logging policy

The application shall never log:

- Raw JWT
- Authorization header
- Secret environment-variable contents
- Keystone tokens, the `X-Auth-Token` and `X-Subject-Token` headers, and the
  login request body (it contains the password)

It may log:

- JWT subject
- Issuer
- Audience
- Expiration
- Whether authentication was accepted or rejected

Other API data is not redacted in the prototype. This is acceptable only for controlled demonstration environments.

---

## 13. Future live updates

WebSocket-based live device updates are deferred. The prototype uses explicit
REST lookups and refreshes only; it defines no WebSocket protocol, connection
framework, subscriptions, or event-ordering behavior.

---

## 14. Camera Capture

### 14.1 Device selection

The camera device is supplied through a command-line argument.

Example:

```text
beasttagxr --camera /dev/video2
```

Stable `/dev/v4l/by-id/` or `/dev/v4l/by-path/` paths may be used.

### 14.2 Format validation

The application requires a YUV422 capture format. It selects the configured
resolution and frame rate when available, otherwise a driver-supported YUV422
mode. It exits with an error if the device provides no YUV422 mode.

Example size override:

```text
beasttagxr \
  --camera /dev/v4l/by-id/example \
  --camera-size 1920x1080 \
  --camera-fps 30
```

### 14.3 Camera controls

The prototype shall use device defaults for:

- Exposure
- Gain
- White balance
- Focus
- Anti-flicker behavior

Manual controls are deferred.

### 14.4 Startup failure

The application shall open and initialize the camera before opening the HUD. If
camera initialization fails, it shall report the failure and exit immediately
with a nonzero status. Startup retry is deferred.

### 14.5 Runtime failure

If the camera fails after startup:

- It may render an error long enough to make the cause visible.
- It then exits with a nonzero status.
- No recovery or reconnect attempts are made in the prototype.

---

## 15. Application Architecture

### 15.1 Source layout

```text
src/
  app/
    application lifecycle
    state coordination
    configuration
    command-line parsing

  capture/
    V4L2 camera device
    format negotiation
    frame conversion

  detection/
    AprilTag adapter
    temporal confirmation
    2D marker tracking
    selection scoring

  network/
    HTTPS client
    JWT handling
    marker resolution
    device lookup
    action invocation

  hud/
    SDL3 window
    OpenGL rendering
    SDL_ttf text
    mapping and calibration
    panels and menus

  input/
    input action model
    keyboard adapter

  model/
    scoped marker identity
    detections and tracks
    device representation
    fields and actions
    errors and request states

  config/
    JSON parsing
    validation
    defaults

  diagnostics/
    structured JSON logging
```

Tests:

```text
tests/
  unit/
```

API documentation:

```text
docs/
  api.md
  configuration.md
  calibration.md
  demo-checklist.md
```

### 15.2 Dependency boundaries

The application core shall not depend directly on:

- SDL event structures
- V4L2 buffer structures
- Raw AprilTag library structures
- cpr response structures
- nlohmann JSON objects

Each external library shall be contained behind an adapter or parsing boundary.

Domain state shall use application-owned C++ types.

### 15.3 Thread model

#### Initial implementation

The initial implementation may use one main loop for SDL events, rendering,
nonblocking camera capture, and newest-frame detection at a configurable capped
rate. HTTP work remains asynchronous. This is the preferred first
implementation because it avoids cross-thread ownership and queue complexity.

#### Network worker

Owns:

- Marker-resolution requests
- Device requests
- Action requests
- Timeouts and result publication

### 15.4 Bounded work

The main loop retains only its newest capture frame. The network worker has a
bounded request queue and publishes immutable, identity-tagged results. Logs
count rejected requests. This keeps memory and latency bounded.

### 15.5 Detection scheduling

The main loop processes every newest available frame.

If detection is slower than capture:

- The previous frame is replaced.
- Latency does not accumulate.
- No explicit rate controller is required.

A configurable detection-rate limiter may be added later.

### 15.6 Error handling

Recoverable operational failures shall use typed outcomes, preferably `std::expected`.

Exceptions may be used for:

- Unrecoverable initialization failures
- Violated internal invariants
- Third-party APIs that require exceptions

Subsystems shall degrade independently:

- Camera failure: report briefly, then exit
- REST failure: continue detection and rendering
- Device lookup failure: show tag ID and unavailable state
- Cached-data refresh failure: retain any previous data or show unavailable
- Malformed response: reject atomically and log details
- Action failure: preserve prior device state

---

## 16. Rendering Technology

The HUD shall use:

- SDL3 for windowing and events
- OpenGL for rendering
- SDL_ttf for text rendering

The required character repertoire is restricted Latin.

The renderer does not need:

- Complex text shaping
- Right-to-left layout
- HTML
- Markdown
- Remote fonts

Text rendering shall still handle malformed or unsupported input safely by replacing unsupported characters.

---

## 17. Build System

### 17.1 Toolchain

Reference environment:

- Gentoo Linux
- Wayland
- River compositor
- Meson 1.12
- Clang 22 preferred
- Clang 20 or later supported
- GCC 16 may also be supported
- C++23
- System-installed dependencies

### 17.2 Build commands

```text
meson setup build
meson compile -C build
meson test -C build
```

Example release configuration:

```text
meson setup build-release --buildtype=release
meson compile -C build-release
```

### 17.3 Dependencies

Expected system dependencies include:

- SDL3
- SDL3_ttf or the appropriate SDL_ttf version compatible with SDL3
- OpenGL
- V4L2 development headers
- AprilTag library
- nlohmann/json
- cpr
- TLS backend required by cpr
- Meson
- Ninja
- Catch2 or another lightweight testing framework

No dependency download through Meson wraps is required for the reference Gentoo build.

---

## 18. Configuration

### 18.1 Configuration sources

Configuration comes from:

1. Hard-coded safe defaults
2. JSON configuration file
3. Command-line overrides

Later sources override earlier sources.

Secrets shall not be accepted through the JSON configuration.

The JWT comes only from the environment.

### 18.2 Example

```json
{
  "site_id": "building-a",

  "camera": {
    "device": "/dev/video2",
    "width": 1920,
    "height": 1080,
    "fps": 30,
    "roi": [0.0, 0.0, 1.0, 1.0]
  },

  "detection": {
    "family": "tag36h11",
    "confirmation_hits": 2,
    "confirmation_window": 3,
    "lost_grace_ms": 1000,
    "track_expiry_ms": 500,
    "maximum_active_markers": 5,
    "minimum_decision_margin": 20.0,
    "maximum_hamming": 1,
    "position_smoothing_alpha": 0.6
  },

  "selection": {
    "switch_delay_ms": 1000,
    "challenger_improvement_ratio": 0.10,
    "dwell_ms": 1000
  },

  "mapping": {
    "hud_safe_area": [0.05, 0.05, 0.90, 0.90],
    "scale": 1.0,
    "offset": [0.0, 0.0],
    "flip_x": false,
    "nominal_distance_m": 1.5
  },

  "hud": {
    "ui_scale": 1.0,
    "background": [0.0, 0.0, 0.0, 1.0],
    "fullscreen": true,
    "hide_cursor": true
  },

  "network": {
    "base_url": "https://example.invalid",
    "request_timeout_ms": 3000,
    "maximum_response_bytes": 65536,
    "allow_redirects": false,
    "verify_certificate": true
  },

  "logging": {
    "level": "info",
    "format": "json"
  }
}
```

Configuration-file and command-line changes require an application restart.
Calibration is the explicit exception: it modifies the active in-memory mapping
and may print a fragment for manual persistence.

---

## 19. Logging

### 19.1 Structured logs

Logs shall use JSON Lines, with one JSON object per line.

Example:

```json
{
  "timestamp": "2026-11-09T11:40:00.124Z",
  "level": "info",
  "component": "detection",
  "event": "marker_confirmed",
  "site_id": "building-a",
  "family": "tag36h11",
  "tag_id": 125,
  "decision_margin": 48.2,
  "hamming": 0
}
```

### 19.2 Action audit logging

Action logs shall include:

- JWT subject, if available
- Device ID
- Device name, if available
- Action ID
- Action instance ID
- Client request ID
- Scoped marker identity
- Request time
- Response status
- Resulting device version
- Latency

The raw token is never logged.

---

## 20. Testing

### 20.1 Unit tests

The project shall include only core unit tests for:

- Scoped marker identity
- Temporal confirmation
- Marker expiration
- Center-distance scoring
- Selection hysteresis
- Dwell reset
- Camera-to-HUD mapping
- Off-screen-arrow computation
- JSON schema parsing
- Configuration precedence

### 20.2 Manual demo checklist

The project shall maintain `docs/demo-checklist.md` as the sole integration and
hardware validation artifact. It shall cover camera startup with an ordinary
YUV422 V4L2 webcam, tag detection, calibration, Wayland/VITURE display
placement, REST panel display, and explicit mock action activation.

### 20.3 Prototype reliability target

The application is intended for demonstrations lasting minutes.

It is not initially required to:

- Run for an eight-hour shift
- Recover indefinitely
- Operate continuously
- Preserve state across restarts

Resource leaks and crashes during an ordinary demonstration remain defects.

---

## 21. Acceptance Criteria

The prototype is complete when it can demonstrate the following:

1. Build successfully on the reference Gentoo environment using Meson.
2. Start under Wayland and River.
3. Create a borderless fullscreen SDL3 window.
4. Allow the user to place that window manually on the VITURE output.
5. Open a camera specified through the command line.
6. Negotiate YUV422.
7. Detect up to five `tag36h11` markers.
8. Confirm a marker when seen in two of three processed frames.
9. Track the tag center in image coordinates.
10. Map confirmed tag centers into the HUD safe area.
11. Allow scale and offset calibration.
12. Display a status-colored ring and tag ID.
13. Display an off-screen arrow when necessary.
14. Select the confirmed tag closest to frame center.
15. Apply one-second selection hysteresis and a 10 percent challenger threshold.
16. Display one-second radial dwell progress.
17. Open the selected panel after dwell.
18. Resolve the scoped marker through authenticated HTTPS REST.
19. Fetch and validate a bounded device representation.
20. Display bounded Boolean, integer, float, and string fields.
21. Display the twin's allowed properties as controls, scrolling past six.
22. Navigate and edit controls through keyboard input.
23. Write to the mock service only by sending a picked value with explicit activation.
24. Never write through dwell.
25. Use a client request ID for idempotency.
26. Report pending, success, failure, and unknown outcomes.
27. Continue processing and rendering after ordinary REST failures.
28. Hide sensitive values after an authorization failure.
29. Remove the panel after the lost-marker grace period.
30. Emit structured JSON logs.
31. Never log the raw JWT.
32. Pass the core unit test suite.
33. Complete the manual demo checklist on a VITURE camera-and-display setup.

---

## 22. Delivery Phases

### 22.1 Phase 1: Foundational prototype

- Meson project
- Configuration
- SDL3/OpenGL HUD
- V4L2 capture
- AprilTag detection
- Temporal confirmation
- Mapping and calibration
- Center selection
- Dwell feedback
- Structured logging

### 22.2 Phase 2: REST integration

- JWT environment input
- Marker resolution
- Device lookup
- Typed schema validation
- In-memory cache
- Panel rendering
- Unavailable state
- Read-only device information only

Phase 2 intentionally excludes action menus and invocation.  It is complete
when a confirmed marker can produce a bounded, read-only panel or an explicit
unavailable state.

### 22.3 Phase 3: Mock actions

- Menu navigation
- Typed parameterless actions
- Fixed action endpoint
- Idempotency
- Version binding
- Pending and result notifications
- Mock-service command execution

Phase 3 accepts no more than four actions per device and does not implement
menu scrolling. Phase 5 lifts both limits (section 10).

### 22.4 Phase 4: Glasses buttons (dropped)

Investigated and dropped: the glasses' buttons report nothing to the host
(section 9.3, decision D-096). The keyboard remains the only input.

### 22.5 Phase 5: S4T controls

- Controls from the twin's `allowed` rules (section 10), replacing presets
- Drafts edited with Left/Right, sent with `Activate`, withdrawn with `Withdraw`
- Edit lock on the selection (section 8.6)
- Sensor fields without the controls, alarms first, two columns, "+N more"
- Removal of the btxr protocol (D-116)

### 22.6 Later: live updates

Live updates, including any future WebSocket design, are outside this
specification and will be designed when needed.

### 22.7 Later research

- AprilTag pose estimation using intrinsics and known tag size
- Multi-distance calibration
- Camera-to-eye calibration
- Depth-aware mapping correction
- Android port
- Markerless object recognition
- Real non-safety-critical equipment integration

---

## 23. Principal Risks and Compromises

### 23.1 Approximate registration

The main compromise is that camera-frame coordinates are not eye-view coordinates.

Mitigation:

- Explicit calibration mode
- Scale and offset controls
- Nominal working distance
- Ring rather than bounding-box rendering
- Documentation that marks are indicative
- Optional future tag-pose experiments

### 23.2 Accidental selection changes

Mitigation:

- One-second challenger delay
- Ten percent distance advantage
- One-second lost-marker grace period
- Immediate dwell reset when the candidate changes

### 23.3 Accidental command activation

Mitigation:

- Dwell cannot issue actions
- Explicit keyboard activation of a value picked beforehand (section 10.4)
- Values are limited to the service's allowlist, checked before sending
- Prototype writes target a mock service
- Writes set absolute values, so a repeated request has the same effect

### 23.4 Server compromise or misconfiguration

The prototype trusts the configured server’s `allowed` rules and does not use a local allowlist.

Mitigation:

- HTTPS with certificate validation
- No redirects
- Fixed action endpoint
- No arbitrary URLs or HTTP methods
- No HTML or scripts
- Bounded schemas
- Mock-service-only command execution in the MVP

A local action policy should be reconsidered before connecting the client to real equipment.

### 23.5 Sensitive logging

The prototype does not redact device names, responses, or user metadata.

Mitigation:

- Controlled demonstration environment
- Raw JWT never logged
- Authorization headers never logged
- Documented logs retention and access expectations

### 23.6 Prototype-oriented reliability

The application is designed for minutes-long demonstrations.

Mitigation:

- Bounded queues
- Independent subsystem degradation
- Four explicit UI states: loading, live, unavailable, and lost
- No claims of continuous or safety-critical operation

---

## 24. Final Design Summary

BeastTagXR is a camera-driven 2D HUD, not a spatial AR engine. It detects stationary AprilTags through V4L2, stabilizes their image positions, and presents status-colored rings approximately associated with the physical objects. One center-selected device receives an expanded, fixed-position panel linked by a leader line.

The prototype deliberately favors:

- Simplicity over precise registration
- Bounded typed data over arbitrary JSON presentation
- Explicit key activation over gesture-based commands
- Low-latency newest-frame processing over processing every frame
- Manual Wayland placement over compositor automation
- Mock equipment actions over premature real machine control
- System packages and Meson over an embedded dependency manager

AprilTag pose and approximate depth can be estimated later using known tag size and camera calibration, without requiring head-direction data. That information may improve distance-aware mapping, but it does not by itself produce eye-aligned or world-locked AR.
