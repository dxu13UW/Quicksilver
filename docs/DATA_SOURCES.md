# Data sources

**Rule:** every external call goes through a backend client with caching and a rate limiter. Each source must be checked against its current terms before it is used. Endpoints were checked live on **2026-11-15**. Facts are marked **verified** (seen in a live response or quoted from official docs) or **unverified** (expected, not yet seen). None of these endpoints has a formal contract, so re-check them before each league.

**All URLs live in one module**: `Quicksilver.Integrations.Urls` (backend, I1/I2). The poe.ninja move on 2026-11-15 (see below) is exactly the risk this table warned about. The next move should be a one-file change.

| Source | Used for | Auth | Notes / risks |
|---|---|---|---|
| **Official trade API** (`www.pathofexile.com/api/trade/search` + `/fetch`) | Pricing rares and anything poe.ninja doesn't cover | None (verified) | Not in GGG's developer API reference (see Compliance note). Search and fetch have **separate** rate-limit policies, announced in headers. |
| **Official trade static data** (`/api/trade/data/stats`, `items`, `static`) | Mapping parsed mods to stat IDs; base/unique names; currency ids for searches | None (verified) | Large responses. Cache per league and refresh daily. |
| **Trade league list** (`/api/trade/data/leagues`) | League selector (preferred) | None (verified) | Its ids are the ones the trade API expects. Filter `realm == "pc"`. |
| **Legacy league list** (`api.pathofexile.com/leagues`) | Fallback league selector | None (verified) | Undocumented legacy endpoint with its own limit policy. The documented `GET /league` needs OAuth (verified 401 without a token). |
| **poe.ninja** (`poe.ninja/poe1/api/...`) | Currency rates; prices for every ADR-004 poe.ninja kind (29 overview types, see "Implementation (Week 3)") | None (verified) | No formal contract. **Moved on or before 2026-11-15**: the old `/api/data/*` endpoints now return 404. Follow its `Cache-Control` header. |
| **Official developer API (OAuth)** | Stretch: reading the user's own stash tabs | OAuth app registered with GGG; approval is manual and can take time | Not needed for the MVP. The trade overlay uses Client.txt, not the API. |
| **Currency icons** (`web.poecdn.com/gen/image/...`, fallback `www.pathofexile.com/gen/image/...`) | Icons next to currency names (Stretch "Currency icons", PROTOCOL `icons.update`) | None (verified) | GGG artwork: downloaded on the user's PC only, never committed or bundled. Image paths come from poe.ninja's Currency overview. The CDN's TLS chain fails with OTP 27.2 (see "Implementation (currency icons)"). |
| **Official Currency Exchange history** (`web.poecdn.com/api/currency-exchange`) | Possible later use: official currency volume/ratio history | None, per docs (unverified live) | Hourly historical digests only; the current hour can't be queried. Not used for live prices. |
| **Passive tree data** (GGG `skilltree-export` on GitHub: `raw.githubusercontent.com/grindinggear/skilltree-export/master/data.json`, fallback `api.github.com/repos/grindinggear/skilltree-export/contents/data.json`) | Node names for the build page (PROTOCOL "Builds: Path of Building", `tree_data`) | None (verified 2026-12-12) | GGG's own official export, the data PoB itself uses. ~6.7 MB JSON. raw.githubusercontent.com's TLS chain is rejected by OTP 27.2, so downloads go through GitHub's API host (see "Implementation (build page)"). |
| **Quicksilver releases** (`api.github.com/repos/dxu13UW/Quicksilver/releases/latest`, assets via `/releases/assets/{id}` → `release-assets.githubusercontent.com`) | Update checker (PROTOCOL "Updates"): newer version, installer download | None (verified 2026-12-13) | Our own repo. 60 unauthenticated API requests per hour per IP (shared with the passive tree fallback). The asset host's TLS chain is rejected by OTP 27.2, so asset bytes are downloaded with Windows' `curl.exe` (Schannel) instead (owner decision 2026-12-13; see "Implementation (update checker)"). |
| **pobb.in** (`pobb.in/<id>/raw`) and **pastebin.com** (`pastebin.com/raw/<id>`) | Build links pasted by the user (`build.load` with `source: "link"`) | None (verified 2026-12-12) | Community paste sites, no API contract. Only fetched when the user loads a link. No rate-limit headers. |
| **poewiki.net** (Cargo queries) | Item base data, unique info | None | Optional enrichment. Not checked yet. |
| **Client.txt** (local file) | Trade whispers, zone changes, session tracking | n/a | Path depends on install. Auto-detect both the Steam and standalone default paths, with a user override in settings (decided 2026-11-15). |

## Rules for every client

### User-Agent
- GGG's developer docs (verified) say any application using their API must send an identifiable User-Agent with this prefix: `OAuth {clientId}/{version} (contact: {contact}) ...`.
- Until we have an OAuth client id, use `Quicksilver/{version} (contact: https://github.com/dxu13UW/Quicksilver)`. Once one is registered, switch to the `OAuth ...` form.
- The contact is the repo URL (decided 2026-11-15), so no personal email appears in requests.
- Send the same User-Agent to poe.ninja and every other host.

### Reading GGG rate-limit headers
These header semantics are verified from GGG's developer docs and match the live responses.

| Header | Meaning |
|---|---|
| `X-Rate-Limit-Policy` | Name of the policy for this request. Key the limiter on this name, not on the URL. |
| `X-Rate-Limit-Rules` | Comma-separated rule names, e.g. `Ip` (an `Account` rule is possible when authenticated; unverified). |
| `X-Rate-Limit-{Rule}` | Comma-separated tiers, each `max hits : period s : restriction s` (the lockout if the tier is broken). |
| `X-Rate-Limit-{Rule}-State` | Same tiers, each `current hits : period s : active restriction s` (0 = not restricted). |
| `Retry-After` (on 429) | Seconds to wait before the restriction ends. Verified in the docs; not seen live (we never hit a 429). |

Client behaviour:
- **Cold start:** until a policy's headers have been seen, allow one request in flight for that policy.
- **Before each request,** check every tier of every rule. If sending would take the hits in `period` above `max hits`, **queue** the request until the oldest relevant hit leaves the window (plus a 500 ms safety margin for clock and network skew). Never drop the request. The state header gives a count but no window start, so keep our own timestamps per policy and resync them from `-State` on each response (if the server counts more hits than we do, add the difference as hits at "now").
- **A 429 with no rate-limit headers at all** (e.g. from a CDN): pause that endpoint family for `Retry-After`, or 60 s if that is missing too. This is a back-off, not a rate.
- **Update on every response.** GGG says limits are dynamic and can change at any time.
- **On 429:** pause the whole policy for `Retry-After` seconds, or for the active restriction in `-State` if that is larger. Don't retry sooner. GGG warns that frequent violations can get access revoked.
- **Example only, observed 2026-11-15. Never use these as constants:**
  - search (`trade-search-request-limit`): `x-rate-limit-ip: 5:10:60,15:60:300,30:300:1800,600:21600:3600`
  - fetch (`trade-fetch-request-limit`): `x-rate-limit-ip: 12:4:10,16:12:300,50:300:300,1000:21600:1800`
  - legacy leagues (`ladder-view`): `x-rate-limit-ip: 5:5:10,10:10:30,15:10:300`
- The trade `data/*` endpoints returned **no** rate-limit headers (verified), only `cache-control: public, max-age=…`. Still send them through the same client, with one request in flight.
- poe.ninja sends **no** rate-limit headers either (verified 2026-11-19). Same treatment: one request in flight.

### Implementation (I1/I2, 2026-11-19)
- Client: `Quicksilver.Integrations.HTTP.get_json/2` over `mint` (one connection per request, HTTP/1.1). TLS uses `verify: :verify_peer` with OTP's `:public_key.cacerts_get()`. Verified from Erlang/OTP 27.2 against both www.pathofexile.com and poe.ninja.
- Sends `accept-encoding: gzip`; both hosts answer with gzip (verified). With `br` offered (curl), poe.ninja answers in brotli, which we don't decode, so we never offer it.
- Gzip is inflated in bounded chunks (`:zlib.safeInflate`) with a cap on the **decompressed** size: the request's `:max_body` (icons: 1 MiB), else 128 MiB. Over the cap the request fails with `{:transport, :body_too_large}` (same as a too-large wire body; not retried); truncated or corrupt gzip is `{:decode, {:gzip, _}}`. A gzip bomb therefore costs at most the cap in memory (security review #6, 2026-12-12).
- Limiter: `Quicksilver.Integrations.RateLimiter`, keyed by endpoint family (bucket); a bucket maps to the policy named in `X-Rate-Limit-Policy` once seen.
- Week 2 kept two poe.ninja overviews fresh for the current league only: `Currency` (exchange; feeds `rates.update`) and `UniqueAccessory` (stash). Week 3 tracks every ADR-004 type (next section). The list is configurable (`Quicksilver.Integrations.Config`).
- Tests replay recorded responses (`backend/test/fixtures/integrations/`, some trimmed) through a fixture adapter. In the test env the real adapter is replaced by one that refuses all requests. `QUICKSILVER_OFFLINE=1` does the same for a dev run.

### Implementation (I3, trade API, 2026-11-23)
- Client: `Quicksilver.Integrations.Trade`; B4 uses the `Quicksilver.Integrations.trade_*` functions (API in that module's moduledoc). Search is `HTTP.post_json/3`, fetch and data are `HTTP.get_json/2`: same User-Agent, same limiter.
- Limiter buckets: `:trade_search` and `:trade_fetch`. They map to `trade-search-request-limit` and `trade-fetch-request-limit` once the headers have been seen. `:trade_data` covers the three static endpoints, which send no rate-limit headers, so one request is in flight at a time.
- **On demand only (ADR-004).** Requests run in the caller's process when a user asks. Nothing runs at startup or on a timer, and nothing is retried. Static data is fetched the first time pricing needs it.
- **Queueing is observable.** A queued request reports its 1-based position and estimated wait to the caller. It reports again when either changes (the wait by 1 s or more), at most once per second. This feeds PROTOCOL `price.pending`. The estimate replays the tiers learned from the headers over the queue ahead, so it assumes no other client shares our IP.
- **Longest wait: 60 s** by default (`:max_wait_s`). The limiter estimates a request's wait before sending it. If the wait would be longer (for example during a 300 s restriction), the request isn't sent and the call returns `{:rate_limited, until}`. B4 then shows the "Open on trade site" fallback. This is a deliberate refusal that the caller sees, not a silent drop.
- **429:** the whole policy pauses for `max(Retry-After, active restriction)`. The call that got the 429 returns `{:rate_limited, until}` and isn't retried.
- **Cancel (`price.cancel`):** a queued search or fetch is removed before it's sent. If the search has already been sent, the fetch is skipped. Once the fetch has been sent, cancelling does nothing.
- **Per-check budget (B4, PC-4, changed 2026-11-24/25): at most 3 searches + 1 fetch.** Rare gear (weapons, armour, jewellery, jewels) goes down a ladder, and each step runs only when the one before came up short:
  1. **Strict:** every stat at 90% of the item's value, all required, plus defences or pDPS/eDPS.
  2. **Core:** sent only if strict found fewer than 2 listings. It searches the item's 2 highest-priority stats at 100%. The priorities are data, set per item class in `backend/priv/pricing/core_priorities.json`. Core is skipped when the item has none of its priority stats.
  3. **Relaxed:** sent only if core found nothing or was skipped. It searches at 80%, any n−1.

  So the 3rd search is sent only after both the strict and core searches came up short. Only one search's listings are fetched. When strict (≥ 2) or core (≥ 1) has results, its fetch reuses the cached search, so no extra search is sent. Every other item makes 1 search + 1 fetch, as before. All searches use the same limiter queue (`price.pending` covers each), and a `price.cancel` between any two searches stops the rest. If a search after the first is locked out or fails, the "Open on trade site" fallback is shown, with the strict search's link.
- **Kill switch:** `trade_api_enabled` (settings) is read on every call. When it is off, nothing is sent and the call returns `{:error, :disabled}`.
- **Personal data:** fetched listings are reduced to the price (raw `amount` + `currency` id), the `indexed` time and item basics (name, type line, base type, rarity, ilvl, identified, corrupted). Seller account and character names, `whisper`, the stash tab and position, and the item `note` are dropped when the response is parsed and are never stored. The recorded fetch fixture uses placeholder seller names.
- **Trade-site links:**
  - For a search that was made: `https://www.pathofexile.com/trade/search/{league}/{search id}`.
  - For a query that was never sent (kill switch off, or locked out): `https://www.pathofexile.com/trade/search/{league}?q={search body JSON}`. The site's `?q=` query-in-URL form is **unverified**: it is a web page, so we can't check it from the API. If it stops working, the fallback is the league's empty search page.

### Implementation (Week 3, all poe.ninja types for B4, 2026-11-23)
- B4 calls `Quicksilver.Integrations.item_prices(type, opts)`. The type list, line fields and item kind → type mapping are in the `Quicksilver.Integrations` moduledoc. `Integrations.poe_ninja_types/0` returns the tracked list.
- **Tracked for the current league (29 types):**
  - Exchange overview (13, eager): `Currency`, `Fragment`, `DivinationCard`, `Essence`, `Fossil`, `Resonator`, `Oil`, `DeliriumOrb`, `Omen`, `Tattoo`, `Artifact`, `Runegraft`, `AllflameEmber`.
  - **Not requested: `Scarab`.** Scarabs were removed from the game in 3.30 (2026-11-24), and the overview was already empty. A legacy scarab gets no poe.ninja price.
  - Stash item overview (14, eager): `UniqueWeapon`, `UniqueArmour`, `UniqueAccessory`, `UniqueFlask`, `UniqueJewel`, `UniqueMap`, `UniqueRelic`, `UniqueTincture`, `SkillGem`, `ClusterJewel`, `Map`, `BlightedMap`, `BlightRavagedMap`, `Invitation`.
  - Stash item overview, **on demand**: `BaseType`.
- **Refresh policy.**
  - Eager types are fetched once a league is known, then each is refetched when its own TTL runs out (never early).
  - `BaseType` is fetched the first time a price check asks for it. After that it is kept fresh the same way for as long as it's used. After 2 h with no request it stops being refreshed, and its data is dropped once it expires.
  - Why `BaseType` is on demand: it is ~1 MB gzipped and 8.7 MB of JSON (18,650 lines). That is 46% of all poe.ninja traffic and the biggest parse and memory spike (NFR-PERF-4), for the item kind priced least often. Everything else is cheap enough to keep warm, so the NFR-PERF-1 2 s budget is met from cache.
- **Traffic estimate** (sizes measured 2026-11-23, gzip):
  - The 28 eager types total about **1.15 MB per refresh**. The largest are `SkillGem` 0.54 MB, `UniqueArmour` 0.22 MB, `UniqueWeapon` 0.15 MB and `UniqueAccessory` 0.09 MB; the rest are under 0.05 MB each.
  - With a 1800 s `max-age` (minus the CDN `Age`), that is 28 requests and about 2.3 MB per ~30 min, or about 4.6 MB/h.
  - `BaseType` adds about 2 MB/h, only while it is in use.
  - The responses are Cloudflare cache hits (`cf-cache-status: HIT`), so this load lands on the CDN, not poe.ninja's origin.
- **Pacing.**
  - One request in flight (bucket `:poe_ninja`), with **1 s between requests** within a refresh cycle (`:request_gap_ms`).
  - The server chooses each next request, in this order: a type a caller is waiting for (no gap), then `Currency`, then list order.
  - Each overview is stored, pushed and answered as soon as it arrives. A cold start warms all 28 types in about 40-60 s, and a price check during warm-up waits only for the request in flight plus its own.
- **Cold reads.** `item_prices/2` waits up to `:timeout` (default 5 s) when nothing is cached yet but a fetch can be made, e.g. the first `BaseType` check or right after start. Once the cache is warm it never waits for the network. `timeout: 0` never waits.
- **Empty overviews.** An overview with empty `lines` is cached as empty with the normal TTL, so `item_prices` returns `items: []` and the price check falls back per ADR-004. `Currency` is the exception: it has to have rates, so empty `lines` there is an error.
- **Memory.**
  - JSON is decoded with `strings: :copy`, so kept fields don't pin the multi-MB response body.
  - Lines keep only the fields B4 needs.
  - Expired entries of other leagues are dropped, as are entries past `stale-if-error`.
- **Health `poe_ninja`:**
  - `degraded` when **any** tracked type's last refresh failed. The detail is "showing cached data: …" if every failed type still has cached data, otherwise "some prices unavailable: …".
  - `down` only when there are no Currency rates, or poe.ninja doesn't cover the league.

### Implementation (currency icons, 2026-12-05)
- Server: `Quicksilver.Integrations.Icons`. API for the gateway: `Quicksilver.Integrations.icons/0` and PubSub topic `:icons` (moduledocs).
- **Source:** the poe.ninja `Currency` exchange overview we already fetch, so there is no extra poe.ninja request. `core.items` (chaos, divine) come first, then `items`. Each has `{id, name, image}`, and `image` is a path relative to `https://web.poecdn.com` (verified 2026-12-05, e.g. `/gen/image/WzI1…/46a2347805/CurrencyRerollRare.png` = Chaos Orb). Chaos Orb has no rates row but is in both `core.items` and `items`. 107 icons for Covens on 2026-12-05. Only `https` URLs on `web.poecdn.com` are accepted (`Urls.poe_cdn_image/1`).
- **Host problem (verified 2026-12-05):** `web.poecdn.com` (Akamai) serves a Let's Encrypt chain `YE2` → `Root YE` → `ISRG Root X2` → `ISRG Root X1`. OpenSSL accepts it, but Erlang/OTP 27.2 (`ssl` 11.2.6, the ERTS in our release) fails the handshake with `unsupported_certificate` / `key_usage_mismatch`: the intermediate has `keyCertSign, cRLSign` plus EKU `serverAuth, clientAuth`. **`www.pathofexile.com` serves the same `/gen/image/...` paths** (Cloudflare, `cache-control: public, max-age=86400`, byte-identical PNGs, verified with md5). So the client tries the CDN first. On a TLS alert, no HTTP request was made, so there is no 4xx. It then uses `www.pathofexile.com` (`Urls.poe_image_mirror/1`). **The refusal is remembered** in `icons/index.json` (`cdn_tls`: `refused_at` and the `ssl` version). For **7 days**, or until the `ssl` version changes, downloads go straight to www, across restarts too. After that the next download probes the CDN once. If the CDN answers, the record is cleared; if it refuses again, the record is renewed. **Quiet:** CDN requests set `log_level: :error` on that one TLS connection (`HTTP.get_binary/2` `:tls_log_level`), so OTP's own `[notice] TLS ... CLIENT ALERT` line isn't logged; global logger levels are untouched. Our own line is one `info` per probe (changed 2026-12-05 after the owner read the earlier warning as an error). TLS verification is never relaxed. Re-check after an OTP upgrade: when the CDN works again, the fallback simply stops being used.
- **Headers seen:** CDN `200`, `content-type: image/png`, `cache-control: max-age=64407`, no rate-limit headers. www: `cache-control: public, max-age=86400`, `Age`, no rate-limit headers. Sizes 2.6–7.5 KB (107 icons = 588 KiB on 2026-12-05).
- **Rate limiting:** bucket `:poe_images` (both hosts). With no rate-limit headers, that means one request in flight, and a 429 pauses the bucket (60 s fallback, or `Retry-After`). On top of that, the client waits **250 ms between requests** (`:request_gap_ms`), so at most 4 per second. This is client pacing like poe.ninja's 1 s gap, not a learned limit. A cold cache took 54 s for 107 icons (about 2 per second).
- **When:** after each `:rates` push (a Currency refresh, about every 30 min, or a league change), one download round runs in a task. Rates are never delayed: the push has already gone out, and the round uses its own bucket. A round downloads only what is missing.
- **At most once per icon:** an icon is fetched again only if poe.ninja names a different image URL for that id (new art). **No 4xx storms:** a 4xx other than 429, a non-PNG body or a body over 1 MiB marks that URL as failed **for the session**, and it is never requested again until restart. A 429, a 5xx, a lockout or a network error ends the round. The remaining icons wait for the next rates push.
- **Disk:** `%LOCALAPPDATA%\Quicksilver\icons\<id>.png` (`:filename.basedir(:user_data, "Quicksilver")` + `icons`; `:user_cache` would add `\Cache`). Override with config `:icons_dir` or `QUICKSILVER_ICONS_DIR` (dev smoke runs). In the test env the default is under the system temp dir. Before saving, the body's PNG signature is checked, then the file is written to a temp file and renamed. Ids made only of `a-z0-9-_` keep their name; others are sanitised and get an 8-hex hash (also for Windows device names). `index.json` in the same folder holds each id's name and source URL. A valid PNG found on disk with no index entry is adopted without a download.
- Offline (`QUICKSILVER_OFFLINE=1`, test env): no rates arrive, so no round downloads anything. Already cached icons are still listed.

### Implementation (build page, 2026-12-12)
- **Passive tree** (`Quicksilver.Integrations.PassiveTree`, API `Integrations.tree_nodes/0`):
  - **Source:** GGG's `grindinggear/skilltree-export` repository, `master` branch, `data.json`. Verified 2026-12-12: `200`, `content-type: text/plain; charset=utf-8`, gzip on the wire (~476 KB → 6.7 MB), `cache-control: max-age=300`, ETag, no rate-limit headers. Top-level keys: `tree` (`"Default"`), `classes`, `alternate_ascendancies`, `groups`, `nodes`, `extraImages`, `jewelSlots`, `min_x`…`max_y`, `constants`, `sprites`, `imageZoomLevels`, `points`. `nodes` is an object keyed by the node id as a string (3,462 entries, including a `"root"` entry with no `skill`). Each node has `skill` (the same integer id), `name`, and flags `isKeystone`, `isNotable`, `isMastery`, `isAscendancyStart`, `classStartIndex`, `ascendancyName`, `isJewelSocket`, `isMultipleChoiceOption`, `isBloodline`, ….
  - **Host problem (verified 2026-12-12):** raw.githubusercontent.com (Fastly) serves a Let's Encrypt `YR2` → `Root YR` → `ISRG Root X1` chain. Erlang/OTP 27.2 fails the handshake with `unsupported_certificate` / `key_usage_mismatch`, the same bug as web.poecdn.com's `YE2` chain (icons). **api.github.com** (Sectigo chain, accepted) serves the byte-identical file from `GET /repos/grindinggear/skilltree-export/contents/data.json?ref=master` with `accept: application/vnd.github.raw+json` (verified with `cmp`). It is sent uncompressed (6.7 MB), with `cache-control: public, max-age=60` and `x-ratelimit-limit: 60` per hour for unauthenticated clients. Each download tries raw first, with the TLS log for that one connection quieted. On a TLS alert (nothing reached the server) it asks api.github.com. TLS verification is never relaxed. Downloads happen at most weekly, so the refusal isn't remembered.
  - **Parsed to:** node id (integer) → `%{name, kind, ascendancy}`. `kind` is checked in this order: `classStartIndex` → `:class_start`, `isAscendancyStart` → `:ascendancy_start`, `isKeystone` → `:keystone`, `isMastery` → `:mastery`, `isNotable` with `ascendancyName` → `:ascendancy_notable`, `isNotable` → `:notable`, else `:normal`. On 2026-12-12 that gave 57 keystones, 808 notables, 213 ascendancy notables (bloodlines included), 37 ascendancy starts, 7 class starts, 353 masteries and 1,986 normal nodes. Only this lookup is kept in memory. The file stays on disk for the future tree drawing.
  - **Rate limiting:** bucket `:skilltree` (one request in flight, a 429 pauses it). GitHub's `x-ratelimit-*` headers use a different format from GGG's and are **not parsed** by the limiter. With at most one download per 7 days (plus a retry no sooner than 5 min after a failure), we stay far below 60 per hour.
  - **Lazy:** no request at startup. The first `tree_nodes/0` call reads the disk copy or downloads it. Concurrent callers share one load. A caller waits at most 35 s (`{:error, :timeout}`).
  - **Errors:** `:offline` (network disabled and nothing cached), `:unavailable`, `:bad_response` (not the export's shape; never written to disk), `:timeout`.
- **Build links** (`Quicksilver.Integrations.BuildLinks`, API `Integrations.fetch_build_code/1`):
  - **Accepted:** `https://pobb.in/<id>` → `GET https://pobb.in/<id>/raw`; `https://pastebin.com/<id>` or `/raw/<id>` → `GET https://pastebin.com/raw/<id>`. `<id>` is `[A-Za-z0-9_-]{1,40}`. Only `https`, only those exact hosts (no subdomains, `www.` or other ports), no user info, query or fragment (`Urls.build_link_raw/1`). Anything else is `:unsupported_link` and nothing is sent.
  - **Verified 2026-12-12:** pobb.in (Cloudflare) answers an unknown id's `/raw` with `404`, `content-type: application/json`, `{"code":404,"message":"The requested 'paste' does not exist"}`. pastebin.com (Cloudflare) answers an unknown `/raw/<id>` with `404` HTML and `cache-control: public, max-age=14400`. **A successful `/raw` response was not seen**: we had no public build id to test with. A `200` with a `text/plain` export code is expected (unverified). Neither host sends rate-limit headers. OTP accepts both TLS chains.
  - **Limits:** buckets `:pobbin` and `:pastebin`, one request in flight each, and a 429 pauses the host (`Retry-After`, or 60 s). On top of that, requests to one host are at least **2 s apart** (client pacing, not a learned limit). A request that would wait more than 20 s behind a pause is not sent (`:rate_limited`). Bodies over **512 KiB** are refused, on the wire and after gunzip (`:too_large`).
  - **Response check:** all whitespace is removed (pastes may wrap lines). The rest must be URL-safe or standard base64 characters, otherwise `:bad_response` (an HTML page, an empty paste). Decoding is the builds module's job.
  - **Errors:** `:unsupported_link`, `:not_found` (404/410), `:too_large`, `:bad_response`, `:rate_limited`, `:unavailable`, `:offline`, `:timeout` (60 s).

### Implementation (update checker, 2026-12-13)
- Server: `Quicksilver.Integrations.Updates` (last child of the integrations supervisor). Gateway API: `Updates.check/1`, `Updates.status/0`, PubSub topic `:updates` with `{Quicksilver.Integrations, :update_status, status}` (moduledoc). **No request until the client's first `update.check {enabled: true}`**, then one check every hour; a manual check at most once a minute; `enabled: false` stops all requests.
- **Release:** `GET https://api.github.com/repos/dxu13UW/Quicksilver/releases/latest`, `accept: application/vnd.github+json`, project User-Agent. Verified 2026-12-13: `200`, `cache-control: public, max-age=60, s-maxage=60`, weak ETag, `last-modified`, `x-github-api-version-selected: 2022-11-28`, `x-ratelimit-limit: 60`, `-remaining`, `-used`, `-reset` (Unix s), `-resource: core`. Body keys used: `tag_name` (`v0.4.0`), `html_url` (`https://github.com/dxu13UW/Quicksilver/releases/tag/v0.4.0`), `body` (markdown notes), `assets[]` with `id`, `name`, `size`, `url`, `browser_download_url`, and a **`digest`** field (`sha256:<hex>`, not in the protocol; not used, the `.sha256` asset is authoritative). The release is marked `immutable`. Recorded fixture: `github_release_latest.json` (uploader/author objects removed).
- **Parsing:** one leading `v` stripped, then strictly `MAJOR.MINOR.PATCH` without leading zeros (anything else = no update); `html_url` must start with `https://github.com/dxu13UW/Quicksilver/releases/`; assets found by exact name `Quicksilver-Setup.exe` and `Quicksilver-Setup.exe.sha256`; `body` cut to 4 000 characters. No published release (404) = up to date.
- **Asset downloads:** `GET /repos/dxu13UW/Quicksilver/releases/assets/{id}` (built from the integer id), `accept: application/octet-stream`. Verified 2026-12-13: it answers `302` to `https://release-assets.githubusercontent.com/github-production-release-asset/...` (a signed URL valid about 1 h). `browser_download_url` (github.com) redirects to the same host. The redirect target must be `https` on `release-assets.githubusercontent.com` or `objects.githubusercontent.com` (`Urls.release_asset_hosts/0`); anything else is refused before a byte is sent to it. Mint doesn't follow it: curl fetches that exact URL (below).
- **Host problem (verified 2026-12-13, OTP 27.2 / `ssl` 11.2.6):** `release-assets.githubusercontent.com` fails the handshake with `unsupported_certificate` / `key_usage_mismatch` (the same Let's Encrypt intermediate bug as raw.githubusercontent.com and web.poecdn.com). `objects.githubusercontent.com` and `github-releases.githubusercontent.com` also failed a verified TLS connect (reason not recorded; GitHub doesn't redirect there now). No Mint route to the asset bytes works on this OTP.
- **curl for asset bytes (owner decision 2026-12-13):** Windows' built-in `curl.exe` (curl 8.21.0, Schannel, Windows certificate store; `ssl_verify_result 0` for the asset host) downloads the `.sha256` and the installer; everything else stays in Mint. How (`Quicksilver.Integrations.HTTP.Curl`):
  - Mint makes the first request for each asset (`/releases/assets/{id}`) and **does not follow** the `302`. The `location` must be `https`, port 443, exactly a host in `Urls.release_asset_hosts/0`, no user info, printable ASCII without quotes or backslashes; it is passed on byte-exact (the URL is signed).
  - curl runs from the absolute path `%SystemRoot%\System32\curl.exe` (never `PATH`), with an argument list and no shell: `-q` (no `.curlrc`), `--proto =https --tlsv1.2 --max-redirs 0 -f -sS --max-filesize <cap> --max-time 600 --connect-timeout 30 -A <project User-Agent> -w "\n%{http_code}" -o <file> <url>`. `CURL_CA_BUNDLE`, `SSL_CERT_FILE`, `SSL_CERT_DIR` and `CURL_HOME` are removed from its environment. There is no `-L`, and any status other than `200` (another redirect included) is a failure.
  - Exit codes: 6/7/28/52/55/56 → `offline`, 35/60 → `tls`, 63 → `too_large`, 22 → `bad_release` (403/429 → `rate_limited`). On any failure the partial file is deleted. If `curl.exe` is missing, nothing is run and the update is `available` + `download_error: "tls"` (PROTOCOL fallback).
  - The transfer holds a rate-limiter slot in bucket `:github_assets` (`HTTP.with_slot/2`).
  - **Verified live 2026-12-13** against v0.4.0 (running version set to 0.3.0, scratch folder): `checking` → `available` → `ready` in about 6 s, 41,540,598 bytes, SHA-256 `955b77a3…5248584` matching the `.sha256` asset.
  - Mint streaming (`HTTP.get_stream/4`, `HTTP.Download.Mint`) remains as the test downloader (config `:update_downloader`). It isn't tried first in production: on this OTP it always fails the handshake, which would cost an extra API request and a refused handshake per download for nothing.
- **Download:** to `%LOCALAPPDATA%\Quicksilver\updates\Quicksilver-Setup-<version>.exe.part` (config `:updates_dir` / `QUICKSILVER_UPDATES_DIR`; test env under the system temp dir; `.sha256` to `...exe.sha256.part`, read and deleted), capped at 200 MB (curl `--max-filesize`, checked again after; refused up front if the asset's `size` is larger), then SHA-256-hashed and renamed on a match, deleted on a mismatch or over the cap. A verified file already there is re-hashed and reused. Cleanup deletes only `Quicksilver-Setup-X.Y.Z.exe[.part|.sha256.part]` files older than a ready version or not newer than the running one.
- **Rate limiting:** buckets `:github` (api.github.com) and `:github_assets` (redirect target), one request in flight each. GitHub's `x-ratelimit-*` headers aren't GGG's format, so the limiter doesn't parse them; the updater reads them itself: at `x-ratelimit-remaining: 0` it sends nothing until `x-ratelimit-reset` and schedules the next check after it. A 403/429 is `rate_limited`. Normal use: 1 API request per hour (3 when a new release is downloaded: the release plus one redirect per asset; the two curl transfers go to the asset host).
- **Errors:** check failures are `failed` with `offline` (network, 5xx), `rate_limited`, `tls` (api.github.com itself) or `bad_release` (unusable JSON, missing asset, release page outside the repo, bad `.sha256`, redirect to another host); a download that can't happen is `available` with `tls`, `offline` (also disk errors) or `rate_limited`; `hash_mismatch` and `too_large` are `failed`. Nothing crashes; the next hourly check retries.

### Compliance note (owner decision needed)
GGG's developer docs (verified) say: "We can only support resources defined in our API Reference," and that reverse-engineering endpoints outside that documentation is against the Terms of Use (section 7i). The trade endpoints, the trade data endpoints and the legacy `/leagues` are **not** in that reference. Community tools use them widely, but this is a risk for the project.
**Decided 2026-11-15 (ADR-004):** the risk is accepted. The trade API is used only for items poe.ninja can't price, only on demand, and behind the `trade_api_enabled` kill switch. Recorded in COMPLIANCE.md.

## Endpoints (verified 2026-11-15)

### poe.ninja
- **Gone (verified 404):** `/api/data/currencyoverview`, `/api/data/itemoverview`.
- `GET /poe1/api/data/index-state` (verified)
  - Keys: `economyLeagues`, `oldEconomyLeagues`, `buildLeagues`, `oldBuildLeagues`. **`snapshotVersions` was gone on 2026-11-19** (present on 11-15).
  - Each `economyLeagues` entry is `{name, url, displayName, isPrivate}`. Live: Covens, Hardcore Covens, Standard, Hardcore.
  - `cache-control: public, max-age=300, …`. This differs from the overview endpoints.
- `GET /poe1/api/economy/exchange/current/overview?league={name}&type={type}` (verified)
  - Top-level keys: `core`, `lines`, `items`.
  - `core = {items, rates, primary: "chaos", secondary: "divine"}`. `rates.divine` is divines per chaos (0.006861 live, so 1 div ≈ 145.7 c; 0.004626 = 216.2 c on 2026-11-19). Chaos per divine = `1 / rates.divine`.
  - `lines` **includes a `divine` line** (`primaryValue` 216.2 on 2026-11-19, matching `1 / rates.divine` to 0.1 c) and a `chaos` line (`primaryValue` 1). We take `divine_chaos` from the `divine` line, falling back to `1 / rates.divine`.
  - Every `lines` entry had a matching `items` entry, and every one had a `sparkline` (106 lines, 2026-11-19).
  - Each `lines[]` entry is `{id, primaryValue (chaos), volumePrimaryValue, maxVolumeCurrency, maxVolumeRate, sparkline{totalChange, data}}`.
  - Each `items[]` entry is `{id, name, image, category, detailsId}`. Join it to `lines` on `id`.
  - **Working types (verified, non-empty):** `Currency` (105), `Fragment` (66), `DivinationCard` (367), `Essence` (105), `Fossil` (25), `Oil` (16).
  - **An unknown type returns 200 with empty `lines`** (verified with a bogus type), and so did `Scarab`. Treat empty `lines` as "type not supported", never as "no prices". The scarab type name is unverified.
  - Other likely types (Resonator, Incubator, DeliriumOrb, Omen, Tattoo, …) are unverified.
  - **2026-11-23 (verified, Covens, one request per type):**
    - Non-empty: `Currency` (108; now also holds categories `Catalysts` (13) and `Keepers` (3, Foulborn Exalted/Augmentation/Regal)), `Fragment` (66), `DivinationCard` (408), `Essence` (101), `Fossil` (25), `Resonator` (4), `Oil` (16), `DeliriumOrb` (11), `Omen` (12), `Tattoo` (53), `Artifact` (4), `Runegraft` (31), `AllflameEmber` (11).
    - **Recognised but empty:** `Scarab` and `DjinnCoin` return `core` with the chaos/divine items and `rates.divine`, `max-age=1800`, and empty `lines`/`items`, in Covens and (Scarab) Standard. **No scarab prices on poe.ninja's exchange right now**; `Scarabs` is unknown, and the stash endpoint 404s `Scarab`. We tracked `Scarab` until 2026-11-24, when it was dropped because scarabs were removed in 3.30.
    - **Unknown:** `Incubator`, `Catalyst`, `KalguuranRune`, `Scarabs` return `core.items: []`, `rates: {}`, `cache-control: no-cache`. That is how an unknown type differs from a recognised empty one.
    - Every overview's `core.rates.divine` is the same divine rate, but only `Currency` has a `divine` line.
    - Line keys are the same in every type: `{id, primaryValue, volumePrimaryValue, maxVolumeCurrency, maxVolumeRate, sparkline}`. Item keys are `{id, name, image, category, detailsId}` (`DivinationCard` items have no `image`). **Names are unique across all exchange types.**
- `GET /poe1/api/economy/stash/current/item/overview?league={name}&type={type}` (verified)
  - Shape: `{lines:[…]}`. `UniqueAccessory` had 363 lines on 2026-11-19; `divineValue` was **missing** on 110 of them (only `chaosValue` is always there). Line fields include `id, name, baseType, itemClass, icon, chaosValue, divineValue, exaltedValue, listingCount, count, detailsId, sparkLine, implicitModifiers, explicitModifiers`. Some types add more: `links` (weapons), `variant`, `mutatedModifiers`, `tradeInfo`, `gemLevel` and `corrupted` (gems).
  - **Working types (verified, non-empty):** `UniqueWeapon`, `UniqueArmour`, `UniqueAccessory`, `UniqueFlask`, `UniqueJewel`, `UniqueMap`, `SkillGem` (5,689 lines), `Map`, `BaseType` (12,377 lines, large), `ClusterJewel`.
  - **Not here (verified):** `DivinationCard` returns 404, and `Fragment` returns 200 with empty `lines` (`no-cache`). Both now live on the exchange endpoint. An unknown type returns 404.
  - Other types (UniqueRelic, Beast, Invitation, Memory, …) are unverified.
  - **2026-11-23 (verified, Covens, one request per type).** Line counts and raw/gzip sizes:
    - Uniques: `UniqueWeapon` 649 (0.8 MB / 145 KB), `UniqueArmour` 956 (1.1 MB / 219 KB), `UniqueAccessory` 370, `UniqueFlask` 39, `UniqueJewel` 169, `UniqueMap` 26, `UniqueRelic` 12, `UniqueTincture` 5.
    - Gems, jewels, maps: `SkillGem` 7,360 (4.0 MB / 537 KB), `ClusterJewel` 591, `Map` 35, `BlightedMap` 16, `BlightRavagedMap` 1.
    - `BaseType` 18,650 (8.7 MB / 986 KB).
    - Others: `Invitation` 4, `Beast` 51, `Wombgift` 15. Beast and Wombgift aren't tracked: ADR-004 has no row for them.
    - Empty with `no-cache` (unknown or no data): `Memory`, `Vial`, `Incubator`, `Coffin`. `Scarab` returns 404.
  - **Fields that identify a line (verified 2026-11-23):**
    - Every line has `id, name, icon, itemClass, sparkLine, chaosValue, exaltedValue, count, detailsId, listingCount`. `divineValue` is missing on a few lines. `count` equalled `listingCount` on the lines checked.
    - `itemClass` is a **number** that behaves like PoE's frameType, not the clipboard's item class: 3 for uniques (9 and 10 seen on a few relic/foil lines), 4 for gems, and 0/1/2 by rarity for maps and bases. `itemType` holds the item category (`"Belt"`, `"Claw"`, `"Body Armour"`, `"Cluster Jewel"`).
    - **Uniques:**
      - Several lines can share a name: they differ by `variant` (`"5 Flasks"`, `"Gem Level, Blue Requirements"`) and by `links` (5 or 6 for weapons and armour; absent = 0-4 links, `detailsId` ends `-6l`).
      - **Mutated uniques** have names prefixed `"Foulborn "` plus `mutatedModifiers` (308 of 956 armour lines).
      - Unique maps carry `baseType: "Map (Tier N)"`.
    - **Skill gems:**
      - `gemLevel` is always present. `gemQuality` is absent when 0. `corrupted` is present only when `true`.
      - `variant` is `"L"`, `"L/Q"` or `"L/Qc"` (e.g. `"21/23c"`).
      - `metadata.gemKind` is `transfigured` / `exceptional` / `trarthus` (absent for normal gems).
      - Vaal transfigured gems are named `"Vaal Ice Shot (Ice Shot of Penetration)"` with `baseType: "Vaal Ice Shot"`.
      - `tradeFilter` (a ready-made trade query) is on 2,073 lines.
      - There is **no `mapTier`** field anywhere.
    - **Maps:**
      - Normal maps are generic `"Map (Tier N)"` lines with `variant: "Gen-24"` (atlas generation). Conqueror and guardian maps are separate names. Vaal Temple maps have `variant: "Atlas"` and no tier.
      - `BlightedMap` lines are `"Blighted Map (Tier N)"`. The tier is parsed from `"(Tier N)"` in `name` or `baseType`.
    - **Cluster jewels:**
      - `name` is the enchant text (`"Minions deal 10% increased Damage"`). `baseType` is the size (`"Large Cluster Jewel"`). `variant` is `"N passives"`.
      - `levelRequired` is the **item level** bucket (50/68/75/84).
    - **Bases:**
      - `name` is the base, and there is no `baseType`.
      - `levelRequired` is the **item level** bucket: 82, 83, 84, 85 or 86 (86+).
      - `variant` holds the **influences** (`"Shaper"`, `"Shaper/Hunter"`, …, up to all six), and is absent when there are none. Each base × ilvl × influence combination is its own line.
- **Headers (verified):** successful overviews send `cache-control: public, max-age=1800, stale-while-revalidate=300, stale-if-error=86400` and a weak `etag`.
  - poe.ninja is behind Cloudflare and sends an **`Age`** header (e.g. 253, 789, 1331 s on 2026-11-19), so the remaining freshness is `max-age - Age`, not `max-age`.
  - Exception: `Essence` (exchange) sent `cache-control: no-cache` on two requests, even though the data looked complete.
  - 404s are also sent `no-cache`.
  - Conditional requests (`If-None-Match`) are unverified.
- **Price confidence (B4, 2026-11-23; provisional, PC-9):** a matched stash line's `listingCount` gives the `price.result` confidence: **fewer than 5 → low, 5–19 → medium, 20 or more → high**. Exchange rows have no listing count, so their traded volume in units (`volumePrimaryValue / primaryValue`) uses the same thresholds (medium when neither is known). A match that isn't exact (gem level not listed, several variants left) is always low. Low confidence offers "check live listings" when the trade API is enabled. Trade API estimates: 8 or more converted listings (of at most 10 fetched) → high, 4–7 → medium, fewer → low. A **floor** price (`match: "floor"`, from the core or relaxed search after a strict search with fewer than 2 listings; 2026-11-24/25) is always **low**, whatever its listing count. Code: `Quicksilver.Pricing.Ninja` / `Quicksilver.Pricing.Estimate`.

### Official trade API (`https://www.pathofexile.com`)
- `POST /api/trade/search/{league}` (verified, no auth)
  - Example body: `{"query":{"status":{"option":"online"},"name":"Tabula Rasa","type":"Simple Robe"},"sort":{"price":"asc"}}`.
  - Response: `{id, complexity, result:[listing ids], total}`. `complexity` was not in earlier notes; it was `4` live (`6` on 2026-11-23 for a rare Two-Stone Ring search).
  - **2026-11-23 (verified):** `result` held 100 ids while `total` was 10000. Treat `result` as capped at 100, and probably `total` at 10,000 (unverified). The search `id` was a **136-character** URL-safe string; don't assume a short id.
  - Anonymous responses set a `POESESSID` cookie (verified 2026-11-23). We don't store or send cookies.
  - Policy: `trade-search-request-limit`. Tiers were unchanged on 2026-11-23 (`5:10:60,15:60:300,30:300:1800,600:21600:3600`).
- `GET /api/trade/fetch/{ids}?query={searchId}` (verified with 10 ids)
  - Response: `{result:[{id, listing, item}]}`.
  - `listing` has `price {type, amount, currency}` (e.g. `~b/o`, 3, `chaos`), `account`, `stash`, `whisper`, `indexed`, `method`, `in_demand`.
  - `item` has `name, typeLine, baseType, ilvl, rarity, sockets, league, extended, …`.
  - Policy: `trade-fetch-request-limit`, separate from search.
  - The 10-id maximum per fetch is unverified; we didn't test 11. The client never sends more than 10.
  - **2026-11-23 (verified):**
    - `listing.account` is `{name, online{league, status}, lastCharacterName, language, realm}`.
    - `whisper` contains the seller's character name.
    - `item` keys: `baseType, explicitMods, extended, frameType, frameTypeId, h, icon, id, identified, ilvl, implicitMods, league, name, note, rarity ("Rare"), requirements, typeLine, verified, w`.
    - **`corrupted` is absent (not `false`) on uncorrupted items.**
    - `price.type` was `~price` or `~b/o`.
- `whisper` is ready-made chat text. Sending it is a game action: at most one per keypress (COMPLIANCE.md).

### Official trade static data (`https://www.pathofexile.com/api/trade/data/…`)
- All three answered with `cache-control: public, max-age=300` and a `last-modified` header (verified). On 2026-11-23 they also carried a Cloudflare `Age` header (147–271 s) and `expires`. `If-Modified-Since` support is unverified.
- Sizes on 2026-11-23, uncompressed: `stats` 2.1 MB, `items` 355 KB, `static` 167 KB.
- `GET /stats` (verified)
  - `result` is a list of groups `{id, label, entries}`: Pseudo, Explicit, Implicit, Imbued, Fractured, Enchant, Scourge, Crafted, Mercenary, Veiled, Delve, Ultimatum, Sanctum, Crucible.
  - 18,636 entries live (vs 18,635 in earlier notes; the count drifts). 18,671 on 2026-11-23.
  - Some entries carry `option: {options: [{id, text}]}`, e.g. `pseudo.pseudo_searing_implicit_tier` (verified 2026-11-23).
  - Example entry: `{"id":"pseudo.pseudo_total_cold_resistance","text":"+#% total to Cold Resistance","type":"pseudo"}`.
- `GET /items` (verified)
  - `result` has 23 groups `{id, label, entries}` (accessory, armour, card, currency, gem, map, weapon, …), 6,237 entries in total.
  - Each entry is `{type}` for a base, or `{type, text, name, flags:{unique:true}}` for a unique. Some entries also have `disc` (verified 2026-11-23; 6,255 entries).
- `GET /static` (verified)
  - `result` has 21 groups (Currency, Fragments, Essences, Cards, Oils, Catalysts, Delve, …).
  - Each entry is `{id, text, image}`, e.g. `{"id":"alt","text":"Orb of Alteration"}`. These ids are the currency codes used in searches.
  - Some entries also have `subtext`, `description` or `pseudo` (verified 2026-11-23).
  - Groups on 2026-11-23: Currency, Fragments, EnshroudingCrystals, Keepers, Runegrafts, Ancestor, Sanctum, Heist, Expedition, DeliriumOrbs, Catalysts, Oils, Delve, Essences, Beasts, Cards, MapKey, MapsSpecial, MapsUnique, Legacy, Misc.

### League list
- `GET https://www.pathofexile.com/api/trade/data/leagues` (verified, **preferred**)
  - Response: `result:[{id, realm, text}]` with realm `pc` / `xbox` / `sony`.
  - PC has 8 leagues: Covens, Hardcore Covens, Ruthless Covens, HC Ruthless Covens, Standard, Hardcore, Ruthless, Hardcore Ruthless. No SSF leagues, since SSF can't trade.
  - `cache-control: public, max-age=120`. On 2026-11-19 it also came with `Age: 1534`, i.e. Cloudflare served a copy older than its `max-age` (with `expires` and `last-modified` headers). The list was still correct, and our TTL is fixed at 1 h, so this doesn't matter for us.
- `GET https://api.pathofexile.com/leagues?type=main` (verified, fallback)
  - Response: a bare list of 16 entries `{id, realm, name, url, category, description, rules, registerAt, startAt, endAt, delveEvent}`. It includes SSF leagues.
  - Policy: `ladder-view`.
- `GET https://api.pathofexile.com/league` (the documented endpoint) returned **401** without a token (verified). It needs the `service:leagues` scope.
- The current challenge league is **Covens** (verified).

## Caching policy
Every cache has an explicit TTL (NFR-API-3). "Header" means the response's `Cache-Control: max-age`. We never refetch before the TTL expires. A longer TTL than the header's is allowed.

| Cache | Key | TTL | Notes |
|---|---|---|---|
| poe.ninja exchange overview | league + type | Header `max-age` minus `Age` (1800 s seen, minus CDN age). **Fallback 30 min** if the header is missing, `no-cache` or 0. Never below 60 s. | On fetch error, serve stale data for up to `stale-if-error` (86,400 s seen; fallback 24 h) and mark it stale in the UI. Retries back off 60 s, doubling, max 30 min. In memory. |
| poe.ninja stash item overview | league + type | Same as the exchange overview. | Same as the exchange overview. `BaseType` is **on demand**: fetched on first use, kept fresh while used, not refreshed after 2 h without use and dropped once expired. |
| poe.ninja index-state | none | 1 h (header said 300 s) | Consulted before fetching a league's overviews; leagues it doesn't list (e.g. Ruthless) are never requested. In memory. |
| Trade league list | none | 1 h (header said 120 s); refresh at startup | Leagues change only at launch or end. On fetch error the last list is served for the rest of the run; retries back off 60 s, doubling, max 1 h. In memory (not on disk yet, so an offline start has no list and falls back to `Standard` or the saved league). |
| Legacy league list | none | 1 h | Fallback only. |
| Trade static data (stats, items, static) | endpoint (the data isn't per league) | The larger of the header's `max-age` minus `Age` (300 s seen) and **24 h**. | Fetched **lazily, the first time pricing needs it**, never at startup (ADR-004: no prefetching). Only one request per endpoint is in flight; concurrent callers share it. When the copy has expired, the old one is served at once while a single refresh runs. After a failed fetch the stale copy is served, and there is no new attempt for 60 s. In memory only for now: the "last good copy on disk" from the earlier plan isn't built, so each run fetches once. |
| Trade search result | league + search body (as a term) | 5 min | Fetched listings are cached alongside it. In memory. |
| Trade fetch (listings) | listing id | 5 min | Same lifetime as the search that produced it. Only the normalised listing is cached; seller data never is. In memory. |
| Currency icons | icon id (+ image URL) | **No expiry: kept until poe.ninja names a different image URL for the id** (the URL contains a content hash). Re-checked after every Currency rates push, so after each league change too. Failed URLs: for the session. CDN TLS refusal: 7 days, or until the `ssl` version changes (in `index.json`). | On disk, `%LOCALAPPDATA%\Quicksilver\icons`, kept across restarts. GGG artwork: never committed or bundled. The servers' own `max-age` (64,407 s CDN, 86,400 s www) is ignored. Icons don't change within a league, and this way we make far fewer requests. |
| Passive tree data | none (one file) | **7 days** from the file's modification time. The header's `max-age` (300 s raw, 60 s api) is ignored: the tree changes only with game patches. | On disk, `%LOCALAPPDATA%\Quicksilver\tree\data.json` (config `:tree_dir` / `QUICKSILVER_TREE_DIR`; test env under the system temp dir), written atomically and only after it parsed. In memory: only the node lookup. Once expired, the old copy is served at once while one refresh runs in the background. If the refresh fails, the old copy is kept. After a failed download there is no new attempt for 5 min. |
| Build link codes | raw URL (`pobb.in/<id>/raw`, `pastebin.com/raw/<id>`) | **24 h** | In memory, at most 50 entries (oldest dropped). Only successes are cached. Concurrent requests for one link share one fetch. |
| Quicksilver latest release | none | **1 h** (the check interval; header said `max-age=60`). Manual checks at most once a minute. | In memory: the last status only. TLS refusal of the asset host: 24 h per release and `ssl` version. |
| Update installer | version | Until a newer version is ready or the running version catches up (then deleted). Re-hashed before reuse. | On disk, `%LOCALAPPDATA%\Quicksilver\updates\Quicksilver-Setup-<version>.exe`. |
| poewiki Cargo | query | 7 days (provisional; source not checked) | Optional. |
| Client.txt | n/a | Not cached; tailed live | Local file. |

## Behaviour changes log
- **2026-12-13 (update checker, project User-Agent):**
  - New hosts: api.github.com for our own releases, and `release-assets.githubusercontent.com`, where GitHub now redirects release-asset downloads (both the API asset endpoint and `browser_download_url`; older docs name `objects.githubusercontent.com`).
  - release-assets.githubusercontent.com's TLS chain is rejected by OTP 27.2 (`key_usage_mismatch`). Asset bytes are therefore downloaded with Windows' `curl.exe` (owner decision), which accepts it; PROTOCOL's `available` + `download_error: "tls"` fallback remains for a missing curl or a refused handshake.
  - GitHub's release JSON now includes a per-asset `digest` (`sha256:<hex>`) and an `immutable` flag.
- **2026-12-12 (build page sources, project User-Agent):**
  - New hosts: raw.githubusercontent.com, api.github.com, pobb.in and pastebin.com (see "Implementation (build page)").
  - raw.githubusercontent.com now serves a Let's Encrypt `YR2`/`Root YR` chain that OTP 27.2 rejects (`key_usage_mismatch`). The tree is downloaded from api.github.com instead (same file, verified byte-identical).
  - The skilltree-export file's `tree` field is `"Default"`, not a version number. The data's tree version can't be read from the file itself.
- **2026-12-05 (currency icons, project User-Agent):**
  - poe.ninja exchange `image` paths resolve on `https://web.poecdn.com` and, byte-identical, on `https://www.pathofexile.com`.
  - `web.poecdn.com` now serves a Let's Encrypt `YE2`/`Root YE` chain that OTP 27.2 rejects (`key_usage_mismatch`), so icons come from `www.pathofexile.com`. **PROTOCOL `icons.update` says they come from `web.poecdn.com`**: true for the URLs poe.ninja names, but the bytes now come from the www host (handoff to the docs/backend lane in LOG.md).
  - Neither host sends rate-limit headers for images.
- **2026-11-15:** poe.ninja moved its PoE 1 API from `/api/data/*` (now 404) to `/poe1/api/data/index-state`, `/poe1/api/economy/exchange/current/overview` and `/poe1/api/economy/stash/current/item/overview`. Divination cards and fragments moved from the item overview to the exchange endpoint.
- **2026-11-23 (poe.ninja, one request per type, project User-Agent):**
  - Exchange `Scarab` is recognised but empty in Covens and Standard, so scarabs have no poe.ninja price right now. The 2026-11-15 note had guessed the type name was wrong.
  - New working exchange types: `Resonator`, `DeliriumOrb`, `Omen`, `Tattoo`, `Artifact`, `Runegraft`, `AllflameEmber`.
  - `Currency` now includes catalysts and the `Keepers` Foulborn currency.
  - New working stash types: `UniqueRelic`, `UniqueTincture`, `BlightedMap`, `BlightRavagedMap`, `Invitation`, `Beast`, `Wombgift`.
  - `SkillGem` grew from 5,689 to 7,360 lines, and `BaseType` from 12,377 to 18,650 lines. `BaseType` lines have no `baseType` field; `levelRequired` is the ilvl bucket and `variant` the influences.
  - Recorded fixtures: one per tracked type, `ninja_{exchange,stash}_<type>_covens` (trimmed to 1-4 real lines).
- **2026-11-23 (I3, one search + one fetch + the three static endpoints, project User-Agent):**
  - The trade search `id` is now a 136-character string; earlier ids were short.
  - Search `result` is capped at 100 ids; `total` was 10000.
  - Fetched items omit `corrupted` when it is false, and have a new `frameTypeId` field.
  - The trade static endpoints now send `Age`.
  - Items entries have `disc`; static entries can have `subtext`, `description` or `pseudo`.
  - Anonymous trade responses set a `POESESSID` cookie.
  - Rate-limit tiers were unchanged.
  - Recorded fixtures: `trade_search_covens`, `trade_fetch_covens` (seller names replaced), and `trade_data_{stats,items,static}` (trimmed).
- **2026-11-19:** poe.ninja `index-state` no longer has a `snapshotVersions` key. Live responses from poe.ninja and the trade league list carry a Cloudflare `Age` header (the trade league list once with `Age` > `max-age`). Neither host sends rate-limit headers on the endpoints used by I1/I2. The exchange overview has a `divine` line. Recorded fixtures: `backend/test/fixtures/integrations/`.
