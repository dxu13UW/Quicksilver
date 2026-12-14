# Protocol (v1)

The only interface between the C++ client and the Elixir backend.
- **Transport:** WebSocket at `ws://127.0.0.1:<port>/ws`. Text frames carry one JSON object each.
- **`protocol_version`:** `1`. It's an integer.
- **Change rule:** edit this file first, bump `protocol_version`, then update both sides. QA checks both against this file.
- **Status:** the Connection and Dashboard sections are **final for v1** (Week 2), and Price check is final for v1 (Week 3, 2026-11-23). Trade overlay and Session are still drafts; they get exact payloads in the week they're built. Finalising a draft section adds new message types only, so `protocol_version` stays 1.

## Launch and lifetime
**Production (the client starts the backend)**
1. The client creates a random token (32 hex chars). It starts the backend with these environment variables:
   - `QUICKSILVER_PORT=0`, so the OS picks a free port.
   - `QUICKSILVER_TOKEN=<token>`.
2. The backend binds `127.0.0.1` only. When it's ready, it writes **exactly one line** to stdout:
   `QUICKSILVER_READY {"port":53123,"protocol_version":1}`
   The client reads stdout until it sees that line, waiting at most **20 s**. If it times out, it shows "backend failed to start".
3. **Cleanup:**
   - The client puts the backend process in a Windows **Job Object** with *kill-on-job-close*. That way the OS ends the backend even if the client crashes (REQUIREMENTS CON-1).
   - The backend also exits when its stdin closes, as a best-effort second guard.
   - On a normal exit, the client closes the backend's stdin and waits up to 3 s before ending the job.

**Development (backend run by hand with `mix run --no-halt`)**
- Port: `QUICKSILVER_PORT` if set; otherwise **47474**.
- Token: if `QUICKSILVER_TOKEN` is unset or empty, the backend refuses to start (one stderr line, exit status 1). Only for development, `QUICKSILVER_ALLOW_NO_TOKEN=1` runs it with the token check off and a warning logged; a release build ignores it. The production client always sets a token.
- The backend still prints the `QUICKSILVER_READY` line.
- `QUICKSILVER_EXIT_ON_STDIN_EOF=0` (dev only) turns off the stdin guard, for running the backend in the background with no stdin. The production client never sets it.

**Output streams:**
- stdout carries **only** the READY line.
- All logs go to stderr.
- The client must keep reading (or discarding) **both** streams. A full pipe would block the backend.

## Envelope
Every message has the same outer shape:
```json
{"type": "rates.update", "id": "c-12", "ts": "2026-11-19T21:04:05.123Z", "payload": {}}
```
- `type`: message name.
- `id`: string or `null`.
  - **Requests:** the sender picks the id. The client uses `"c-<n>"`.
  - **Replies:** echo the request's id.
  - **Server pushes:** `null`.
- `ts`: UTC, ISO-8601 with milliseconds and a `Z` suffix.
- `payload`: an object, always present (it may be empty: `{}`).

Rules:
- A receiver ignores fields it doesn't recognise. This lets new fields be added without breaking anything.
- An `id` that is neither a string nor `null` is `bad_json`, and the error goes back with id `null`.
- `ts` is informational. Receivers don't validate it or rely on it, so clock differences don't matter.
- Binary frames are `bad_json`, or `unauthorized` before `hello`.
- For an unknown `type`, the server replies with error `unknown_type` and **keeps the connection open**.
- Replies can arrive in a different order from the requests: a slow upstream call doesn't hold up later requests. The client matches replies to requests by `id`, never by order.

## Connection

### Handshake
- The client's first message must be `hello`, sent within **5 s** of connecting.
- Otherwise, or if the first message is anything else, the server sends error `unauthorized` and closes the connection.

**`hello`** (c→s)
```json
{"client_version": "0.1.0", "protocol_version": 1, "token": "9f2c…"}
```
**`welcome`** (s→c, echoes the hello's id)
```json
{"server_version": "0.1.0", "protocol_version": 1, "league": "Covens",
 "features": {"trade_api_enabled": true}, "health_interval_s": 5}
```
- `league` is the **active** league, the same value as `leagues.result.current`. That is the saved league, or the default league when none is saved or the saved one has ended. It's `null` if the backend has no league yet, or if the league can't be read within 500 ms (the handshake is never delayed for it). The client then learns the league from `leagues.list`. (Decided 2026-11-19; it was "the saved league".)
- `health_interval_s` is a number of seconds (5 in production; tests may use fractions).
- **Wrong token** → error `unauthorized`, then the server closes the connection.
- **Different `protocol_version`** → error `protocol_mismatch`, with `"expected": 1` in the payload, then the server closes the connection.
  - The client shows: "Backend and client versions don't match. Reinstall Quicksilver."

**Handshake rules in detail** (decided 2026-11-19)
- **Required `hello` fields:**
  - `protocol_version` (integer) and `client_version` (string), always.
  - `token` (string), whenever the backend has one.
- **Check order:**
  1. `protocol_mismatch`, so a client on another version always gets the "reinstall" message.
  2. `bad_request`, for a missing or mistyped field.
  3. `unauthorized`.

  Every handshake failure sends the error, then closes the connection with WebSocket close code **1008** (policy violation).
- **Anything before `hello`** gets `unauthorized`, then the connection closes. That includes invalid JSON, a binary frame, any other type, and a `hello` frame that isn't a valid envelope (for example no `payload` object, or an `id` that's neither a string nor `null`). `bad_request` is only for a valid `hello` envelope whose payload fields are missing or mistyped.
- **A second `hello`** after the handshake gets `bad_request`. The connection stays open.
- **Origin check:** an upgrade request that carries an `Origin` header is refused with HTTP 403.
  - Browsers always send `Origin`, and the Qt client doesn't, so this stops web pages from connecting to the backend, even in dev mode where there's no token.
  - The client must create its `QWebSocket` with an empty origin. Confirm this in F1.
  - Any `Origin` value counts, including `null` and an empty one. The check runs before upgrade validation, so a plain `GET /ws` with `Origin` also gets 403 (body `Forbidden`).

### `health` (s→c push)
Sent once right after `welcome`, then every `health_interval_s` seconds.
```json
{"uptime_s": 123,
 "sources": [
   {"name": "poe_ninja", "status": "ok", "last_success": "2026-11-19T21:00:00.000Z",
    "cache_age_s": 245, "detail": null, "rate_limit": null},
   {"name": "trade_api", "status": "idle", "last_success": null,
    "cache_age_s": null, "detail": null,
    "rate_limit": {"policy": "trade-search-request-limit", "queued": 0, "restricted_until": null}}
 ]}
```
`status` takes one of these values:

| `status` | Meaning |
|---|---|
| `idle` | Not used yet in this run |
| `ok` | The last request succeeded |
| `degraded` | The last request failed, but cached data is still being served (marked stale) |
| `down` | Requests are failing and there is no usable cache |

Source names:
- `poe_ninja` (Week 2)
- `trade_leagues`, the trade league list (Week 2)
- `trade_api` (Week 3)
- `client_log` (Week 4)

The client shows the sources in the order given.

### `error` (either direction)
Echoes the `id` of the message that caused it, or `null`.
```json
{"code": "unknown_league", "message": "League 'Foo' isn't available."}
```
| Code | When |
|---|---|
| `bad_json` | The frame isn't valid JSON, or isn't an object with `type` and `payload` |
| `bad_request` | A required payload field is missing or has the wrong type |
| `unknown_type` | The `type` isn't known (the connection stays open) |
| `unauthorized` | Bad or missing token, or a message sent before `hello` (then the connection closes) |
| `protocol_mismatch` | Versions differ (then the connection closes) |
| `unknown_league` | The league isn't in the current league list |
| `upstream_unavailable` | A data source can't be reached and there's no cached data to answer with (for a price check: only for poe.ninja-routed items; see Price check) |
| `internal` | A bug in the backend. Its details go to the backend log, not to the client. |

`message` is plain language for display. The client decides what to do based on `code`, never `message`.

## Dashboard

### `leagues.list` (c→s) → `leagues.result` (s→c)
- Request payload: `{}`.
- Reply:
```json
{"leagues": [{"id": "Covens", "text": "Covens"}, {"id": "Standard", "text": "Standard"}],
 "current": "Covens"}
```
- Leagues come from the trade league list, filtered to `realm == "pc"` and kept in source order (ADR-004, DATA_SOURCES).
- `current` is the active league, or `null`.

### `league.set` (c→s) → `league.changed` (s→c)
- Request payload: `{"league": "Covens"}`.
- Reply: `{"league": "Covens"}`.
- The backend saves the league to its settings file and restores it on the next launch (DASH-2).
- If the client is subscribed to rates, a fresh `rates.update` push follows.
- A league that isn't in the list gets error `unknown_league`.
- If the league list can't be fetched (nothing cached and the source is down), the league can't be checked, so the reply is error `upstream_unavailable` and nothing is saved.
- If the client is subscribed and the server has no rates for the new league (poe.ninja doesn't cover it, e.g. Ruthless, or the fetch fails with nothing cached), it pushes the rates error described under `rates.subscribe` instead of a `rates.update`.

**Default league:** if none is saved, the backend uses the first PC league in the list (the current challenge league), or `Standard` if the list can't be fetched.

**`league.changed` push** (decided 2026-11-21): whenever the active league changes without a `league.set` from this client (a default chosen on first run, a replacement for an ended league, or the `Standard` fallback), the server pushes `league.changed` with id `null` and payload `{"league": "<id>"}` to every connected client. A client that already showed that league can ignore it. Rates for the new league follow as usual for subscribed clients.

**Settings file:** `settings.json` in `:filename.basedir(:user_config, "Quicksilver")`. That is `%APPDATA%\Quicksilver\` on Windows and `~/.config/Quicksilver/` on Linux.

### `rates.subscribe` / `rates.unsubscribe` (c→s)
- Payload: `{}`.
- **Subscribe:** the server replies with a `rates.update` that echoes the id. After that it pushes a `rates.update` (id `null`) whenever the cache refreshes or the league changes.
- On a cold start the reply waits (up to the upstream timeout) for the backend to choose a league and fetch its rates. "No league chosen yet" alone is never answered with an error.
- **Unsubscribe:** the server replies with `rates.unsubscribed` (payload `{}`) and stops the pushes. A `rates.subscribe` reply that was already pending is still sent.
- If there's no data yet and the source is down, the server sends error `upstream_unavailable` instead. The subscription stays active, and data is pushed once it arrives. This error is a reply (it echoes the subscribe's id and has no `topic`). The rates error push below is different: id `null`, with `topic` and `league`.
- `league.set` to the league that's already active still triggers a fresh `rates.update` (or rates error push) for subscribed clients.
- **Rates error push** (decided 2026-11-19): when a subscribed client's league changes and there are no rates for the new league, the server pushes error `upstream_unavailable` with id `null` and two extra payload fields, `"topic": "rates"` and the `"league"` it applies to:
  ```json
  {"code": "upstream_unavailable", "message": "poe.ninja has no prices for this league.", "topic": "rates", "league": "Ruthless Covens"}
  ```
  The client clears the rates table and shows the message. A later `rates.update` for that league replaces it. The subscription stays active.

### `rates.update` (s→c)
```json
{"league": "Covens", "source": "poe_ninja", "fetched_at": "2026-11-19T21:00:00.000Z",
 "stale": false, "divine_chaos": 145.7,
 "rates": [
   {"id": "divine", "name": "Divine Orb", "chaos": 145.7, "divine": 1.0,
    "change_7d": -2.1, "volume_chaos": 120345.6}
 ]}
```
- Values are numbers.
  - `chaos` is the poe.ninja `primaryValue`.
  - `divine = chaos / divine_chaos`.
  - `change_7d` (sparkline total change, in percent) and `volume_chaos` may be `null`.
- `stale: true` means the fetch failed and this is cached data. The client shows its age (NFR-REL-3).
- Rows are sorted by `chaos`, descending.
- **Icons:** not in `rates.update`; see `icons.update` below (added 2026-12-05).

### `icons.update` (s→c push; added 2026-12-05, optional, `protocol_version` stays 1)
Currency icons, so the client can draw a small icon next to every currency it names (the rates table, the price panel and history, the map profit tab). The backend downloads them; the client only reads the local files the backend names (rule 1: the frontend never calls external services).
```json
{"icons": [
   {"id": "chaos",  "name": "Chaos Orb",  "path": "C:\Users\me\AppData\Local\Quicksilver\icons\chaos.png"},
   {"id": "divine", "name": "Divine Orb", "path": "C:\Users\me\AppData\Local\Quicksilver\icons\divine.png"}
 ]}
```
- **When:** to every client subscribed to rates. Once right after the `rates.update` reply to `rates.subscribe` if any icons are already cached, and again each time newly downloaded icons are ready (it always carries the **full** list, not a delta). A client that never subscribes to rates gets none.
- **Entries:** `id` is the same id as in `rates.update` rows; `name` is the display name, as used in `rates.update` `name` and in `price.result` item names, so the client can match by either. `chaos` (Chaos Orb) is always included once its icon is downloaded, even though it has no rates row.
- **`path`:** an absolute path to a PNG on this PC, in the backend's icon cache (`%LOCALAPPDATA%\Quicksilver\icons`). The client loads it with no network access. A missing or unreadable file means "no icon" for that entry.
- **Where they come from:** the image paths poe.ninja returns for each currency (GGG's `/gen/image/...` paths, tried on `web.poecdn.com` first and on `www.pathofexile.com` when the CDN's TLS chain is refused; same bytes), fetched by the integrations lane through a rate limiter, at most once per icon (re-checked when the league changes). They are GGG artwork, so they are never committed to the repo or bundled with the installer (COMPLIANCE.md).
- **Failure:** if downloads fail, the backend sends what it has (possibly nothing) and the client shows names without icons. No error message is sent for icons.
- **Size:** source images are usually 47–78 px squares; the client scales them to the font height.

## Price check (final for v1, 2026-11-23)
| Type | Direction | Purpose |
|---|---|---|
| `price.request` | c→s | Item text the client read from the clipboard after the user's hotkey press |
| `price.pending` | s→c | Interim reply: a trade API request for this check is queued behind a rate limit |
| `price.result` | s→c | Final reply: the outcome, the item summary and the price |
| `price.cancel` | c→s | Drop a check that's still waiting, so it doesn't use up the trade API's rate limit |
| `price.cancelled` | s→c | Reply to `price.cancel` |

**When the client may send `price.request`:** only as the direct result of a user action, i.e. a hotkey press (PC-1) or a click such as "check live listings" (PC-9). Never on a timer, on reconnect, or as a retry after an error (ADR-004, COMPLIANCE.md). After an error, the user presses the hotkey again.

### `price.request` (c→s)
```json
{"text": "Item Class: Rings\nRarity: Rare\n…", "mode": "auto"}
```
- `text` (string, required): the clipboard text exactly as read. CRLF or LF.
  - Text over **16 KiB**, or text that isn't a PoE item, gets `price.result` with status `not_an_item` (PC-7). It isn't a `bad_request`.
- `mode` (string, optional, default `"auto"`):
  - `"auto"`: route by item kind (ADR-004). poe.ninja for what it covers, the trade API for rares, magic items and poe.ninja misses.
  - `"trade"`: the "check live listings" button (PC-9). Always use the trade API for this item, even if poe.ninja covers it.
  - Any other value is `bad_request`.
- The check uses the **active league** (the same value as `leagues.result.current`). The result says which league it used.
- A missing or non-string `text` is `bad_request`. With no active league and none obtainable, the reply is error `upstream_unavailable`.

### Reply sequence
For one `price.request` id, the server sends **zero or more `price.pending`**, then **exactly one** final message: `price.result`, or an `error`. Every message echoes the request's id. Only the final message completes the request: a `price.pending` doesn't. (This is the one place where a request gets more than one reply.) A request cancelled with `price.cancel` (`cancelled: true`) gets no further messages.

### `price.pending` (s→c, interim)
```json
{"reason": "rate_limited", "wait_s": 8.5, "position": 2,
 "league": "Covens", "item": {"name": "Gale Coil", "base_type": "Two-Stone Ring", "rarity": "rare", "item_class": "Rings"}}
```
- Sent when a trade search or fetch for this check is queued behind a rate limit (PC-6). Sent again when the estimate changes, but at most once per second.
- `reason`: `"rate_limited"` for now. Receivers ignore unknown reasons and show a generic "waiting".
- `wait_s`: estimated seconds until the request is sent (number, or `null` if unknown).
- `position`: 1-based place in the trade queue (number, or `null`).
- `item`: the item summary (see below; fields may be partial), so the overlay can show the name while it waits.
- Not sent for poe.ninja-priced items. Those are answered from the cache within the NFR-PERF-1 budget.

### `price.result` (s→c, final)
```json
{"status": "priced",
 "league": "Covens",
 "item": {"name": "Headhunter", "base_type": "Leather Belt", "rarity": "unique", "item_class": "Belts",
          "item_level": 84, "corrupted": false, "links": null, "stack_size": null,
          "gem_level": null, "gem_quality": null, "map_tier": null, "variant": null},
 "source": "poe_ninja",
 "price": {"median": {"chaos": 9120.0, "divine": 43.8}, "low": null, "high": null,
           "stack_total": null, "display": "divine"},
 "confidence": "high",
 "listing_count": 312,
 "fetched_at": "2026-11-23T18:00:00.000Z",
 "stale": false,
 "trade_url": null,
 "can_check_live": false,
 "reason": null,
 "message": null}
```
**`status`** (the client decides what to show from this and never from `message`):

| `status` | Meaning | Fields that are set |
|---|---|---|
| `priced` | An estimate was found | `item`, `source`, `price`, `confidence`, `listing_count`, `fetched_at`, `stale` |
| `no_matches` | The source was searched but has no listings or entry for this item | `item`, `source`; `trade_url` if a trade search was made |
| `trade_link` | No in-app price; the user can open the search on the trade site (PC-8) | `item`, `trade_url`, `reason` |
| `not_an_item` | The text isn't a PoE item (PC-7) | none (`item` is `null`) |
| `unsupported` | It's an item, but a kind Quicksilver can't price yet (PC-2) | `item`, `message` |

Receivers treat an unknown `status` like `unsupported`.

Fields:
- `league`: the league the check used. It's `null` only for `not_an_item`.
- `item`: the parsed summary below, or `null`.
  - `rarity`: `"normal"`, `"magic"`, `"rare"`, `"unique"`, `"currency"`, `"gem"`, `"divination_card"` or `"other"`.
  - `links` is the largest linked socket group (`null` if the item has no sockets).
  - The other fields are `null` when they don't apply.
  - The backend may add fields; receivers ignore what they don't know.
- `source`: `"poe_ninja"`, `"trade_api"`, or `null`.
- `price`: each value is `{"chaos": number, "divine": number}` or `null`, and is **per unit**. `divine` uses the same `divine_chaos` rate as `rates.update` for that league.
  - poe.ninja gives a single value: `median` is set, `low` and `high` are `null`.
  - The trade API sets `low`, `median` and `high` from the fetched listings (at most 10 per check, PC-4). Listings priced in other currencies are converted to chaos with the league's poe.ninja rates. Listings whose currency can't be converted are skipped.
  - `stack_total`: per-unit `median` × `stack_size`, when `stack_size` > 1; otherwise `null`.
  - `display`: `"chaos"` or `"divine"`, the **one** currency the client shows. The client shows `median`, `low`, `high` and `stack_total` in that currency only (decided 2026-11-23). Both values stay in the payload, for the history and for later use.
    - Trade API: the currency most of the used listings were priced in. A listing in divine counts as divine; any other currency counts as chaos. On a tie, it goes by value (below).
    - poe.ninja: by value. `"divine"` when `median.divine` ≥ 1, otherwise `"chaos"`.
    - A client that gets no `display` (an older backend) shows both values.
- `confidence`: `"high"`, `"medium"` or `"low"`. The backend sets the thresholds (B4) and records them in DATA_SOURCES.md.
- `listing_count`: poe.ninja's listing count, or the trade search's total result count. A number, or `null`.
- `fetched_at` / `stale`: when the source data was fetched, and whether it's cached data served after a failed refresh (as in `rates.update`).
- `trade_url`: an `https://www.pathofexile.com/trade/search/<league>/…` link that opens this search in the browser, or `null`. It's always set for `trade_link`, and set whenever the trade API was used. The client opens it only when the user clicks it.
- `match` (added 2026-11-24; optional, so `protocol_version` stays 1): how close the listings behind a trade API `price` are to the item. `null` for poe.ninja prices and for every status but `priced`.
  - `"close"`: the listings came from the **strict** search (every searched stat at 90% or more of the item's value; PC-4).
  - `"floor"`: the strict search found fewer than 2 listings, so the price comes from the **core** search (the item's 2 most important stats at full value) or, if that found none, the **relaxed** search (the looser 80% query). Those are weaker items, so the price is a floor: the item is likely worth more. `confidence` is always `"low"`; `listing_count` is the relaxed search's count; `trade_url` opens the **strict** search, so the user can see what (little) is listed at that level.
  - A client that gets no `match`, or one it doesn't know, shows the price as it would for `"close"`.
- `strong_base` (added 2026-11-26; optional, so `protocol_version` stays 1): set when the item is a **strong crafting base** at a high enough item level, otherwise `null`. It can be set for any `status` that has an `item` (`priced`, `no_matches`, `trade_link`, `unsupported`), because a good base is worth keeping whatever its price.
  - Shape: `{"base_type": "Leviathan Gauntlets", "min_item_level": 85, "note": "Highest pure Armour"}`. `note` is a short reason and may be `null`.
  - Only for Normal, Magic and Rare items (never uniques), and only when the item's base type is on the backend's strong-base list (`backend/priv/pricing/strong_bases.json`) and its item level is at least that entry's `min_item_level`.
  - The client shows **"Strong base type!"** with the note, alongside (not instead of) the price. A client that gets no `strong_base` shows nothing extra.
- `can_check_live`: `true` when the client should offer "check live listings" (PC-9): `source` is `poe_ninja`, confidence is `low`, and the trade API is enabled.
- `reason` (only for `trade_link`):
  - `"trade_api_disabled"`: the kill switch is off.
  - `"trade_api_unavailable"`: the trade API can't be reached, or is locked out for longer than the backend will queue.
- `message`: plain language for display, or `null`.

Errors for `price.request`:
- `bad_request`: `text` is missing, or `mode` is unknown.
- `upstream_unavailable`: the item routes to poe.ninja, poe.ninja can't be reached, and there's no cached data. (Trade API problems become `trade_link`, never an error.)
- `internal`.

### `price.cancel` (c→s) → `price.cancelled` (s→c)
- Request payload: `{"request_id": "c-12"}`, the id of an earlier `price.request` from this connection.
- Reply: `{"request_id": "c-12", "cancelled": true}`.
  - `cancelled: true`: the check was dropped before its remaining trade requests were sent. No more messages come for `c-12`.
  - `cancelled: false`: it had already finished, its requests were already sent, or the id is unknown. Its `price.result` may still arrive (or already has), and the client ignores it.
- The client sends `price.cancel` when the user dismisses a pending check or starts a new one. Checks are also dropped when their connection closes.
- A missing or non-string `request_id` is `bad_request`.

**History** (F5): the client keeps the session's price-check history itself, from the `price.result` messages. The backend doesn't store it in v1.

## Builds: Path of Building (added 2026-12-12, optional, `protocol_version` stays 1)
Reads builds made in Path of Building Community (PoB), the community's build planner. PoB has no API: Quicksilver reads PoB's build format, which is an XML document. A PoB "export code" is the same XML, zlib-compressed and URL-safe base64-encoded. The backend does all reading, decoding and fetching; the client only shows the result.

### `build.list` (c→s) → `build.list.result` (s→c)
- Request payload: `{}`.
- Reply:
```json
{"folder": "C:\\Users\\me\\Documents\\Path of Building\\Builds",
 "builds": [{"id": "AFFLICTION/hexblast.xml", "name": "hexblast", "folder": "AFFLICTION",
             "modified": "2026-11-30T12:00:00Z", "class": "Shadow", "ascendancy": "Trickster", "level": 94}]}
```
- `folder` is PoB's saved-builds folder (`Documents\Path of Building\Builds`, using the Windows Documents folder), or `null` if it doesn't exist. `builds` is then `[]`.
- `id` is the path relative to `folder`, with `/` separators. It is the only way to name a saved build in `build.load`. Newest `modified` first. At most 500 entries; subfolders are searched up to 3 levels deep. `class`, `ascendancy` and `level` may be `null` if the file can't be read (the entry is still listed).

### `build.load` (c→s) → `build.result` (s→c)
- Request payload: `{"source": "saved" | "code" | "link", "value": "<id | export code | URL>"}`.
  - `saved`: an `id` from `build.list`. The backend refuses anything outside `folder` (`..`, absolute paths, drive letters).
  - `code`: a PoB export code (whitespace trimmed; at most 512 KiB).
  - `link`: `https://pobb.in/<id>` or `https://pastebin.com/<id>` only (the backend fetches the raw code through its rate-limited client). Other hosts get `unsupported_link`.
- Reply:
```json
{"name": "hexblast", "class": "Shadow", "ascendancy": "Trickster", "level": 94,
 "tree_version": "3_23", "tree_data": "ok",
 "main_skill": "Hexblast",
 "stages": [
   {"title": "For levelling tree check POB notes", "points": 38,
    "keystones": [], "notables": ["Arcane Capacitor"], "ascendancy": [],
    "added": {"points": 38, "keystones": [], "notables": ["Arcane Capacitor"]}},
   {"title": "Final Tree lvl 100", "points": 123,
    "keystones": ["Elemental Overload"], "notables": ["Arcane Capacitor", "Heart of Thunder"], "ascendancy": ["Polymath"],
    "added": {"points": 85, "keystones": ["Elemental Overload"], "notables": ["Heart of Thunder"]}}
 ],
 "item_sets": [
   {"title": "Endgame", "items": [
     {"slot": "Gloves", "name": "Doom Grip", "base_type": "Sorcerer Gloves", "rarity": "rare",
      "item_level": 84, "text": "Item Class: Gloves\r\nRarity: Rare\r\nDoom Grip\r\nSorcerer Gloves\r\n--------\r\n..."}]}
 ],
 "notes": "…",
 "export_code": "eNrt…"}
```
- **`stages`:** PoB's passive trees ("specs"), sorted by `points` ascending so they read as a levelling path. `title` is PoB's own title (a fallback "Tree N" if empty). `points` is the number of allocated passive nodes, not counting the class start or ascendancy nodes. `added` compares with the previous stage in this order (the first stage's `added` is the whole stage). `ascendancy` lists ascendancy notables.
- **`tree_data`:** `"ok"` when node names were available; `"missing"` when the passive tree data couldn't be loaded (offline with nothing cached). Then `keystones`, `notables`, `ascendancy` and `added`'s name lists are `[]` and only `points` are set. Tree data comes from GGG's official `skilltree-export` data on GitHub, downloaded and cached by the backend; it may be a newer tree version than the build's `tree_version`, so a renamed or removed node is simply left out.
- **`item_sets`:** PoB's item sets in file order (`title` falls back to "Item set N"). Each item is one equipped slot (`slot` as PoB names it, e.g. "Weapon 1", "Body Armour", "Ring 2", "Flask 1"; abyssal and jewel sockets included only when an item is in them). `text` is the item rewritten in the game's Ctrl+C format, so the client can price it with a normal `price.request {text, mode: "auto"}`. `rarity` uses `price.result`'s values.
- **`notes`:** PoB's build notes as plain text, PoB colour codes (`^1`, `^xRRGGBB`) removed, at most 20,000 characters.
- **`export_code`:** the build as a PoB export code, so the client can offer "Copy PoB code" (paste into PoB's Import). For `code` and `link` sources it is the input code.
- **Errors** (`error` reply): `build_not_found` (no such saved build), `bad_build` (the file or code isn't a valid PoB build), `unsupported_link`, `upstream_unavailable` (the link couldn't be fetched). Nothing is cached between loads except the tree data and fetched links (24 h).
- **Details settled in the implementation (2026-12-12):** `name` is `null` for `code` and `link` loads (PoB's XML has no build name; the client shows the class and ascendancy instead). A `build.load` superseded by a newer one on the same connection gets no reply. In `build.list`, `folder` is `""` for builds at the top level. Passive-tree jewel sockets appear in `item_sets` with `slot` `"Jewel <nodeId>"`.
- **Opening PoB:** the client may start PoB's own exe (no arguments) when the user clicks "Open in Path of Building". It never sends input to PoB and never edits PoB's files.
- **Drawing the tree:** not in this version (a "Passive tree" page shows "Work in progress").

## Updates (added 2026-12-13, optional, `protocol_version` stays 1)
The backend checks GitHub Releases for a newer Quicksilver, downloads the installer and checks it; the client shows it and, only when the user clicks, runs it. Owner decision: download in the background, then ask; never install by itself.

- **Source:** `GET https://api.github.com/repos/dxu13UW/Quicksilver/releases/latest` (drafts and prereleases are never returned by `latest`). Checked when the client sends `update.check` after `welcome`, then every hour, through the rate-limited integrations client (GitHub allows 60 unauthenticated requests per hour per IP; we use at most ~1).
- **Newer:** the release's `tag_name` without its leading `v` parses as `MAJOR.MINOR.PATCH` and is greater than the running backend's version (from `VERSION`). Anything else (equal, older, unparsable) is "no update".
- **Assets:** the release must have (at least) the assets `Quicksilver-Setup.exe` and `Quicksilver-Setup.exe.sha256`. The `.sha256` file is one line, `<64 hex> <two spaces or one space> Quicksilver-Setup.exe`. The installer download is capped at 200 MB and must hash to that value; otherwise it is deleted and the update is `failed`.
- **Where:** downloaded to `%LOCALAPPDATA%\Quicksilver\updates\Quicksilver-Setup-<version>.exe` (a `.part` file renamed when complete and verified). Older files in that folder are deleted once a newer one is ready, and when the running version is equal to or newer than them.
- **Off switch:** `client.ini` `[updates] check=false` makes the client send `update.check` with `enabled: false`; the backend then makes no requests.
- Downloads go only to `api.github.com` and the host GitHub redirects asset downloads to (an allowed list; the backend reads the redirect itself and never follows one blindly). TLS verification is never relaxed. OTP 27.2 rejects that host's certificate chain (see DATA_SOURCES), so the asset files are fetched with Windows' own `%SystemRoot%\System32\curl.exe` (Schannel, Windows certificate store, https only, no redirects, size cap); the SHA-256 check is the backend's. If curl is missing or the download can't happen, the state is `available` with a `download_error` and the client offers the release page instead.

### `update.check` (c→s)
`{"enabled": true}`: sent once after `welcome`, and again whenever the user picks "Check for updates now" (then the backend checks at once, at most once a minute). `enabled: false` stops checking.

### `update.status` (s→c; push, and the reply to `update.check`)
```json
{"state": "ready", "current": "0.5.0", "latest": "0.5.1",
 "release_url": "https://github.com/dxu13UW/Quicksilver/releases/tag/v0.5.1",
 "notes": "...", "installer_path": "C:\\Users\\...\\updates\\Quicksilver-Setup-0.5.1.exe",
 "sha256": "<64 hex>", "download_error": null, "checked_at": "2026-12-13T21:00:00Z"}
```
- `state`: `disabled` | `checking` | `up_to_date` | `available` (newer found; downloading or download not possible) | `ready` (downloaded and verified) | `failed` (the release or its file is bad: `bad_release`, `hash_mismatch`, `too_large`). A download that simply can't happen right now (`offline`, `rate_limited`, `tls`; a disk error counts as `offline`) stays `available` with `download_error` set, so the client can offer the release page.
- `latest`, `release_url`, `notes` (release body, plain text, cut to 4 000 characters) are present from `available` on; `installer_path` and `sha256` only in `ready`.
- `release_url` is always under `https://github.com/dxu13UW/Quicksilver/releases/`; the client checks that before opening it.

**Installing (client only):** on the user's click, the client hashes `installer_path` again (it must still match `sha256` and still be inside the updates folder), starts it with `/SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS` through `ShellExecuteExW` (the installer needs admin rights, so Windows shows the UAC prompt; `QProcess` can't start it), and quits; if the user declines UAC the client keeps running and says "Update cancelled"; the installer relaunches Quicksilver when done. Nothing is installed without the click.

## Trade overlay (dropped 2026-11-29)
Not built: GGG's async trading replaced most whisper trades (PLAN Week 4). Kept for reference only; no messages below are implemented.
| Type | Direction | Purpose |
|---|---|---|
| `trade.incoming` | s→c (push) | Buyer, item, price, stash tab name, left/top position, league |
| `trade.dismiss` | c→s | User closed a request |

## Session (draft, later)
| Type | Direction | Purpose |
|---|---|---|
| `session.update` | s→c (push) | Current zone, time in zone, maps run today |

## Open points
- Whether quick-reply text is built by the client or the server. Either way, the **user** presses the key that sends it (one action per keypress).
