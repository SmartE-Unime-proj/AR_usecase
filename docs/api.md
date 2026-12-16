# BeastTagXR Device Service API

> **Historical.** The client no longer implements this contract (the `btxr`
> protocol, D-116); the S4T backend in [`api-s4t.md`](api-s4t.md) is the only
> one. The general client rules that `api-s4t.md` refers to still apply:
> transport (§1), error classification (§3), client behaviour (§7) and the
> health dot (§10). Everything else here describes the removed protocol.

Version 1 (`schema_version: 1`). This is the formal REST contract between the
BeastTagXR client and the device service (spec 3.1, 11). It refines spec
section 11 with exact field rules. If this document and the
[specification](BeastTagXR-Specification.md) disagree, the specification wins
and this document must be fixed. A machine-readable form is in
[`openapi.yaml`](openapi.yaml).

The key words MUST, MUST NOT, SHOULD and MAY are used as in RFC 2119.

| Endpoint | Purpose | Client phase |
|---|---|---|
| `GET /sites/{site_id}/markers/{family}/{tag_id}` | Marker resolution (§4) | 2 |
| `GET /devices/{device_id}` | Device lookup (§5) | 2 |
| `POST /action-invocations` | Action invocation (§6) | 3 |
| `GET /health` | Service health probe (§10) | 2 |

A reference mock implementation is [`scripts/mock-service.bb`](../scripts/mock-service.bb)
(§9).

> This contract is the `"btxr"` protocol. The default protocol is S4T
> (`network.protocol: "s4t"`), described in [`api-s4t.md`](api-s4t.md) (D-106).

---

## 1. Transport

- **Base URL.** The client sends requests to `network.base_url` followed by
  the path in this document. The base URL MAY contain a path prefix, for
  example `https://devices.example.org/api/v1`. It MUST NOT contain user
  information, a query or a fragment.
- **HTTPS.** HTTPS with certificate and hostname verification is mandatory.
  Plain HTTP or disabled verification is accepted only when
  `network.development_mode` is enabled *and* the host is `localhost`, an
  IPv4 loopback address (`127.0.0.0/8`) or `[::1]` (spec 12.4).
- **Redirects.** The client never follows redirects. Any `3xx` response is a
  failure, so the bearer token is never sent to another URL.
- **Encoding.** Request and response bodies are UTF-8 JSON (RFC 8259).
  Responses MUST be a single JSON object. Invalid UTF-8 or invalid JSON makes
  the response invalid. The client does not rely on `Content-Type`.
- **Size.** A response body larger than `network.maximum_response_bytes`
  (at most 65,536 bytes) is aborted by the client and treated as a failure.
- **Timeout.** Each request has a total timeout of
  `network.request_timeout_ms` (default 3,000 ms), including connection setup.
- **Versioning.** The paths carry no version. Each successful response body
  carries `schema_version`. This document defines version `1`. A client
  rejects any other value.

### 1.1 Request headers

| Header | Value |
|---|---|
| `Authorization` | `Bearer <JWT>` on every request (§2) |
| `Accept` | `application/json` |
| `User-Agent` | `BeastTagXR/<version>` |
| `Content-Type` | `application/json` (requests with a body only) |

## 2. Authentication

Every endpoint requires `Authorization: Bearer <JWT>`. The token is
pre-issued and time-limited, and the client reads it from the
`BEASTTAGXR_TOKEN` environment variable (spec 12.1). The client never refreshes
it.

The **service** validates the signature, expiration (`exp`), not-before time
(`nbf`), issuer (`iss`), audience (`aud`) and scopes. The client MAY decode the
claims for diagnostics only (spec 12.3).

| Situation | Status | `error.code` |
|---|---|---|
| Header missing, malformed, bad signature, wrong issuer or audience | `401` | `unauthenticated` |
| Token expired or not yet valid | `401` | `token_expired` |
| Valid token without the scope for this resource | `403` | `forbidden` |

A `401` response for any request means that the token is no longer accepted.
The client then hides all device data, stops sending requests and asks the
user to reauthenticate externally and restart (spec 12.2). A `403` response
affects only the requested resource.

## 3. Common rules

### 3.1 Identifiers

| Name | Format |
|---|---|
| `site_id`, `family` | `[A-Za-z0-9._-]{1,64}` |
| `tag_id` | JSON integer, `0 ≤ tag_id ≤ 2147483647` |
| `device_id` | `[A-Za-z0-9._-]{1,64}`. The client inserts it into a URL path without escaping, so other characters are rejected |
| `action_id` | `[a-z][a-z0-9_.-]{0,63}` (spec 10.4) |
| `action_instance_id` | `[A-Za-z0-9._-]{1,64}` |
| status `code`, field `id` | `[a-z][a-z0-9_.-]{0,63}` |
| `client_request_id` | Lowercase canonical UUID (RFC 9562), preferably version 7 |
| `correlation_id` | String, at most 64 characters |

### 3.2 Strings and limits

"Characters" means Unicode code points. Text the client displays is also
limited to its HUD repertoire (spec 16): Latin script is always shown, other
symbols only when the HUD's fonts have them (D-104), and unsupported
characters are shown as `?`. The service SHOULD send text in Latin script.

| Item | Limit | When exceeded |
|---|---:|---|
| Device `name` | 80 characters | Response rejected |
| Status `label` | 1–40 characters | Response rejected |
| Field `label` | 1–40 characters | Response rejected |
| Field `formatted` (or string `value` without `formatted`) | 40 characters | Field invalid |
| Fields per device | 16 | Response rejected |
| Actions per device | 4 | Response rejected |
| Action `label` | 1–48 characters | Response rejected |
| Action `disabled_reason` | 80 characters | Response rejected |
| `error.message` | 256 characters | Truncated by the client |
| Response body | 64 KiB | Request fails |

### 3.3 Validation policy

- **Unknown properties** are ignored, at every level.
- **Required properties** that are missing, `null` or of the wrong JSON type
  cause the whole response to be **rejected**. A rejected response changes
  nothing on the client: previously valid data stays as it was (spec 15.6).
- **Optional properties** may be omitted or `null`, with the same meaning.
- **Field-level problems** (§5.3) make only that field *invalid*. The
  client displays it as invalid and the rest of the device stays usable
  (spec 11.5).
- Numbers that must be integers MUST be JSON integers (`42`, not `42.0`).

### 3.4 Errors

Every non-`2xx` response SHOULD carry this body (spec 11.8):

```json
{
  "error": {
    "code": "device_not_found",
    "message": "No device with id device-91",
    "retryable": false,
    "correlation_id": "srv-83d1"
  }
}
```

| Property | Type | Required | Notes |
|---|---|---|---|
| `error.code` | string | yes | `[a-z][a-z0-9_]{0,63}`, see the table below |
| `error.message` | string | yes | Shown to the user, truncated to 256 characters |
| `error.retryable` | boolean | no | Default `false`. Whether repeating the same request may succeed |
| `error.correlation_id` | string | no | Logged by the client for support |

If the error body is missing or malformed, the client uses the HTTP status
alone.

| Status | `error.code` | Meaning | Client presentation |
|---|---|---|---|
| `400` | `invalid_request` | Malformed path or body | Unavailable |
| `401` | `unauthenticated`, `token_expired` | §2 | Global authentication failure |
| `403` | `forbidden` | Not authorized for this resource | Unavailable |
| `404` | `marker_not_found` | No binding for this marker | Unavailable |
| `404` | `device_not_found` | Unknown device | Unavailable |
| `404` | `not_found` | Unknown path | Unavailable |
| `409` | `device_state_conflict`, `device_version_mismatch` | Action rejected because the device changed (§6) | Action failure |
| `422` | `action_disabled`, `action_unknown` | Action not invocable (§6) | Action failure |
| `429` | `rate_limited` | Too many requests | Unavailable, retried later |
| `500` | `internal_error` | Service fault | Unavailable, retried later |
| `502`–`504` | `unavailable` | Upstream fault | Unavailable, retried later |

Clients MUST treat unknown codes by their HTTP status class.

---

## 4. Marker resolution

```http
GET /sites/{site_id}/markers/{family}/{tag_id}
```

Resolves a scoped marker identity (spec 2.3) to the device it is attached to.

Example: `GET /sites/building-a/markers/tag36h11/125`

### 4.1 Response `200`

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

| Property | Type | Required | Rules |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `site_id` | string | yes | Must equal the requested `site_id` |
| `family` | string | yes | Must equal the requested `family` |
| `tag_id` | integer | yes | Must equal the requested `tag_id` |
| `device_id` | string | yes | §3.1 |
| `binding_version` | integer | yes | `≥ 0`. Increases when the binding changes |

A response that does not echo the requested identity is rejected. Bindings
have no expiry: the client caches them in memory for the process lifetime.

### 4.2 Errors

`404 marker_not_found` when no device is bound to the marker. The other
errors are listed in §3.4.

---

## 5. Device lookup

```http
GET /devices/{device_id}
```

Returns the current bounded, typed representation of one device. Several
markers may resolve to the same device. The client fetches it once and
shares the result.

### 5.1 Response `200`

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

| Property | Type | Required | Rules |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `device_id` | string | yes | Must equal the requested `device_id` |
| `version` | integer | yes | `≥ 0`. Increases whenever the device state changes. Used for action binding (§6) |
| `name` | string | no | 1–80 characters. Without it, the client titles the panel with the tag ID |
| `status` | object | yes | §5.2 |
| `fields` | array | no | 0–16 field objects (§5.3). Default `[]`. Order is display order |
| `updated_at` | string | no | RFC 3339 date-time with `Z` or a numeric offset, for example `2026-11-09T11:40:00Z` |
| `actions` | array | no | 0–4 action objects (§5.4). Default `[]` |

### 5.2 Status

| Property | Type | Required | Rules |
|---|---|---|---|
| `code` | string | yes | Machine-readable state, `[a-z][a-z0-9_.-]{0,63}` |
| `severity` | string | yes | `normal`, `info`, `warning`, `critical` or `unknown`. The client controls the colors (spec 5.7). Other values are treated as `unknown` |
| `label` | string | yes | 1–40 characters. Always displayed, so color is never the only signal |

### 5.3 Fields

| Property | Type | Required | Rules |
|---|---|---|---|
| `id` | string | yes | `[a-z][a-z0-9_.-]{0,63}`, unique within the device |
| `label` | string | yes | 1–40 characters |
| `type` | string | yes | `boolean`, `integer`, `float` or `string` |
| `value` | per `type` | yes | `boolean`: JSON `true`/`false`. `integer`: JSON integer (64-bit). `float`: any finite JSON number. `string`: JSON string |
| `formatted` | string | no | Display text, at most 40 characters. Without it, the client formats `value` |
| `minimum`, `maximum` | number | no | Only for `integer` and `float`. Inclusive bounds |

A missing `id`, `label` or `type`, an `id` or `label` that breaks its rule,
or a duplicate `id` rejects the whole response.

These problems make only the field **invalid**:

- an unsupported `type`;
- a missing `value`, or one that does not match `type`;
- a numeric `value` outside `[minimum, maximum]`, or `minimum > maximum`;
- a `formatted` text longer than 40 characters, or a `string` value longer
  than 40 characters without `formatted`.

### 5.4 Actions

Actions are typed and parameterless (spec 10). The client shows them in the
panel's action menu and invokes them as described in §6 and §7.4.

| Property | Type | Required | Rules |
|---|---|---|---|
| `action_instance_id` | string | yes | §3.1, unique within the device |
| `action_id` | string | yes | `[a-z][a-z0-9_.-]{0,63}` |
| `label` | string | yes | 1–48 characters |
| `kind` | string | yes | `acknowledge` or `command` (spec 10.2) |
| `enabled` | boolean | yes | |
| `disabled_reason` | string | no | At most 80 characters. Shown when `enabled` is `false` |
| `expected_device_version` | integer | yes | The device `version` the action is valid for |

An action MUST NOT carry URLs, HTTP methods, scripts, HTML or parameters
(spec 10.4). The client ignores any such properties.

### 5.5 Errors

`404 device_not_found` when the device does not exist. The other errors are
listed in §3.4.

---

## 6. Action invocation

```http
POST /action-invocations
```

There is one fixed endpoint for all actions (spec 11.6). The client sends an
action only after an explicit `Activate` input and never on dwell (spec 8.3).

### 6.1 Request body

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

All properties are required. `marker` is the scoped identity the user
selected, recorded for auditing.

### 6.2 Idempotency

`client_request_id` is an idempotency key. The service MUST record the
outcome of each key for at least 10 minutes. A repeated request with the same
key and the same body MUST return the recorded response without running the
action again. A repeated key with a different body is answered with
`400 invalid_request`.

### 6.3 Version binding

The action runs only if the device `version` still equals
`expected_device_version` and the action instance still exists and is
enabled. Otherwise the service answers `409 device_version_mismatch`,
`409 device_state_conflict` or `422 action_disabled`, and nothing runs.

### 6.4 Response `200`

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

| Property | Type | Required | Rules |
|---|---|---|---|
| `client_request_id` | string | yes | Must equal the request |
| `device_id` | string | yes | Must equal the request |
| `device_name` | string | no | At most 80 characters. Used to name the original device in notifications (spec 11.7) |
| `action_id` | string | yes | §3.1 |
| `result` | string | yes | `accepted` (started, completion pending) or `completed` |
| `device_version` | integer | yes | Device version after the action |
| `state.status_code` | string | yes | As status `code` |
| `state.status_label` | string | yes | 1–40 characters |

### 6.5 Timeouts

If the request times out, the client reports `Unknown outcome`, never
success, and refreshes the device. It MAY retry with the same
`client_request_id` (spec 11.7).

---

## 7. Client behaviour (normative for BeastTagXR)

### 7.1 When requests are made

1. When a marker becomes confirmed and its binding is not cached, the client
   resolves it (§4).
2. When a binding is resolved and its device is not cached, the client
   fetches the device (§5). Markers that resolve to the same device share one
   fetch and one cached representation.
3. The `Refresh` input fetches the selected marker's device again. If the
   selected marker's binding has failed, it resolves the binding again
   instead. Valid data stays visible while the refresh is pending.
4. There is no periodic refresh. A failed lookup is repeated automatically
   only if the failure is transient (timeout, connection or TLS failure,
   `429`, `5xx`, or `error.retryable: true`), the marker is still confirmed,
   and at least 10 seconds have passed since the failure. Other failures are
   repeated only by `Refresh`.
5. Without a token the client sends no requests (spec 12.1).
6. The health probe (§10) is the one periodic request. It never refreshes
   device data.

At most one request per binding and one per device is in flight. Requests go
through a bounded queue of 16 entries, and a full queue counts as a transient
failure.

### 7.2 Caching

Bindings and devices are cached in memory for the process lifetime, with no
expiry. At most 64 of each are kept. The least recently used entry without a
pending request is evicted first. Nothing is persisted.

### 7.3 Marker states (spec 5.8)

| Client state | Condition | HUD |
|---|---|---|
| `loading` | Lookup pending and no device data yet | Pulsing neutral ring. No panel, even after dwell |
| `live` | Valid device representation cached | Ring in the severity color. The panel shows name, identity, status label, fields and update time |
| `unavailable` | No token, authentication rejected, or the binding or device lookup failed | Neutral warning ring. After dwell, the panel shows `Unavailable` and a short reason. There is no panel without a token or after a `401` |
| `lost` | Selected marker not detected (spec 5.10) | Same as above, with a lost indicator |

A failed refresh of a device that already has valid data keeps that data,
logs the failure and shows a transient notification.

### 7.4 Actions

1. `Up`/`Down` (or `Tab`/`Shift+Tab`) move the highlight in the open panel's
   menu; `Enter` invokes the highlighted action. Nothing is sent while the
   selected tag is lost, for a disabled action (its `disabled_reason` is shown
   instead), or while another invocation for the same device is pending.
2. The client generates a new UUIDv7 `client_request_id` and binds the
   request to the action's `expected_device_version`.
3. The outcome is shown on the action's row and in a notification naming the
   device. A `200` is a success. A timeout, a broken connection or an
   unreadable answer is an `Unknown outcome`. Any HTTP error is a failure
   showing `error.message`.
4. After an `Unknown outcome`, invoking the same action again within 10 minutes
   resends the identical body with the same `client_request_id` (§6.2, §6.5).
5. After every outcome the device is fetched again (§5), because its version
   has or may have changed.

### 7.5 Logging

Requests are logged with method, path, HTTP status, `error.code`,
`correlation_id` and latency. Bodies of successful responses are summarized,
not dumped. The `Authorization` header and the token are never logged
(spec 12.5). Action invocations are also audit-logged (spec 19.2) as
`action_requested` and `action_completed`.

---

## 8. Change policy

Additive changes, such as new optional properties or new error codes, keep
`schema_version: 1`. Removing or renaming properties, changing types or
tightening limits requires a new `schema_version` and a matching client
release.

## 9. Mock service

`scripts/mock-service.bb --flavor btxr` implements §4, §5, §6 and §10 over plain HTTP on the
loopback interface, for development and the demo checklist:

```sh
scripts/mock-service.bb --flavor btxr        # data: scripts/mock-service-data.json
BEASTTAGXR_TOKEN=dev-token build/beasttagxr --config config/beasttagxr.mock-btxr.json
```

The mock accepts any non-empty bearer token, except `expired`, which returns
`401 token_expired`. Its data file maps markers to devices and can add an
artificial delay or a raw (invalid) body per device, to exercise the
`loading` and `unavailable` states. Device state lives in memory: actions
change it until the mock restarts. Per-action `_mock` objects set the
result, the new status, actions to enable or disable, a first-run delay
(to provoke an `Unknown outcome`) or a forced error. See the header of
`scripts/mock-service.bb`.

---

## 10. Health probe

```http
GET /health
```

Tells the client whether the service is reachable and accepts its token,
independently of any marker. The client uses it for the HUD status dot
(D-066, D-094).

### 10.1 Response `200`

```json
{
  "schema_version": 1,
  "status": "ok"
}
```

| Property | Type | Required | Rules |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `status` | string | yes | Must be `"ok"` |

A service that is up but not able to serve device data SHOULD answer `503`
with a structured error rather than `200`.

### 10.2 Client behaviour

- Authentication is required as for every endpoint (§2). A `401` from the
  probe is handled like any other `401` (§3.4, spec 12.2).
- The first probe is sent at startup. The next is sent
  `network.health_interval_ms` (default 10,000 ms) after the answer. At most
  one probe is in flight; a probe without a result after three intervals is
  abandoned.
- No probe is sent without a token or after a `401`.
- The client reports the service as reachable after a `200` with a valid
  body. That state expires after three intervals without another success. Any
  other outcome, including a `404` from a service without this endpoint,
  reports it as unreachable, except a full client queue, which changes
  nothing.
- Failures are not retried early; the next probe follows the interval.
