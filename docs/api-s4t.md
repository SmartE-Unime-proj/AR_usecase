# BeastTagXR and the S4T backend

The S4T (Stack4Things) backend is the real device service. It consists of an
OpenStack Keystone identity service and a Twin API that keeps a digital twin
of each board. This document describes how BeastTagXR uses it. It is the
only protocol: the original contract in [`api.md`](api.md) is no longer
implemented (D-116), but its general client rules referenced below still
apply.

The Twin API part follows the S4T team's *Twin API reference* (December 2026),
which was written from the service's source (`scripts/s4t_twin_api.py`, branch
`new_functionalities`). The only part the service does not have yet is the
short-ID lookup (§4), which is marked **draft**. The login (§2), the `cnc_mill`
telemetry (§5.3) and the live streams (§10) are also described in the S4T
team's *Connecting a prediction model to Stack4Things* (December 2026), written
for another client of the same platform.

| Endpoint | Host | Token | Purpose | Status |
|---|---|---|---|---|
| `POST /v3/auth/tokens` | Keystone (`network.auth_url`) | none | Password login (§2) | confirmed |
| `GET /twin/by-short-id/{room}/{short_id}` | Twin API (`network.base_url`) | yes | Marker → twin (§4) | **draft**, not built yet |
| `GET /twin/{uuid}/status` | Twin API | any valid token | Twin state (§5) | confirmed |
| `POST /twin/{uuid}/desired` | Twin API | write role | Set desired values (§6) | confirmed |
| `DELETE /twin/{uuid}/desired/{property}` | Twin API | write role | Withdraw a desired value (§6) | confirmed |
| `GET /health` | Twin API | none | Status dot (§7) | confirmed |
| `GET /api/2/things` (SSE) | Ditto gateway (port 8090) | basic auth | Live twin changes (§10) | documented, **not used** |
| `ws://…/ws/2` (WebSocket) | Ditto gateway (port 8090) | basic auth | Live twin changes (§10) | documented, **not used** |

A mock of both services is `scripts/mock-service.bb` (§9).

---

## 1. Transport

The rules of [`api.md` §1](api.md#1-transport) apply to both hosts: HTTPS with
certificate and hostname verification, plain HTTP only with
`network.development_mode` on a loopback host, no redirects, at most 64 KiB per
response, `network.request_timeout_ms` per request. The real services listen
on plain HTTP (Keystone on port 5001, the Twin API on 8892). Port 8892 is not
published outside the server yet, so outside development both must be reached
over HTTPS or through an SSH tunnel to `localhost`.

`network.auth_url` is the Keystone identity endpoint *including* the version,
like `OS_AUTH_URL`, for example `https://keystone.example.org:5001/v3`. The
client appends `/auth/tokens`.

Every Twin API answer is JSON. Responses carry no `schema_version`.

## 2. Authentication (Keystone)

The client logs in itself (D-107). The user name and password come from the
environment, never from the configuration file:

| Variable | Meaning |
|---|---|
| `BEASTTAGXR_USERNAME` | Keystone user name |
| `BEASTTAGXR_PASSWORD` | Keystone password |

The user domain, the project and the project domain come from
`network.keystone` (defaults: `Default`, none, `Default`). Without both
variables the HUD runs unauthenticated, as in spec 12.1. With them but without
`network.keystone.project`, startup fails with status 2.

```http
POST {auth_url}/auth/tokens
Content-Type: application/json

{"auth": {"identity": {"methods": ["password"],
                       "password": {"user": {"name": "glasses", "domain": {"name": "Default"},
                                             "password": "..."}}},
          "scope": {"project": {"name": "smart-e", "domain": {"name": "Default"}}}}}
```

A successful login is `201 Created`. The token is in the `X-Subject-Token`
response header, not in the body. The client reads from the body only
`token.issued_at`, `token.expires_at` (both required, RFC 3339), `token.user.name`,
`token.project.id` and `token.roles[].name`. The token lifetime is
`expires_at - issued_at`, so the client does not depend on the server's clock.
A `201` without the header, or with a malformed body, is an invalid response.

Wrong credentials are `401` with Keystone's error body
`{"error": {"code": 401, "title": "Unauthorized", "message": "..."}}`.

The S4T team's guidance is to get a token once and reuse it until a call
returns `401`, then log in again; the client also renews it shortly before
`expires_at` (§2.1). Their description of the body names the user, the
project, the roles and `expires_at`; `issued_at`, which the client also
requires, is always part of a Keystone v3 token. Reading twins needs no
special role; accounts and projects are set up per client by the S4T team.

Every Twin API request except `/health` carries the token as
`X-Auth-Token: <token>`. The Twin API checks tokens against Keystone and
caches the answer for up to 60 s, so a revoked token can still work for up to
a minute. The password is sent only to the Keystone host, and the token only
to the Twin API host. Neither is ever logged (spec 12.5).

Reading a twin needs any valid token. Setting or withdrawing desired values
needs a token with a write role (by default `admin`); the status response says
whether the token has one (`can_write`, §5).

### 2.1 When the client logs in

| Situation | Behaviour |
|---|---|
| Startup with credentials | Login at once. Until it succeeds, markers stay `loading` and the HUD shows "Logging in..." |
| Token about to expire | A new login `network.keystone.relogin_margin_s` (default 60 s, at most half the lifetime) before `expires_at`. The old token stays in use until the new one arrives |
| Twin API answers `401` | A new login. Cached data stays visible; the request that failed is made again after the login |
| `401` within 10 s of a successful login | The new token is refused too: authentication is rejected |
| Keystone answers `401` | Wrong credentials: authentication is rejected |
| Keystone unreachable, `5xx`, invalid answer | Retried after 2, 5, 10, then every 30 s. A valid token stays in use until it expires |

"Rejected" is the state of spec 12.2: device data is hidden, no more requests
are sent, and the HUD asks the user to check the credentials and restart.

## 3. Errors

Every Twin API error body is JSON with an `error` string. A `422` adds
`details`; some `502`s add a `detail` string. There are no error codes. The
client shows the message (truncated to 256 characters) and classifies the
failure by the HTTP status:

| Status | When | Routes | Client |
|---|---|---|---|
| `400` | Not a board UUID, body not JSON, or invalid property name | status, POST, DELETE | Request error, not retried |
| `401` | Missing, invalid or expired token | status, POST, DELETE | New login (§2.1) |
| `403` | Token lacks a write role (or a read role, if read roles are configured; they are not by default) | status, POST, DELETE | Forbidden |
| `404` | No twin for this board; on DELETE, nothing desired for that property | status, POST, DELETE | Not found; on DELETE "Nothing to withdraw" (§6.2) |
| `409` | The device has never reported | POST | "Device has not reported yet", not retried |
| `422` | Refused by the allowlist; nothing written | POST | "Refused: <property> <reason>" (§6.1), not retried |
| `502` | The twin store (Ditto) is unreachable or refused the change | status, POST, DELETE | Transient, retried; `detail` goes to the log |
| `503` | The audit log is down and the service refuses writes then (off by default) | POST, DELETE | Transient |

`429` and other `5xx` are transient as in
[`api.md` §3.4](api.md#34-errors).

## 4. Marker resolution

AprilTags carry a small integer, but the Twin API identifies boards only by
UUID: board names are not accepted, and the service has no short IDs yet.
The client therefore resolves a marker in two ways (D-113):

1. **Configured map** (`network.s4t_markers`): `site_id` → tag ID → board UUID.
   A mapped marker is bound at once, without a request.
2. **Lookup** (**draft**, `network.s4t_short_id_lookup`, off by default):
   unmapped markers are looked up with the route below. The S4T team will add
   a short-ID route; until its shape is published, this one is our proposal.
   With the lookup off, an unmapped marker is "Marker not registered" without
   a request.

```http
GET /twin/by-short-id/{room}/{short_id}
```

`room` is the configured `site_id`, `short_id` the AprilTag ID.

```json
{ "short_id": 1042, "room": "building-a", "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01" }
```

| Property | Required | Rule |
|---|---|---|
| `short_id` | yes | Integer, must equal the requested ID |
| `room` | no | Must equal the requested room when present |
| `uuid` | yes | Lowercase canonical UUID |
| `name` | no | Ignored; the name comes from §5 |

Looked-up bindings are cached like marker bindings (api.md §7.2).

## 5. Twin state

```http
GET /twin/{uuid}/status
X-Auth-Token: gAAAAABm...
```

```json
{
  "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01",
  "board_type": "gateway", "profile": "cnc_mill", "revision": 412,
  "reported": {"run": true, "mode": "auto", "spindle_speed_setpoint_rpm": 1500, "coolant_on": true},
  "desired": {"spindle_speed_setpoint_rpm": 1800},
  "properties": [{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}],
  "allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm",
                                             "description": "Spindle speed setpoint."}},
  "can_write": false, "confirm_timeout": 60.0
}
```

Every top-level field is always present; some may be `null`.

| Field | Type | Meaning |
|---|---|---|
| `uuid` | string | The board UUID from the request |
| `name` | string, nullable | Board name |
| `board_type` | string, nullable | Board type |
| `profile` | string, nullable | Machine profile, such as `cnc_mill`; `null` for a plain board |
| `revision` | integer, nullable | Twin revision; it goes up on every change |
| `reported` | object | What the device reports now, property name → value |
| `desired` | object | Values an operator or automation asked for |
| `properties` | array | One row per desired property, sorted by name; empty when nothing is desired |
| `allowed` | object | The properties this token may set on this board, name → rule |
| `can_write` | boolean | Whether this token may set or clear desired values |
| `confirm_timeout` | number | Seconds after which a pending value counts as unconfirmed; default 60 |

Values in `reported` and `desired` are booleans, integers, numbers or strings.
Property names match `^[A-Za-z_][A-Za-z0-9_]{0,63}$`.

A `properties` row has `property`, `desired`, `reported` (nullable),
`has_reported`, `state` and `pending_seconds` (nullable). `state` is
`converged` (reported equals desired), `pending` (not yet, and set less than
`confirm_timeout` seconds ago, or of unknown age after a service restart) or
`unconfirmed` (not equal, and older than that).

An `allowed` rule has `type` (`boolean`, `integer`, `number` or `string`),
and optionally `min` and `max` (numbers), `enum` (the only values accepted),
`max_length` (strings; 256 when absent), `unit` and `description`. What is
allowed depends on the board: a board with a machine profile offers that
profile's controls (for `cnc_mill`: `run`, `mode` with `auto`/`manual`/`maintenance`,
`spindle_speed_setpoint_rpm` 800–3000, `feed_override_pct` 50–120 and
`coolant_on`); a plain board offers `fan_on`.

### 5.1 Validation

| Property | Required | Rule |
|---|---|---|
| `uuid` | yes | Must equal the requested UUID |
| `revision` | present | Integer ≥ 0, or `null` (version 0) |
| `reported`, `desired`, `properties`, `allowed`, `can_write` | present | Object, object, array, object, boolean (`null` counts as empty or `false`) |
| `name`, `board_type`, `profile` | no | String or `null`; `name` is truncated to 80 characters |
| `confirm_timeout` | no | Number |
| `properties[]` | — | Objects with string `property` and `state` |

A violation rejects the response (api.md §3.3). Other properties, including
`pending_seconds` and `description`, are ignored.

### 5.2 Mapping onto the HUD (D-108)

The twin becomes the `Device` the HUD shows:

| Device | From the twin |
|---|---|
| `version` | `revision` (0 when `null`) |
| `name` | `name` |
| status | From `properties[].state`: any `unconfirmed` → warning "Unconfirmed"; any unknown state → unknown "Unknown state"; any `pending` → info "Pending"; otherwise normal "In sync" |
| `converging` | Any property `pending` (§6.3) |
| `can_write` | `can_write` |
| controls | One per property in `allowed`, in the allowlist's order, at most 32 (§6, D-117). Rules that are not objects, have an unknown `type`, or name an invalid property are skipped |
| control label | The property with `_` as spaces and a capital first letter, without a trailing word that repeats the unit: "Spindle speed setpoint" for unit `rpm`, "Feed override" for `%` |
| control value | The reported value: `Yes`/`No`, the number, or the text, followed by the rule's `unit`. While the property is not converged: `reported -> desired`, for example `1500 -> 1800 rpm`; `-` when nothing is reported yet. A reported value the rule refuses is marked |
| fields | The other keys of `reported`, then keys only in `desired` that are not controls; at most 64 are read (D-119). Alarms (key contains `alarm`, value a non-empty string, `true` or non-zero) and invalid values come first; at most 24 are shown, the rest as "+N more". Keys that are not property names are skipped |
| field label, value | As for controls, but sensors have no rule and so no unit |
| invalid field | An object or array value |

### 5.3 What a `cnc_mill` reports

A simulated CNC mill sends new values every 5 s by default. Its `reported`
object holds:

| Field | Unit | Meaning |
|---|---|---|
| `machine_state` | | `running`, `idle`, `stopping`, `maintenance` or `alarm` |
| `spindle_speed_rpm` | rpm | Actual spindle speed |
| `torque_nm` | N·m | Cutting load; rises with feed and tool wear |
| `spindle_power_kw` | kW | Torque × speed |
| `process_temperature_c` | °C | Heated by spindle power, cooled by coolant |
| `air_temperature_c` | °C | Ambient air |
| `vibration_mm_s` | mm/s | Rises with speed and sharply with tool wear |
| `tool_wear_min` | min | Cutting minutes on the current tool |
| `tool_life_remaining_min` | min | Against the rated life of 220 min |
| `parts_produced` | count | Since start |
| `operating_hours` | h | Since start |
| `energy_kwh` | kWh | Since start |
| `alarm_code` | | Empty, or `TWF`, `HDF`, `PWF`, `OSF` (the AI4I 2020 failure modes: tool wear, heat dissipation, power, overstrain) |
| `alarm_text` | | Plain-language reason for the alarm |
| `restart_interlock` | | `true` when the machine must be switched off and on before it restarts |
| `mode`, `run`, `spindle_speed_setpoint_rpm`, `feed_override_pct`, `coolant_on` | | Current control settings |

That is 20 values. The five control settings are shown as controls, so the
panel lists 15 sensor fields (D-119). The machine's fixed data (ratings, rated tool life, location) is in the twin's
attributes, which the status route does not return yet.

## 6. Controls

Every property in the twin's `allowed` object is a control on the panel
(spec 10, D-117). Its rule decides how it is edited:

| Rule | Control | Left / Right |
|---|---|---|
| `boolean` | Toggle | Flip |
| Any `type` with `enum` | Choice | Next / previous value, wrapping |
| `integer` or `number` with `min` and `max` | Number | Add / subtract the step, clamped; Shift: ten steps |
| `integer` or `number` without both bounds | Not editable: "No range" | - |
| `string` without `enum` | Not editable: "Text input not supported" | - |

The step is `(max - min) / 50` rounded to 1, 2 or 5 times a power of ten,
and at least 1 for an integer: 50 rpm for a spindle of 800–3000 rpm, 1 % for
a feed override of 50–120 %, 5 for a nozzle of 0–280 °C.

Left/Right change a draft that starts from the desired value, or else the
reported one; Enter sends the highlighted control's draft as one
`POST /desired` with that single property (§6.1); Delete withdraws its desired
value (§6.2). Before sending, the client checks the draft against the rule
the way the service does:

| Reason | When |
|---|---|
| "Read-only twin" | `can_write` is `false` |
| "Wrong type" | The value does not have the rule's type (a boolean is never a number) |
| "Out of range" | A number is outside `min..max` |
| "Not an allowed value" | The rule has an `enum` without the value |
| "Too long" | A string is longer than `max_length` (256 by default) |
| "Nothing to withdraw" | Delete on a property that is not in `desired` |

Only a property whose own request is unanswered is busy; requests to
different properties of a twin may be in flight together. A pending or
unconfirmed value may be replaced by sending a new one.

The Twin API has no idempotency keys or version binding. A retry after an
unknown outcome sends the same request again, which is harmless: setting a
desired value twice, or withdrawing it twice, has the same effect. The
`client_request_id` still appears in the client's audit log, next to the
service's `correlation_id`.

### 6.1 Setting values

```http
POST /twin/{uuid}/desired
X-Auth-Token: ...
Content-Type: application/json

{"properties": {"coolant_on": false}}
```

```json
{"ok": true, "correlation_id": "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b", "properties": {"coolant_on": false}}
```

- A request is all or nothing: every property must be in `allowed`, have the
  right type and be inside its range, or nothing is written and the answer is
  `422`.
- A boolean is never accepted as a number; strings are capped at `max_length`.
- The body may be at most 64 KB.
- If the device has never reported, nothing could act on the value: `409`.

The client requires `ok: true`, a string `correlation_id` and a `properties`
object, and reports the action as `Accepted: Waiting for the device`. It then
fetches the twin again and polls it until the value settles (§6.3).

A refusal lists every property that failed:

```json
{"error": "refused", "details": {"spindle_speed_setpoint_rpm": "must be at most 3000"}}
```

The HUD shows "Refused: <first property> <reason>"; the log has all of them
(D-112). The client already checks drafts against the allowlist, so a `422`
means the twin changed between the fetch and the write.

### 6.2 Withdrawing a value

```http
DELETE /twin/{uuid}/desired/{property}
X-Auth-Token: ...
```

```json
{"ok": true, "correlation_id": "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b", "property": "spindle_speed_setpoint_rpm"}
```

This clears one desired value. It works for any property, on the allowlist or
not, and does not change what the device does: it only withdraws the request.
The client requires `ok: true`, a `correlation_id` and the requested
`property`, and reports `Done: Withdrawn`. A `404` means nothing was desired
for the property, which is what the user wanted, so the client reports
`Done: Nothing to withdraw` (D-111). Each Delete is one request.

Every write and every refused write is recorded in the service's audit log
under the token's user name; the `correlation_id` links the answer to that
record.

### 6.3 Following a change

After a write the client fetches the twin once. While the twin has a
`pending` property, the client keeps polling it (§8).

## 7. Health

```http
GET /health
```

```json
{"ok": true, "audit_queue": true, "writes": 12, "records": 14, "record_failures": 0}
```

The route needs no token and always answers `200`; the client sends none. A
`200` with `ok: true` means reachable. The counters (successful writes, audit
records sent and failed since the service started) and `audit_queue` (whether
writes can be recorded) are ignored. The probe runs in every authentication
state, including while logging in, and drives the status dot as in api.md §10.

## 8. Client behaviour

Everything in [`api.md` §7](api.md#7-client-behaviour-normative-for-beasttagxr)
applies, with these differences:

- Requests wait while the client logs in (§2.1); a `401` from the Twin API
  starts a login instead of rejecting the session.
- The audit log's `subject` is the Keystone user name, and `action_completed`
  carries the service's `correlation_id`.
- `--require-auth` requires `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD`.

## 9. Mock

`scripts/mock-service.bb` serves Keystone on port
5001 and the Twin API on 8892 from `scripts/mock-s4t-data.json`, following
§2–§7, plus the draft lookup of §4:

```sh
scripts/mock-service.bb                     # --token-ttl 90 to watch renewals
BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev \
  build/beasttagxr --config config/beasttagxr.mock.json
curl -X POST http://127.0.0.1:5001/mock/revoke-all   # forces a 401 and a new login
```

The data maps room `building-a`, short IDs 0–9 (4 is unbound) to eight twins:
a CNC mill with the full telemetry of §5.3 and a pending property that
converges after 30 s (tags 0 and 3), a printer in sync, a compressor with an
unconfirmed property, a read-only notice board with two controls, a slow twin
(5 s) with a `null` profile, one with an invalid body, a second CNC mill that
has never reported (tag 8, writes get `409`), and a machining cell in alarm
with eleven controls of every kind and 30 sensors (tag 9). Per-twin `_mock`
settings: `desired_age_s`, `converge_ms`, `delay_ms` and `raw` (D-105).

The mock does not keep the order of objects with more than eight keys (a
Clojure hash map), so its fields and controls appear in an arbitrary order;
the real service keeps the order it stores.

## 10. Live streams (not used)

The twin store, Eclipse Ditto, pushes every change to a twin as it happens,
over Server-Sent Events or a WebSocket, through the Ditto gateway on port
8090. BeastTagXR does not use them (D-115): spec 13 defers live updates, and the
gateway's only account can change every twin. They are documented here for
when that changes.

| | SSE | WebSocket |
|---|---|---|
| URL | `http://<host>:8090/api/2/things?ids=s4t:<board uuid>` | `ws://<host>:8090/ws/2` |
| Auth | HTTP basic auth (Ditto gateway account) | HTTP basic auth on the handshake |
| Best for | One or a few machines, read only | Many machines, one connection |

A twin's Ditto ID is the board UUID with the `s4t:` namespace in front, for
example `s4t:3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13`. Both streams carry the same
data as `reported` in the status route (§5), with no polling delay.

### 10.1 Authentication

The streams use the Ditto gateway's own login, **not** a Keystone token: HTTP
basic auth, `Authorization: Basic <base64 user:password>`. Today the gateway
has a single account, and that account can also change every twin. A separate
read-only account is needed before a client is given access; the S4T team
describes that as a configuration change. Until then, the status route is the
way to read.

### 10.2 Server-Sent Events

```http
GET http://<host>:8090/api/2/things?ids=s4t:<board uuid>&fields=thingId,features/telemetry/properties
Accept: text/event-stream
Authorization: Basic <base64 user:password>
```

Several machines share one stream with a comma-separated `ids` list. Each event
is one `data:` line holding the changed part of the twin as JSON:

```json
{
  "thingId": "s4t:3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13",
  "features": { "telemetry": { "properties": {
    "machine_state": "running", "spindle_speed_rpm": 1498, "torque_nm": 41.2,
    "vibration_mm_s": 2.31, "tool_wear_min": 118.4
  } } }
}
```

### 10.3 WebSocket

After connecting, send the text message

```text
START-SEND-EVENTS?namespaces=s4t
```

The server answers `START-SEND-EVENTS:ACK`. Then every change arrives as a
Ditto Protocol message. A new reading looks like this:

```json
{
  "topic": "s4t/3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13/things/twin/events/merged",
  "path": "/features/telemetry/properties",
  "value": { "machine_state": "running", "spindle_speed_rpm": 1498, "torque_nm": 41.2 },
  "revision": 413
}
```

- The board UUID is the second part of `topic`.
- Only messages whose `path` starts with `/features/telemetry` carry readings;
  other paths are operator changes and twin metadata.
- The gateway keeps an idle connection open for up to one day. After a drop,
  reconnect and send `START-SEND-EVENTS` again.
- `revision` is the twin revision, the same counter as in §5.
