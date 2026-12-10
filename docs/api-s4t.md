# BeastTagXR and the S4T backend

The S4T (Stack4Things) backend is the real device service. It consists of an
OpenStack Keystone identity service and a Twin API that keeps a digital twin
of each board. This document describes how BeastTagXR uses it. It is the
default protocol (`network.protocol: "s4t"`, D-106). The original contract in
[`api.md`](api.md) remains available as `"btxr"`.

The description comes from the S4T team (December 2026). Parts that are not
built or confirmed yet are marked **draft**; the client and the mock follow
the assumptions stated here until the S4T team confirms them.

| Endpoint | Host | Token | Purpose | Status |
|---|---|---|---|---|
| `POST /v3/auth/tokens` | Keystone (`network.auth_url`) | none | Password login (§2) | confirmed |
| `GET /twin/by-short-id/{room}/{short_id}` | Twin API (`network.base_url`) | yes | Marker → twin (§4) | **draft** |
| `GET /twin/{uuid}/status` | Twin API | yes | Twin state (§5) | confirmed |
| `POST /twin/{uuid}/desired` | Twin API | yes | Action (§6) | **draft** shape |
| `GET /health` | Twin API | no | Status dot (§7) | **draft** body |

A mock of both services is `scripts/mock-service.bb` (§9).

---

## 1. Transport

The rules of [`api.md` §1](api.md#1-transport) apply to both hosts: HTTPS with
certificate and hostname verification, plain HTTP only with
`network.development_mode` on a loopback host, no redirects, at most 64 KiB per
response, `network.request_timeout_ms` per request. The real services listen
on plain HTTP (Keystone on port 5001, the Twin API on 8892), so outside
development they must be reached over HTTPS or through an SSH tunnel to
`localhost`.

`network.auth_url` is the Keystone identity endpoint *including* the version,
like `OS_AUTH_URL`, for example `https://keystone.example.org:5001/v3`. The
client appends `/auth/tokens`.

Responses carry no `schema_version`.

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

Every Twin API request carries the token as `X-Auth-Token: <token>`. The
password is sent only to the Keystone host, and the token only to the Twin API
host. Neither is ever logged (spec 12.5).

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

Twin API errors are `{"error": "<message>"}`. The client shows the message
(truncated to 256 characters) and classifies the failure by the HTTP status,
as in [`api.md` §3.4](api.md#34-errors): `400` request error, `401`
authentication (§2.1), `403` forbidden, `404` not found, `429` and `5xx`
transient and retried. There are no error codes or correlation ids.

| Status | Example message | Meaning |
|---|---|---|
| `400` | `invalid uuid` | Malformed path or body |
| `401` | `token expired` | Missing, invalid, expired or revoked token |
| `403` | `not allowed to write this twin` | `POST /desired` on a read-only twin (**draft**) |
| `404` | `board has no twin`, `no twin with this short id` | Unknown twin |
| `502` | `twin store unreachable` | The twin store is down |

## 4. Marker resolution (draft)

```http
GET /twin/by-short-id/{room}/{short_id}
```

`room` is the configured `site_id`, `short_id` the AprilTag ID. The room form
is our proposal; the S4T team's draft has no room (`/twin/by-short-id/{short_id}`).

```json
{ "short_id": 1042, "room": "building-a", "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01" }
```

| Property | Required | Rule |
|---|---|---|
| `short_id` | yes | Integer, must equal the requested ID |
| `room` | no | Must equal the requested room when present |
| `uuid` | yes | Lowercase canonical UUID |
| `name` | no | Ignored; the name comes from §5 |

Bindings are cached like marker bindings (api.md §7.2).

## 5. Twin state

```http
GET /twin/{uuid}/status
```

```json
{
  "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01",
  "board_type": "gateway", "profile": "cnc_mill", "revision": 412,
  "reported": {"run": true, "mode": "auto", "spindle_speed_setpoint_rpm": 1500, "coolant_on": true},
  "desired": {"spindle_speed_setpoint_rpm": 1800},
  "properties": [{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}],
  "allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm"}},
  "can_write": false, "confirm_timeout": 60
}
```

`reported` is what the device says now, `desired` what an operator asked for.
`properties[].state` compares them: `converged`, `pending` (less than
`confirm_timeout` seconds) or `unconfirmed` (longer).

### 5.1 Validation

| Property | Required | Rule |
|---|---|---|
| `uuid` | yes | Must equal the requested UUID |
| `revision` | yes | Integer ≥ 0 |
| `name` | no | Truncated to 80 characters |
| `reported`, `desired`, `allowed` | no | Objects |
| `properties` | no | Array of objects with string `property` and `state` |
| `can_write` | no | Boolean, default `false` |
| `profile` | no | String; selects the action presets (§6) |

A violation rejects the response (api.md §3.3). Other properties are ignored.

### 5.2 Mapping onto the HUD (D-108)

The twin becomes the same `Device` the HUD shows for the btxr protocol:

| Device | From the twin |
|---|---|
| `version` | `revision` |
| `name` | `name` |
| status | From `properties[].state`: any `unconfirmed` → warning "Unconfirmed"; any unknown state → unknown "Unknown state"; any `pending` → info "Pending"; otherwise normal "In sync" |
| fields | Every key of `reported` in server order, then keys only in `desired`; at most 16. Keys that do not match `[a-z][a-z0-9_.-]{0,63}` are skipped |
| field label | The key with `_` as spaces and a capital first letter: "Spindle speed setpoint rpm" |
| field value | The reported value: `Yes`/`No`, the number, or the text, followed by `allowed[key].unit`. While the property is not converged: `reported -> desired`, for example `1500 -> 1800 rpm`; `-` when nothing is reported yet |
| invalid field | An object or array value, or a number outside `allowed[key].min..max` |
| actions | The presets of the twin's `profile` (§6) |

## 6. Actions (draft shape)

The HUD's actions stay parameterless (spec 10). Each one is a preset in
`network.s4t_actions` that sets fixed desired values (D-109):

```json
"s4t_actions": {
  "cnc_mill": [
    {"action_id": "coolant.off", "label": "Coolant off", "kind": "command", "set": {"coolant_on": false}}
  ]
}
```

A twin shows the presets of its `profile`, at most four. A preset is disabled
with a reason when the twin has `can_write: false` ("Read-only twin"), when a
property is not in `allowed` ("Not allowed: <property>"), or when a value has
the wrong type or is out of range ("Out of range: <property>").

Activating a preset sends:

```http
POST /twin/{uuid}/desired
X-Auth-Token: ...
Content-Type: application/json

{"coolant_on": false}
```

Assumed answers (**draft**):

- `200` with the body of §5. The client reports `Accepted` with the new
  status ("Pending"), or `Done` if the twin is already in sync, and fetches the
  twin again.
- `400` if a property is not in the allowlist or has the wrong type or range,
  `403` if the twin is read-only, `404` for an unknown twin.

The Twin API has no idempotency keys or version binding. A retry after an
unknown outcome sends the same values again, which is harmless because setting
a desired value twice has the same effect. The `client_request_id` still
appears in the audit log.

## 7. Health (draft body)

```http
GET /health
```

Anyone may call it; the client sends no token. A `200 {"status": "ok"}` means
reachable. The probe runs in every authentication state, including while
logging in, and drives the status dot as in api.md §10.

## 8. Client behaviour

Everything in [`api.md` §7](api.md#7-client-behaviour-normative-for-beasttagxr)
applies, with these differences:

- Requests wait while the client logs in (§2.1); a `401` from the Twin API
  starts a login instead of rejecting the session.
- The audit log's `subject` is the Keystone user name.
- `--require-auth` requires `BEASTTAGXR_USERNAME` and `BEASTTAGXR_PASSWORD`.

## 9. Mock

`scripts/mock-service.bb` (default `--flavor s4t`) serves Keystone on port
5001 and the Twin API on 8892 from `scripts/mock-s4t-data.json`:

```sh
scripts/mock-service.bb                     # --token-ttl 90 to watch renewals
BEASTTAGXR_USERNAME=glasses BEASTTAGXR_PASSWORD=glasses-dev \
  build/beasttagxr --config config/beasttagxr.mock.json
curl -X POST http://127.0.0.1:5001/mock/revoke-all   # forces a 401 and a new login
```

The data maps room `building-a`, short IDs 0–7 (4 is unbound) to six twins: a
CNC mill with a pending property that converges after 30 s (tags 0 and 3), a
printer in sync, a compressor with an unconfirmed property, a read-only notice
board, a slow twin (5 s) and one with an invalid body. Per-twin `_mock`
settings: `desired_age_s`, `converge_ms`, `delay_ms` and `raw` (D-105).
