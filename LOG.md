# Project log

Newest entries at the bottom. Every agent session ends with an entry. This log is how the next session (human or agent) picks up.

## Entry template
```
### YYYY-MM-DD: <short title>
- Who: me / <agent name>
- Goal:
- Done:
- Decisions: (link ADR if any)
- Problems / surprises:
- Handoffs: (to which agent, what)
- Next step:
```

---

### 2026-11-15: Week 1 scaffold
- Who: me + Claude (chat)
- Goal: set up structure and planning before any code, per the instructor's Week 1 guidance.
- Done: repo layout, README, CLAUDE.md, PLAN, ARCHITECTURE, PROTOCOL v0, DATA_SOURCES, COMPLIANCE, ADR-001/002/003, five subagent definitions.
- Decisions:
  - Solo project.
  - MVP priority: dashboard > price check > stash trade overlay > session summary.
  - Qt 6 frontend (ADR-001); local WebSocket (ADR-002).
  - Stash trade overlay will use Client.txt whispers, so no OAuth is needed for the MVP.
- Problems / surprises: starting late in the week.
- Handoffs: none yet.
- Next step: answer OPEN_QUESTIONS blockers, collect item text samples, install toolchains.

### 2026-11-15: Resolve Week 2 blockers (moved to Claude Code)
- Who: me + Claude Code
- Goal: pick up from the desktop chat session and clear the questions that block Week 2.
- Done:
  - Removed 22 Windows `Zone.Identifier` files.
  - Resolved OPEN_QUESTIONS #2–5 and recorded them in ADR-001, ADR-002, ARCHITECTURE and DATA_SOURCES.
- Decisions:
  - Client.txt: support both Steam and standalone, auto-detect the path, override in settings.
  - Backend: a single Mix app with Bandit + WebSock, no Phoenix and no umbrella; chosen for the least overhead (ADR-002).
  - UI: Qt Widgets (ADR-001).
  - Repo: public on GitHub.
  - Published the repo at https://github.com/dxu13UW/Quicksilver (HTTPS remote; SSH key belongs to a different account).
  - Plan: F7 is now a full Windows setup wizard (pages listed in docs/PLAN.md); publishing v0.1 is its own item. Noted in ADR-003.
  - Name: **Quicksilver** (OPEN_QUESTIONS #1). Code names: `:quicksilver` / `Quicksilver` / `Quicksilver.exe`.
- Problems / surprises:
  - Root `PLAN.md` was an exact duplicate of `docs/PLAN.md`. Deleted it and pointed the qa/scribe agents at `docs/PLAN.md`.
  - The folder wasn't a git repo. Ran `git init` (branch `main`), added `.gitignore`, made the first commit.
- Handoffs: none.
- Next step:
  - Collect 20+ item text samples into `shared/samples/`.
  - Install Qt 6 + MSVC on Windows (WSL already has Elixir 1.18.3 / OTP 27).

### 2026-11-15: Requirements doc draft
- Who: me + Claude Code
- Goal: define testable "done" criteria. Decided against a full SRS because the existing docs already cover most of it.
- Done:
  - Drafted `docs/REQUIREMENTS.md` v0.1: functional requirements (CON, DASH, PC, TR, SES, INS) with priorities, PLAN IDs and acceptance checks, plus non-functional requirements (performance, reliability, API, compliance/security, UX, maintainability).
  - Linked it from the README. The qa agent now checks requirement IDs, and test cases must name the requirement they verify.
  - Verified the APIs live. poe.ninja's old `/api/data/*` endpoints return 404; the new ones are `/poe1/api/...`. Trade search limits come from `x-rate-limit-ip` headers.
- Decisions: lightweight REQUIREMENTS.md instead of an IEEE-style SRS.
- Problems / surprises: DATA_SOURCES.md still lists the old poe.ninja endpoints.
- Handoffs: integrations, to record the verified endpoints and rate-limit headers in DATA_SOURCES.md. **Done 2026-11-15** (see "DATA_SOURCES endpoint verification" below).
- Next step:
  - Review the *(target)* numbers in REQUIREMENTS.md.
  - Collect item samples.
  - Install Qt and MSVC.

### 2026-11-15: DATA_SOURCES endpoint verification
- Who: integrations agent
- Goal: record the live-verified endpoints, rate-limit headers and cache TTLs in `docs/DATA_SOURCES.md` (handoff from "Requirements doc draft").
- Done:
  - Re-checked every endpoint with about 30 light requests (generic User-Agent, one trade search, one fetch, no 429s).
  - Rewrote the source table. Added "Rules for every client" (User-Agent, how to read rate-limit headers, 429/`Retry-After`), per-source "Endpoints (verified 2026-11-15)", a caching table with an explicit TTL for every cache, and a behaviour-changes log.
- Decisions:
  - poe.ninja TTL = `Cache-Control` max-age, with a 30 min fallback when the header is missing or `no-cache`.
  - Trade league list is the primary source; legacy `/leagues` is the fallback.
  - All URLs live in one module.
- Problems / surprises:
  - poe.ninja: divination cards and fragments moved from the item overview to the exchange endpoint.
  - poe.ninja: an unknown exchange type returns 200 with empty data, and so did `Scarab`.
  - poe.ninja: `Essence` is sent with `no-cache`.
  - Trade fetch has its own rate-limit policy (`trade-fetch-request-limit`).
  - The documented `GET /league` needs OAuth (401).
  - GGG docs say only endpoints in their API reference are supported, and that reverse-engineering others breaks the ToU (section 7i). The trade endpoints are not in the reference.
- Handoffs:
  - Owner: decide whether the trade-API ToU risk is acceptable. If so, record it in COMPLIANCE.md (not my lane).
  - Owner: choose the User-Agent contact value.
- Next step: Week 2. Build the URL module and clients, and record fixtures from these endpoints for tests.

### 2026-11-15: Pricing source split (ADR-004)
- Who: me + Claude Code
- Goal: decide how to handle the trade-API ToU risk the integrations agent flagged.
- Done:
  - Checked GGG's developer docs directly. Confirmed the "only our API Reference is supported / ToU 7i" wording. Also found the official overlay and macro rules, the exact third-party notice, the invalid-request (4xx) threshold, and that GGG isn't accepting new app registrations.
  - Wrote ADR-004 and rewrote COMPLIANCE.md with quotes from GGG's docs and the accepted risk.
  - Updated REQUIREMENTS (PC-3, PC-4 now Must, new PC-8 kill switch, PC-9, NFR-API-4), OPEN_QUESTIONS #7, PLAN B4, CLAUDE.md, and the DATA_SOURCES compliance note.
  - Added notices to the README.
- Decisions: use both sources. poe.ninja first; the trade API only for rares and unmatched items, only on demand, behind the `trade_api_enabled` kill switch with an "Open on trade site" fallback (ADR-004).
- Problems / surprises: the integrations handoffs are both done. Trade-API risk: accepted. User-Agent contact: the repo URL, `https://github.com/dxu13UW/Quicksilver`.
- Handoffs: none.
- Next step:
  - Collect item samples.
  - Install Qt and MSVC.

### 2026-11-19: B1 + B2 backend walking skeleton
- Who: backend agent
- Goal: first application code. Mix app with a supervision tree, `/ws` gateway with the v1 handshake and envelope, the `health` push, settings file (PLAN B1, B2).
- Done:
  - Mix project in `backend/` (`:quicksilver`, Bandit + WebSockAdapter + Jason; `mint_web_socket` test-only). No HTTP client and no external-API code.
  - Supervision tree (`Quicksilver.Application` moduledoc explains each restart strategy): `Quicksilver.Supervisor` one_for_one → `Settings` (permanent) → `Health` (permanent) → `Gateway.Endpoint` (Bandit on 127.0.0.1, permanent; connections are temporary, one process each) → `StdinWatcher` (transient; off in tests and IEx).
  - Launch per PROTOCOL: `QUICKSILVER_PORT` (default 47474, 0 = OS picks), `QUICKSILVER_TOKEN` (unset = check off + warning), exactly one `QUICKSILVER_READY {"port":N,"protocol_version":1}` line with the real port, exit on stdin EOF. Logs go to stderr so stdout stays clean.
  - Gateway: envelope (`ts` UTC ms + Z, unknown fields ignored), hello within 5 s, token check (constant time), `protocol_mismatch` with `expected`, `unauthorized` before hello / on timeout, `bad_json`, `bad_request`, `unknown_type` (stays open), `internal` for handler crashes (stays open). Routing seam: `Gateway.Routes` (type → `Gateway.Handler` module).
  - `leagues.list`, `league.set`, `rates.*` answer `unknown_type` for now: TODO(Phase C) in `Gateway.Routes` and `Gateway.Socket`.
  - Health: `Quicksilver.Health.report(source, attrs)`; `poe_ninja` and `trade_leagues` registered `idle`; `health` pushed after `welcome`, then every 5 s.
  - Settings: `settings.json` in `:filename.basedir(:user_config, "Quicksilver")`, atomic writes (temp file + fsync + rename), corrupt file moved to `.corrupt`, dir overridable.
  - Tests: 67 (66 by default + 1 opt-in e2e that boots `mix run`, reads READY, handshakes, closes stdin, checks exit). All pass with the network off (run in a loopback-only namespace).
- Decisions (readings of PROTOCOL where the text is silent; see questions below):
  - Any frame before `hello` that isn't a `hello` envelope, including invalid JSON and binary frames, gets `unauthorized` + close (not `bad_json`).
  - A `hello` with a missing or mistyped `protocol_version`/`client_version` gets `bad_request` + close. Check order: `protocol_mismatch` → `bad_request` → `unauthorized`, so an old/new client always gets the "reinstall" message.
  - Handshake failures close with WebSocket status 1008.
  - A second `hello` after the handshake gets `bad_request`; the connection stays open.
  - An envelope `id` that isn't a string or null gets `bad_json` (with id `null`).
  - The client's `ts` isn't validated.
  - No WebSocket idle timeout (the client may stay silent; health pushes keep flowing).
  - A crashed listener restarts on the same port it first bound, so the single READY line stays true.
  - Dev-only env var `QUICKSILVER_EXIT_ON_STDIN_EOF=0` turns off the stdin guard (the client never sets it).
- Problems / surprises:
  - Bandit's default WebSocket idle timeout is 60 s; it's set to `:infinity` on purpose.
  - `WebSockAdapter.UpgradeError` has no `plug_status`, so it's rescued to return 400 instead of 500.
  - On Windows, verify in B6: (1) stdin EOF detection under `erl -noshell` in a release, (2) `File.rename` replacing an existing `settings.json`.
- Handoffs:
  - **integrations (I1/I2):**
    - Report status with `Quicksilver.Health.report(:poe_ninja | :trade_leagues, status: :ok | :degraded | :down | :idle, cached_at: DateTime, detail: "...", rate_limit: %{policy:, queued:, restricted_until:})`. Full contract: the `Quicksilver.Health` moduledoc. It's a cast, so it never blocks; invalid args raise in the caller.
    - Put your supervisor in `Quicksilver.Application` children between `Health` and the `Endpoint` (marked with a comment).
    - Suggested home: `lib/quicksilver/integrations/` / `Quicksilver.Integrations.*`, so lane ownership is path-clear.
    - Add your own HTTP client dependency. `mint` is only present as a test dependency.
  - **frontend (F1):**
    - Read or redirect the backend's **stderr** as well as stdout: logs go to stderr, and a full pipe would block the backend.
    - The READY line matches `^QUICKSILVER_READY \{"port":(\d+),"protocol_version":1\}$`.
    - Handshake failures arrive as an `error` message followed by close code 1008.
  - **owner (PROTOCOL questions; I didn't edit PROTOCOL.md):**
    1. Confirm the readings above: pre-hello garbage → `unauthorized`; bad hello payload → `bad_request` + close; check order; second hello → `bad_request`; non-string id → `bad_json`; close code 1008.
    2. Which `hello` fields are required? Implemented: `protocol_version` (integer) and `client_version` (string) always; `token` only when the backend has one.
    3. Security proposal: reject WebSocket upgrades that carry an `Origin` header, so a web page in the user's browser can't connect to `ws://127.0.0.1:47474` (matters in dev, where there's no token). Check first that QWebSocket sends no Origin by default. This would be a PROTOCOL change, so it's not implemented.
    4. Consider documenting `QUICKSILVER_EXIT_ON_STDIN_EOF` as dev-only in "Launch and lifetime", or say it's out of scope.
- Next step: integrations I1/I2, then the backend Phase C Dashboard handler (`leagues.list`, `league.set`, `rates.*`), with rates pushes via a subscriber registry.

### 2026-11-19: Moving development from WSL to native Windows (handoff)
- Who: me + Claude Code (WSL session; the last one in WSL)
- Goal: review B1/B2, then prepare the repo to move from WSL (Debian) to native Windows before the codebase grows.
- Done:
  - Reviewed and committed B1/B2 (`3fea626`). `mix test` re-run by the main session: 67 tests, 0 failures, 1 excluded (e2e). Format is clean, there are no HTTP clients, and the listener is loopback-only.
  - Settled the backend agent's PROTOCOL questions in PROTOCOL.md: required hello fields, check order, close code 1008, frames before hello → `unauthorized`, second hello → `bad_request`, id/ts rules, stdout/stderr, and the dev-only `QUICKSILVER_EXIT_ON_STDIN_EOF`. **Added an Origin check** (upgrades that carry `Origin` get 403).
  - Added `.gitattributes` (LF everywhere; CRLF for .bat/.cmd/.ps1). Rewrote the ADR-001 dev environment for native Windows, and added a dev-environment line to CLAUDE.md.
- Decisions: develop natively on Windows (ADR-001, Obsidian D21). The repo is at `C:\dev\Quicksilver`.
- Problems / surprises: Windows already had Git 2.46, Erlang/OTP 27 and Elixir 1.18.0. Still missing on 2026-11-19: VS 2022 Build Tools and Qt 6.8 (with Qt WebSockets).
- Handoffs:
  - **Backend (Phase C):** implement the Origin check (403), then the dashboard routes (TODOs in `gateway/routes.ex` and `gateway/socket.ex`).
  - **Frontend (F1):**
    - Create `QWebSocket` with an empty origin, and check it sends no `Origin` header.
    - Drain the backend's stdout **and** stderr.
    - Put the backend in a Job Object with kill-on-close.
  - **B6 checks, now testable early on Windows:**
    - Does stdin EOF stop the backend (`mix run` from Git Bash and PowerShell, and later a release)?
    - Does `File.rename` replace an existing `settings.json`?
- Next step, **first thing in the Windows session**:
  1. Clone, and set the repo identity (`git config user.name dxu13UW`, `user.email 252822825+dxu13UW@users.noreply.github.com`).
  2. `cd backend && mix deps.get && mix test`, plus `mix test --include e2e`. All must pass on Windows. Fix anything Windows-specific first.
  3. Smoke-test by hand: run `mix run --no-halt` in one terminal, and check that the READY line appears and Ctrl+C / closing stdin stops it.
  4. Continue Week 2 with integrations I1/I2 (poe.ninja + trade league clients, rate limiter, cache, Health reporting). Then backend Phase C, Q1, and F1/F2 once Qt is installed.
  5. Keep appending every design decision to the Obsidian note (the owner's local decision-log note), as the next D-number.

### 2026-11-19: I1 + I2 poe.ninja client, league list, rate limiter
- Who: integrations agent
- Goal: PLAN I1 (poe.ninja client with cache and refresh schedule: currency plus one item category) and I2 (league list from the official API; league selection stored in backend config).
- Done:
  - `Quicksilver.Integrations.*` in `backend/lib/quicksilver/integrations/`. Subtree `Integrations.Supervisor` (rest_for_one: PubSub Registry → TaskSupervisor → RateLimiter → Leagues → PoeNinja), added to `Quicksilver.Application` between Health and the Endpoint.
  - `HTTP.get_json/2`: the only external HTTP path. It sends the project User-Agent, gzip and JSON accept headers, and goes through the limiter. Adapters: `MintAdapter` (TLS verify_peer + `cacerts_get`), `Disabled` (refuses; default in the test env and with `QUICKSILVER_OFFLINE=1`).
  - `RateLimiter`: limits only from `x-rate-limit-*` headers. Per-policy hit history, resynced from `-State`. Requests queue (FIFO), never dropped. One in flight until a policy is seen, and always for hosts that send no headers. Pauses on an active restriction or a 429 (`max(Retry-After, restriction)`). Reports `rate_limit` to Health for mapped buckets.
  - `Leagues`: trade league list (PC, source order), cached 1 h, fetched at startup. Current league = saved setting → first PC league → `Standard`. `set_current` validates, saves `"league"` via `Quicksilver.Settings`, broadcasts. Health `trade_leagues`.
  - `PoeNinja`: index-state (1 h) + `Currency` (exchange) + `UniqueAccessory` (stash) for the current league. TTL = `max-age − Age` (fallback 30 min, floor 60 s). Stale-if-error from the header (fallback 24 h). Back-off retries. Pushes rates on refresh and on league change. Health `poe_ninja`.
  - `mint` moved from test-only to a runtime dependency (already in `mix.lock`; nothing new downloaded).
  - Recorded fixtures in `backend/test/fixtures/integrations/` (trade leagues, index-state, Currency, UniqueAccessory trimmed to 15 lines), replayed by `test/support/integrations/fixture_http.ex`.
  - Tests: 46 new (HTTP/CacheControl, parsers, rate limiter with an injected clock, Leagues, PoeNinja, app subtree). Whole suite: 118 tests, 0 failures (117 + 1 e2e). `mix test` is offline by construction.
  - DATA_SOURCES.md: implementation notes, TTL table filled in, new endpoint facts, behaviour-change log entry.
- Decisions:
  - Freshness is `max-age − Age`, because poe.ninja is behind Cloudflare. Refetching at plain `max-age` would only get the same CDN copy later.
  - Rate check reads "would exceed `max`", not "would reach": the last slot of a tier is usable, with a 500 ms margin on window expiry. DATA_SOURCES wording updated to match.
  - `divine_chaos` comes from the exchange `divine` line (so the Divine row is exactly 1.0 div), falling back to `1 / core.rates.divine`.
  - poe.ninja is only asked about leagues its index-state lists (Ruthless leagues are never requested; Health shows `down` with "poe.ninja has no data for <league>").
  - A saved league that has ended is replaced by the default for the run, but the saved value isn't overwritten. Only an explicit `set_current` writes it.
  - `set_current` to the same league still broadcasts `league_changed`, so a fresh `rates.update` follows (PROTOCOL).
  - Test-env defaults (no network, no auto refresh) are decided in `Integrations.Config` at compile time, because `config/` belongs to the backend lane.
  - Caches are in memory only for now: an offline start has no league list (falls back to the saved league or `Standard`).
- Problems / surprises:
  - Live (2026-11-19): 1 div = 216.2 c (145.7 c on 11-15). index-state lost `snapshotVersions`. The exchange overview does include a `divine` line. `divineValue` is missing on about 30% of UniqueAccessory lines. Neither host sends rate-limit headers on these endpoints. The trade league list once came back with `Age: 1534` against `max-age=120` (stale CDN copy). Offered `br`, poe.ninja answers in brotli, so we offer only gzip.
  - TLS to both hosts verifies fine from Erlang/OTP 27.2.
  - Live calls made: 4 with curl (recording) + 8 from the Erlang client (two smoke runs), all with the project User-Agent.
  - Out-of-lane edits: the agreed one line in `application.ex`; `test/quicksilver/application_test.exs` (child count 3 → 4, plus asserting the integrations supervisor), which the added child makes unavoidable; and the `mix.exs` deps entry (sanctioned). New support files under `test/support/integrations/`.
- Handoffs:
  - **backend (Phase C, Dashboard routes)**: public API in `Quicksilver.Integrations` (moduledoc has the details and the error-code table):
    - `list_leagues(timeout \ 15_000) :: {:ok, [%{id, text}]} | {:error, :unavailable}`. Waits for the first fetch if one is running.
    - `current_league() :: String.t() | nil`. Use it for `welcome.league` and `leagues.result.current`.
    - `set_league(id) :: :ok | {:error, :unknown_league | :unavailable | {:settings, reason}}`.
    - `rates(opts \ []) :: {:ok, rates} | {:error, :no_league | :league_not_covered | :unavailable}`. `rates` has exactly the `rates.update` fields; only `fetched_at` is a `DateTime` (use `Quicksilver.Time.iso8601_ms/1`). It waits for the first fetch if nothing is cached yet.
    - `item_prices(type, opts \ [])`, for Week 3.
    - `subscribe(:rates | :league)` / `unsubscribe/1`: Registry-based and idempotent, and they end with the process. Messages: `{Quicksilver.Integrations, :rates, rates}` and `{Quicksilver.Integrations, :league_changed, id}`. Suggested flow: each socket process subscribes to `:rates` on `rates.subscribe` and turns each message into a `rates.update` push (id null). After `league.set`, no extra push is needed: a rates message follows from cache or after the fetch.
    - In the test env the app's integrations processes run but never fetch (`HTTP.Disabled`, no auto refresh). Calling `list_leagues/0` or `rates/0` there would set the app's Health entries to `down`, so gateway tests should stub at the gateway level or start private instances (see `test/support/integrations/integrations_case.ex`).
    - Please add `{~c"QUICKSILVER_OFFLINE", ~c"1"}` to the env in `test/e2e/launch_e2e_test.exs`: the dev boot otherwise makes a few live requests (league list + poe.ninja) during the e2e test. It passes either way.
    - Optional: move the test-env defaults into `config/test.exs` as `config :quicksilver, Quicksilver.Integrations, http_adapter: Quicksilver.Integrations.HTTP.Disabled, auto_refresh: false` (the compile-time defaults would then be redundant but harmless).
  - **owner**: append the decisions above to the Obsidian decision log.
- Next step: backend Phase C wires the Dashboard routes to this API. Integrations next: I3 (trade search/fetch, Week 3), and keeping the last good league list on disk for offline starts.

### 2026-11-19: First native Windows session: B1/B2 verified, Origin check, I1/I2 review
- Who: me + Claude Code (main session; backend and integrations agents)
- Goal: run the Windows checks from the WSL handoff, then continue Week 2.
- Done:
  - `mix test` and `mix test --include e2e` pass on Windows: 118 tests, 0 failures, after Origin and I1/I2.
  - B6 checks for the dev build: stdin EOF stops the backend (`mix run` from Git Bash), and `File.rename` replaces an existing `settings.json`. Re-check with a release later.
  - Fixed `test/e2e/launch_e2e_test.exs` for Windows: it starts `erl.exe` directly instead of `mix.bat`, and sets `QUICKSILVER_OFFLINE=1` (handoff from integrations).
  - Backend agent: Origin check. Any `Origin` header on `/ws` → 403 `Forbidden`, checked before upgrade validation; `test/quicksilver/gateway/origin_test.exs` (5 tests); `WSClient.connect/3` takes optional headers. PROTOCOL.md updated to the implemented behaviour.
  - Reviewed the I1/I2 entry above: the full suite passes, there's no HTTP outside `Integrations.HTTP`, and the User-Agent is set. The integrations agent's edit to `application_test.exs` (now 4 children) is accepted.
- Decisions: launch the backend without cmd.exe in between, or with `cmd /d` (Obsidian D23).
- Problems / surprises:
  - Erlang/OTP 27.2 rejects the `builds.hex.pm` TLS chain (Let's Encrypt "YR": key_usage_mismatch), so Mix couldn't install rebar3. Installed rebar3 3.24.0 by hand from its GitHub release (`mix local.rebar rebar3 <file>`). poe.ninja and pathofexile.com verify fine. A later OTP upgrade should fix it.
  - This machine's cmd.exe AutoRun (`%USERPROFILE%\alias.cmd`) prints a banner and changes into `Code_dir\tools` on every cmd start.
  - Under an Erlang port on Windows, output from programs that cmd.exe starts never reaches the pipe, though cmd's built-in `echo` does.
  - The Erlang VM sets `ERL_CONSOLE_MODE=windowed` in its environment (it wasn't the cause here, but children inherit it).
- Handoffs:
  - **Frontend (F1):** start the backend with QProcess on `erl.exe`/the release executable, or through `cmd /d /c`; never a plain `.bat` launch (AutoRun). Confirm that QWebSocket sends no `Origin` header, or the backend returns 403.
  - **Backend (Phase C):** wire `leagues.list`, `league.set` and `rates.*` to `Quicksilver.Integrations` (see the I1/I2 entry).
- Next step: the owner installs VS 2022 Build Tools (C++ workload) and Qt 6.8 (MSVC 2022 64-bit + Qt WebSockets). Then a toolchain smoke build, F1, backend Phase C, F2, and Q1.

### 2026-11-19: F1 Qt client: command center, backend launch, connection status
- Who: frontend agent
- Goal: PLAN F1. `Quicksilver.exe` starts the backend, connects per PROTOCOL v1, and shows the connection status (CON-1, CON-2, CON-4).
- Done:
  - CMake project in `frontend/`:
    - `quicksilver_core` static lib (no widgets), the `Quicksilver` WIN32 exe, and Qt Test exes under `tests/`.
    - `frontend/build.bat` does configure + build + ctest in one command (`clean`, `notest` args). A post-build `windeployqt` makes the exe run by double-click. How to run: `frontend/CLAUDE.md`.
  - Classes (`src/core` unless noted):
    - `protocol_codec`: pure functions for the READY line, envelope encode/decode, token, hello.
    - `ProtocolClient`: one QWebSocket with an empty origin, so no `Origin` header. Sends hello, matches replies to `c-<n>` ids (order doesn't matter), and emits push/health/error-push signals. A handshake `error` followed by a 1008 close becomes `handshakeFailed`.
    - `BackendProcess`:
      - Uses a token from the OS crypto RNG, `QUICKSILVER_PORT=0`, and strips `QUICKSILVER_EXIT_ON_STDIN_EOF`.
      - Waits up to 20 s for READY; other stdout lines go to the log.
      - Drains stderr into `%LOCALAPPDATA%\Quicksilver\logs\backend.log` and a 500-line ring.
      - To stop: closes stdin, waits 3 s, then ends the job.
    - `BackendConnection`: owns both and the retry policy; it's the UI's status source.
    - `BackendLocator`: picks the backend command.
    - `app_log`: writes `client.log`.
    - `src/platform/`: `ProcessJob` and `ChildStdin` (Windows), with stubs for other OSes.
    - `src/ui/CommandCenterWindow`: status card (dot, headline, detail, Restart button), a raw health tree, and the backend log tail. Help → About carries the GGG notice.
  - Dev launch: `erl.exe -noshell -elixir_root <Elixir>\lib -pa <Elixir>\lib\elixir\ebin -s elixir start_cli -extra <Elixir>\bin\mix run --no-halt`, cwd `backend/`, erl and elixir found on PATH. Overrides: `QUICKSILVER_BACKEND_DIR`, `QUICKSILVER_ERL`, `QUICKSILVER_ELIXIR_ROOT`. Release hook: `QUICKSILVER_BACKEND_EXE`/`_ARGS`/`_DIR`; `.bat`/`.cmd` are refused. `QUICKSILVER_READY_TIMEOUT_S` overrides the 20 s wait.
  - Tests: 5 ctest executables, 81 Qt Test cases, all passing from a clean `build/`:
    - codec 42
    - client against a fake server 16, including a raw-TCP check that the upgrade request has no `Origin`
    - locator 11
    - process job 7
    - e2e against the real backend 5: connect + health + `unknown_type`; a killed backend is restarted and reconnected in 1.9 s (0.14 s after its READY); wrong token → `unauthorized`; protocol 2 → `protocol_mismatch` + `expected: 1` + close 1008; an `Origin` header → 403; stdin shutdown in about 1.06 s.
  - Manual run of `Quicksilver.exe`: connected 1.0 s after launch (from `client.log`).
    - Closing the window: the backend logged "stdin closed; shutting down" and exited with code 0; no `erl.exe` was left.
    - `taskkill /F` on Quicksilver.exe: the Job Object ended `erl.exe` immediately.
- Decisions:
  - Retry policy. REQUIREMENTS CON-4 gives the target, not the mechanism, so this is my choice:
    - Socket lost while the backend still runs: reconnect after 0.5/1/2/4/5 s; after 5 failures, restart the backend.
    - Backend exited on its own: restart after 1/2/4/8/15 s; give up after 5 restarts that never reach connected.
    - No automatic retry for a READY timeout, a start failure, `protocol_mismatch`, `unauthorized` or `bad_request`. These show Failed with a Restart button.
    - A welcome resets the counters.
  - A READY line with another `protocol_version` is reported at once as the "Reinstall Quicksilver" mismatch, not after a 20 s timeout. The parser accepts any version; only 1 is used.
  - Job Object without a race: the child is created with `CREATE_SUSPENDED` (QProcess CreateProcess modifier), assigned to the job, then resumed with a Toolhelp thread snapshot. This uses only public Qt API.
  - `welcome.league` null shows as "not chosen yet".
- Problems / surprises:
  - **erl.exe never reads QProcess's stdin on Windows.** QProcess gives the child a named pipe; `erl -noshell` gets neither the data nor EOF from it, while `sort.exe` reads it fine. Erlang ports, and cmd, use anonymous pipes, which is why the backend e2e test passed. At first, quitting took 3 s and the backend exited with code 1 because the job killed it. Fix: `platform::ChildStdin` gives the child an anonymous `CreatePipe` read end through the same CreateProcess modifier; our write end is never inheritable. Graceful exit now takes about 1 s with exit code 0. A test asserts the shutdown goes through stdin. **B6 should keep this in mind:** any launcher must give the release an anonymous pipe for stdin.
  - `QStandardPaths::findExecutable(name, {})` searches this process's PATH when the list is empty, so `BackendLocator` guards against that.
  - Qt Test's console output can vanish under Git Bash; use `-o file,txt`.
  - Another agent changed `backend/` and PROTOCOL.md (Phase C) during this session. F1 already matches the new rules: replies are matched by id, and `serverError` now passes the full payload so F2 can read the rates error push's `topic`/`league`.
- Handoffs:
  - **backend (B6):** stdin EOF needs an anonymous pipe on Windows (see above). If the release entry point is only `bin\quicksilver.bat`, the client can't launch it (cmd is never allowed in between); provide an .exe entry point (e.g. `erl.exe` from the release's `erts-*/bin` with the boot args), and the client sets `QUICKSILVER_BACKEND_EXE`/`_ARGS`.
  - **qa (Q1):** the frontend tests cite CON-1/2/3/4, NFR-SEC-2 and NFR-MNT-2. `ctest -LE integration` skips the real-backend test.
  - **owner:** add to the Obsidian decision log: the retry policy, `ChildStdin` (anonymous-pipe stdin), and CREATE_SUSPENDED + job assignment.
- Next step: F2 (rates table, league selector, health panel), using `BackendConnection::client()->request(...)` and `pushReceived`, now that backend Phase C is landing.

### 2026-11-19: Qt toolchain, backend Phase C, two PROTOCOL decisions
- Who: me + Claude Code (main session; backend agent for Phase C)
- Goal: install and verify the Qt toolchain, build the dashboard routes, and review F1 (its own entry is above).
- Done:
  - Installed Qt 6.8.3 (MSVC 2022 64-bit + Qt WebSockets, 2.3 GB custom install) and VS 2022 Build Tools (MSVC 19.44, plus the CMake and Ninja that ship with it). A smoke build and run against the real backend confirmed a default `QWebSocket` sends **no Origin header**.
  - Fixed this machine's cmd AutoRun, which broke `vcvars64.bat`: VsDevCmd's `for /f` subshells ran `alias.cmd`, which printed a banner and changed directory. `%USERPROFILE%\alias.cmd` now returns at once for non-interactive cmd (`/c`); the original is in `alias.cmd.bak`. Gotcha: substring substitution on `CMDCMDLINE` changes the real command line in place, so copy it first.
  - Backend Phase C (backend agent): `leagues.list`, `league.set`, `rates.subscribe` and `rates.unsubscribe` in `Gateway.Handlers.Dashboard`, through a `Gateway.DataSource` interface (production calls `Quicksilver.Integrations`).
    - Slow upstream calls run in `Quicksilver.Gateway.TaskSupervisor` tasks, so the socket never blocks.
    - Pushes that arrive while a reply is pending are held back, so the reply always comes first.
    - The application now has 5 top-level processes.
  - Reviewed F1 (frontend agent). A clean `build.bat` passes all 5 ctest programs (81 cases, including the real-backend e2e). There is no external HTTP; the only `OpenProcess` call is on our own backend child, to add it to the Job Object.
  - Backend: 155 tests, 0 failures (including e2e). PLAN: B1, B2, I1, I2, F1 and the toolchains are ☑; F2 is ◐.
- Decisions (PROTOCOL.md updated first; Obsidian D26):
  - `welcome.league` is the **active** league (= `leagues.result.current`), not the saved setting. A data source that doesn't answer can't hold up the handshake: after 500 ms, `null` is sent.
  - **Rates error push:** when a subscribed client's league changes and there are no rates for it, the server pushes error `upstream_unavailable` with id `null` and `{"topic": "rates", "league": ...}`. It isn't repeated for the same league, and it's dropped if the league changes again before the check finishes.
  - Clarified: `league.set` with no league list available → `upstream_unavailable`. Replies may arrive out of order (match by id). Error `message` text is display-only.
- Problems / surprises:
  - Running vcvars from Git Bash with inline quoting fails; use a `.bat` file via `cmd /d /c` (`frontend/build.bat`).
  - From the F1 entry: on Windows, `erl.exe` never sees EOF on QProcess's stdin pipe. F1 gives it an anonymous pipe instead (`child_stdin_win.cpp`).
- Handoffs:
  - **Frontend (F2):**
    - Build the dashboard on `connection->client()`: a rates table from `rates.update`, and a league selector (`leagues.list` / `league.set`).
    - Handle the rates error push (`serverError` with `topic == "rates"`).
    - The health panel replaces F1's raw table.
  - **Backend (B6):** the release needs an `.exe` entry point (no `.bat` through cmd), and its stdin must be an anonymous pipe (see the F1 entry).
  - **QA (Q1):** a protocol test plan covering the whole v1 surface. Tests already cite CON-1–4, DASH-1/2, NFR-REL-3, NFR-SEC-2 and NFR-MNT-2.
- Next step: F2 (frontend), Q1 (qa), then the Week 2 portfolio update.

### 2026-11-21: F2 dashboard: league selector, rates table, health panel
- Who: frontend agent
- Goal: PLAN F2. The command center dashboard: currency rates table, league selector and backend health panel on PROTOCOL v1 (DASH-1, DASH-2, DASH-3; CON-3, CON-4, NFR-REL-3, NFR-UX-3).
- Done:
  - Core, no widgets (`src/core/`; `quicksilver_core` now also links QtGui, for colours in item models):
    - `Dashboard` wires the three below to one `ProtocolClient`.
    - `LeagueController`: `leagues.list` on every welcome; `select()` → `league.set`; pending/success/error with revert.
    - `RatesFeed`: `rates.subscribe` on every welcome (so it re-subscribes after each reconnect); `rates.update` reply/push; the subscribe error and the rates error push → cleared table + message; last rows kept while disconnected.
    - `RatesModel` + `RatesSortProxy`, `HealthModel`, `dashboard_format` (all number/age wording).
  - UI (`src/ui/`, new static lib `quicksilver_ui` so widget tests can link it):
    - `CommandCenterWindow`: compact connection strip on top, then tabs "Dashboard" and "Backend log".
    - Dashboard tab: `LeagueSelector` row, then a vertical splitter with `RatesPanel` above `HealthPanel`.
    - `RatesPanel`: heading "Currency rates · <league>"; meta line "poe.ninja · updated N min ago · 1 divine = N chaos"; STALE and OFFLINE chips; name filter; a table or a message page (waiting / loading / no rates / empty).
    - `HealthPanel`: one row per source in the given order, a status pill (idle/ok/degraded/down; grey "unknown" while disconnected), last success, cache age, detail, rate limit.
  - Tests: 9 ctest programs, 156 Qt Test cases, all passing from a clean build dir (`build.bat clean`). New:
    - `tst_dashboard_format` 27
    - `tst_rates_model` 12: parse, in-place update, numeric sort, nulls last, ties, sort kept across refreshes
    - `tst_dashboard_client` 23: Dashboard against the fake server (leagues.result, league.set ok/error/revert, out-of-order replies, rates.update, stale, subscribe error, rates error push, reconnect re-subscribes, health)
    - `tst_dashboard_widgets` 12: offscreen widgets. A programmatic fill sends nothing; a user keypress sends exactly one `league.set`; an error reverts the combo; refresh keeps sort and scroll.
    - e2e +1: the real backend with `QUICKSILVER_OFFLINE=1` gives `leagues.list` → `upstream_unavailable`, the rates Error state, health, and `league.set` → `upstream_unavailable` + revert (nothing saved).
  - Live run, online, of the new `Quicksilver.exe`:
    - Real data: 8 PC leagues; Covens 108 rates (1 div = 213 c); one user keystroke → one `league.set "Standard"` → 100 Standard rows (1 div = 802 c).
    - Relaunch: Standard was restored (DASH-2). Switching to "Ruthless" shows "No rates for Ruthless / poe.ninja has no prices for this league."
    - Health: poe.ninja and the league list went idle → ok. Closing the window: the backend exited with code 0.
    - Screenshots: `frontend/build/f2-live/` (not committed).
  - Dev aids:
    - `QUICKSILVER_LOG_DIR` (log folder), `QUICKSILVER_SNAPSHOT_DIR` (window PNGs after dashboard changes).
    - `build.bat` honours `QS_BUILD_DIR`.
    - Test exes now build into `build/tests/`.
- Decisions:
  - Only the combo's user-only `activated()` sends `league.set`; fills run under `QSignalBlocker`.
  - One league change in flight at a time. The combo stays enabled while it's pending (disabling it threw keyboard focus elsewhere); choices made meanwhile snap back.
  - A `leagues.result` requested before a successful change doesn't overwrite `current` (out-of-order replies).
  - After `league.changed` for another league, the table clears to "Loading rates for X…" instead of showing the old league's rows under the new name.
  - Same-league `rates.update`s update rows in place, keyed by `id` (no model reset), so the user's sort and scroll stay. Null `change_7d`/`volume_chaos` sort last in both directions; ties keep the backend order.
  - Disconnected: the last rates stay, marked OFFLINE (NFR-REL-3); health rows stay but turn grey "unknown".
  - The connection strip no longer repeats `welcome.league` (it went stale after a switch); the selector owns the league.
- Problems / surprises:
  - Test exes sat next to `Quicksilver.exe` and loaded windeployqt's `Qt6Cored.dll`. Qt then looked for plugins in `build/platforms` (qwindows only), so the offscreen widget test hit `qFatal` and hung on the Debug abort dialog. Fixed with a separate output directory.
  - The owner had `build\Quicksilver.exe` open (started from Explorer at 13:11), which locks `build/`. I didn't close it: iteration and the final `build.bat clean` ran with `QS_BUILD_DIR` set to a scratch folder.
  - `%APPDATA%\Quicksilver\settings.json` didn't exist before this session. My runs saved Standard and then Ruthless (13:45:40), but at 13:45:47 something else wrote `"league": "Covens"`: the owner's running instance or another agent's test. I left the file as it is.
  - The UIA "SetFocus" on the Qt combo didn't move keyboard focus. The live switches used Tab plus combo keyboard search. The script sent keys only after checking that our window was in front and the combo had focus.
- Handoffs:
  - **backend / protocol questions:**
    1. On a cold start, `rates.subscribe` answered `upstream_unavailable` within about 25 ms (no league yet), and the rates arrived as a push about 0.8 s later. PROTOCOL says subscribe waits for the first fetch. The UI briefly shows "No rates available". Could subscribe wait for the league, like `leagues.list` does?
    2. Offline: `welcome.league` is null and `leagues.list` fails, so the client never learns the active league. The backend then picks `Standard` and pushes a rates error for it. The amended PROTOCOL says the client learns the league from `leagues.list`, which can't happen here. Should there be a `league.changed` push (id null) when the backend picks or changes the league itself?
    3. With `QUICKSILVER_OFFLINE=1`, health still reports `poe_ninja` and `trade_leagues` as `idle` after failed requests. If a real network loss behaves the same, DASH-3 ("unplug → degraded/down") won't show. Worth a check.
    4. The selected league is shared by every instance through settings.json (see above). That's fine for one user, but it's worth knowing for tests that call `league.set` against a dev backend.
  - **qa:** the new tests cite DASH-1/2/3, CON-3/4, NFR-REL-3, NFR-UX-3 and NFR-MNT-2. Widget tests need `QT_QPA_PLATFORM=offscreen` (ctest sets it).
  - **owner:**
    - Add to the Obsidian log: user-only `activated()`, one change in flight, in-place id-keyed rate updates, last data kept OFFLINE.
    - Rebuild in `build/` (`build.bat clean`) once your running Quicksilver.exe is closed.
- Next step: Q1 review of F2, then the Week 2 portfolio update. Mark F2 ☑ in PLAN after the owner's check.
- Addendum (same day, after the owner's decision on the `league.changed` push):
  - `LeagueController` now handles the `league.changed` **push** (id null). It sets `current()` without sending anything and emits `backendChanged`; the selector shows "Backend switched to X" and the rates feed goes to "loading" for X, as after a user switch.
  - While a user `league.set` is pending, the pending choice stays shown and the reply decides. `current()` still follows the push, so a failed change reverts to the backend's real league, and the rates feed expects that league.
  - A push also invalidates the `current` of a `leagues.result` that is still in flight.
  - `WelcomeInfo::healthIntervalS` is now a `double` (PROTOCOL: a number, which may be fractional).
  - Tests: +4 fake-server cases (a push selects without sending; a push before an old list reply; a push during a pending set, both on success and on error) and +2 widget cases (the combo and the note update without `league.set`; the pending choice stays shown). The welcome test now checks a fractional `health_interval_s`. All 9 ctest programs pass: 162 cases (built with `QS_BUILD_DIR`, because the owner's window still locks `build/`).

### 2026-11-21: Q1 test plan + QA review, gap tests, league.changed push, cold-start rates
- Who: me + Claude Code (main session; qa, backend, integrations and frontend agents)
- Goal: finish the Week 2 build items: F2 (entry above), Q1, and the follow-ups from QA and F2's live run.
- Done:
  - **Q1 (qa agent):** created `docs/TEST_PLAN.md` with 150 cases, each citing requirement IDs: 120 covered, 11 partial, 6 gaps, 4 pending F2, and 9 N/A or review only. It also has a 19-step manual checklist and the run commands.
    - QA review, against the committed `fc06e93` plus the backend:
      - Protocol: **PASS**
      - Compliance: **PASS**
      - External calls: **PASS**
      - Tests: **PASS**
      - Requirements: **PASS**
      - Docs: **PASS** (3 low fixes, all done below)
    - No blockers.
  - **PROTOCOL.md clarified from QA's findings:**
    - the 500 ms `welcome.league` null fallback;
    - a malformed `hello` envelope → `unauthorized` (`bad_request` only for bad payload fields);
    - `health_interval_s` is a number;
    - a pending subscribe reply is still sent after an unsubscribe;
    - the subscribe-error reply vs the rates error push;
    - `league.set` to the same league still pushes rates.
  - **Gap tests:**
    - Backend: two-fault handshake order (TP-HS-013/014), a binary frame before hello (TP-ENV-011), a malformed hello, an empty `Origin` (TP-HS-017), and a plain `GET /ws` with Origin (TP-HS-018). Also fixed the stale close-code comment in `socket.ex`.
    - Integrations: null `change_7d`/`volume_chaos` (TP-RATES-013) and poe.ninja back-off (TP-API-012). Requirement IDs added to the 4 integrations test files.
  - **Cold-start rates (integrations agent):** `Integrations.rates/1` now waits, bounded by `:timeout`, for the first league instead of returning `:no_league` at once. This fixes F2's brief "No rates available" at startup.
  - **`league.changed` push (backend + frontend agents):**
    - Every connection now gets `league.changed` (id null) when the backend changes the league itself. The client that sent `league.set` gets only its reply.
    - The push always comes before that league's rates. A duplicate rates error on cold start was found and suppressed.
    - F2 shows "Backend switched to X" without sending anything back.
  - **Verified by the main session:** backend `mix test --include e2e` 3×: 174 tests, 0 failures, format clean. Frontend clean build (`QS_BUILD_DIR`): 9/9 ctest programs, 162 cases, against the new backend. F2 code: no HTTP and no input injection. PLAN: F2 ☑, Q1 ☑.
- Decisions (PROTOCOL.md updated first; Obsidian D28):
  - The backend pushes `league.changed` when it picks or changes the league on its own.
  - A cold-start `rates.subscribe` waits for the first league.
- Problems / surprises:
  - The owner's real `%APPDATA%\Quicksilver\settings.json` is shared by every dev run that switches leagues; it's at `"Covens"` now. Automated tests never write there (`_build/test/settings`).
  - Agents running `mix test` at the same time can collide on ExUnit `tmp_dir` paths. Seen once; not reproducible when only one suite runs.
  - The owner's open `Quicksilver.exe` locks `frontend/build/`. `build.bat` now takes `QS_BUILD_DIR`.
  - F2's live run drove our own window with Windows UI Automation. That's fine under COMPLIANCE, which is about the game; never point such scripts at the game client.
- Known minor issues (not fixed):
  - The `poe_ninja` Health can stay `degraded` for up to the retry interval (≤ 30 min) after cached data passes `stale-if-error`, before it turns `down`. A timer at `stale_until` would fix it.
  - With `QUICKSILVER_OFFLINE=1`, health stays `idle`. Check DASH-3 (network loss → degraded/down) manually with a real network loss.
  - Remaining TEST_PLAN gaps: `BackendConnection` unit tests (the retry policy, the "Reinstall" text, the READY timeout), launch-env stripping and stdout draining, and a lint against direct HTTP calls (TP-CMP-001/002).
- Handoffs:
  - **Owner:** collect 20+ item texts into `shared/samples/` before Week 3 (B3 needs them).
  - **QA:** update TEST_PLAN statuses for the new tests and the F2 cases.
  - **Frontend:** the BackendConnection unit tests above.
- Next step: the Week 2 portfolio update (scribe), commit, then Week 3 (B3 parser, B4 pricing, I3 trade client, F5).

### 2026-11-21: Manual UI test pass + app icon
- Who: me + Claude (main session)
- Goal: test every UI-testable Week 2 feature by hand before the commit; add the app icon.
- Done:
  - Clean rebuild of `frontend/build` with F2. The owner ran the manual checklist and every item passed: startup and status, health panel, league switch and persistence, Ruthless "no rates" state, sort and filter, Restart backend, backend killed and recovered, no `erl.exe` left after a normal close or a force-kill.
  - App icon: the owner's winged-Mercury stone medallion, `frontend/resources/icons/quicksilver.svg`. `make_icons.ps1` renders it to PNGs (16–256 px) with headless Edge and packs `quicksilver.ico`. The exe icon comes from `resources/quicksilver.rc`; the window and taskbar icon from the `.qrc` PNGs via `QApplication::setWindowIcon`. Rebuilt; 9/9 ctest.
- Decisions: icons are rasterised by a browser, not Qt SVG, because the SVG uses filters (`feTurbulence`, `feDisplacementMap`, `feDropShadow`) that Qt SVG ignores. The generated PNGs and `.ico` are committed, so the build needs no browser.
- Problems / surprises: none.
- Handoffs: none.
- Next step: commit and push, then Week 3.

### 2026-11-23: Week 3 day 1: price check end to end, chat shortcuts
- Who: me + Claude (main session) with the backend, integrations, frontend and qa agents
- Goal: build the Week 3 price check (F3, F4, B3, B4, I3, F5), plus F9 (chat shortcuts), added today at my request.
- Done:
  - **Decisions first:** price-check hotkey **Ctrl+D** (OPEN_QUESTIONS #6). PROTOCOL "Price check" finalised before B4/F5 coded against it: `price.request` → zero or more `price.pending` → exactly one `price.result`, a `status` per outcome, `price.cancel`/`price.cancelled`, client-side history. `protocol_version` stays 1.
  - **B3 parser** (`Quicksilver.Items.Parser`/`Item`, `summary/1`): never raises (about 6,000 seeded fuzz inputs), 16 KiB cap, Ctrl+Alt+C advanced text, gems/maps/clusters/notes/influences/Foulborn/transfigured. The real samples in `shared/samples/` (8 so far) all parse and have expectations in `test/fixtures/items/samples_expected.exs`. They exposed 4 real bugs that are now fixed: untagged implicits in advanced text, master-crafted mods, reminder lines read as mods, the gem `Transfigured` line.
  - **I3 trade API client** (`Integrations.Trade`):
    - search + fetch with header-driven limits per policy, with queuing that shows queue position and wait time; a 429 lockout stops requests; nothing is retried;
    - cancelling a queued request; the `trade_api_enabled` kill switch; trade-site URLs; lazily cached `stats`/`items`/`static` data;
    - seller names stripped; a `trade_api` health source.
    Verified live with one search, one fetch and three static requests; the findings are in DATA_SOURCES.
  - **poe.ninja coverage:** 29 overview types for ADR-004 (14 exchange, 14 stash, `BaseType` on first use), each checked live once. About 28 requests (≈2.3 MB) per 30 min. New line fields include `mutated_modifiers`/`mutated_optional`, so Foulborn variants are told apart.
  - **B4 pricing + gateway** (`Quicksilver.Pricing.*`, `Handlers.Price`):
    - ADR-004 routing (class first, then rarity) and exact poe.ninja matching rules per kind;
    - for rares, magic items and poe.ninja misses: trade API search + fetch (≤10), giving a low/median/high range;
    - `trade_link` fallback; confidence thresholds (in DATA_SOURCES);
    - each check runs in its own task; `price.pending` at most once per second; race-safe cancel; checks are dropped on disconnect.
  - **F3 overlay:** a panel-sized, never-focused, topmost tool window (`WS_EX_NOACTIVATE`), placed beside the cursor and clamped to the screen. Esc, a click outside, the game leaving the front, or a new check closes it.
  - **F4 capture:** Ctrl+D registered only while PoE (`POEWindowClass` + `PathOfExile*.exe`) is the foreground window, with `MOD_NOREPEAT`; exactly one Ctrl+C per press; one clipboard read on the sequence-number change (500 ms timeout); key set in `%APPDATA%\Quicksilver\client.ini`.
  - **F5:** `ProtocolClient` supports interim replies; `PriceCheck` flow (cancel on new check/dismiss, "check live listings" on click, no retries); the result panel with every status; a "Price checks" history tab.
  - **F9 chat shortcuts:**
    - a "Shortcuts" tab, default F5 → `/hideout`, saved in client.ini;
    - one SendInput batch per press: release held modifiers, Enter, the text as Unicode key events, Enter;
    - active only while PoE is in front; one line, ≤200 characters, no duplicate or clashing keys.
  - **Verified by the main session:**
    - backend `mix test`: 323 tests, 0 failures;
    - frontend build + `ctest -LE native`: 14/14;
    - live smoke test on a dev backend: all 8 samples priced in 0–19 ms (e.g. the Foulborn Soul Eater Headhunter at 34,197 c, the correct variant), plain text → `not_an_item`, and one live trade search for the rare belt → `no_matches`.
- Decisions (Obsidian D30–D32): Ctrl+D; the price-check protocol; F9 added to Week 3 (REQUIREMENTS §2.7 CMD-1…4, COMPLIANCE "Our rules"). PC-6's acceptance check was clarified: each press cancels the previous check, so only the latest stays queued.
- Problems / surprises:
  - Two agents shared one Mix project at once, so each got its own `MIX_BUILD_ROOT` in the scratchpad.
  - A dev backend on a fixed port twice hit `eaddrinuse` for no clear reason; port 0 worked. (The second loopback listener seen in the erl process is Erlang's own, not ours.)
  - Scarabs have no poe.ninja lines right now, so they fall back to the trade API.
  - The rare belt's trade search found nothing: the query (every explicit at ≥80% of its roll) is probably too strict. QA is reviewing it.
- Handoffs:
  - **Owner:** in-game checks for Ctrl+D and F9 (checklist in the session summary); more samples, especially magic items, a Vaal transfigured gem, a map, an unidentified item and an influenced base.
  - **Frontend:** run `ctest -L native` with PoE closed (it was skipped today because PoE was in the foreground).
- Next step: Q2 findings, TEST_PLAN rows for Week 3, the owner's in-game test, then commit.

### 2026-11-23 (evening): Q2 review and fixes
- Who: me + Claude (main session) with the qa, backend and frontend agents
- Done:
  - **Q2 QA review:** no blockers, compliance PASS (two send call sites, each one `SendInput` batch with a foreground re-check; clipboard read once; no timers or retries; trade requests only from `price.request`; a ten-press burst can't cause a 429 from our own traffic).
  - **Q2 fixes:**
    - **M1:** rare queries now use pseudo totals (life, resistances, attributes, implicits included), drop filler mods, and use a `count` group with min n−1 when there are more than 3 filters. Still one search. A live recheck of `rare_belt` gave 75 listings, 1/3/5 c, confidence high.
    - **M2:** transfigured gems are searched by base + discriminator, and Foulborn uniques by their plain name. Both verified against the full live `/items` list.
    - **m3–m7:** static data is fetched only after the gates; outlier trim; `trade_link` when no listing converts; negative numbers; every sample needs an expectation.
    - **m1, m2:** documented in the app and in `frontend/CLAUDE.md`.
    - **m6:** the client doesn't send text over 16 KiB.
    - **m9:** PC-7's acceptance check reworded.
    - **Hammer test** (TP-API-017).
  - TEST_PLAN: §2.12 Price check, §2.13 Chat shortcuts, updated §3 rows, and the Week 3 manual checks (M-PC-*, M-CMD-*, M-NAT).
  - **Verified:** backend 332 tests, 0 failures; frontend rebuilt in `frontend/build`, `ctest -LE native` 14/14.
- Problems / surprises:
  - A usage limit stopped the backend agent mid-fix; it was resumed and finished.
  - The agent may have sent up to 2 extra `/data` requests (a script that printed nothing). They were rate-limited and harmless.
  - No "mutated" trade filter was added: its id would need a `/data/filters` request first.
- Handoffs:
  - **Owner:** the in-game checks M-PC-1…9, M-CMD-1…3; M-NAT with PoE closed; samples with sockets/links, influence, corrupted gear and a magic item.
- Next step: the owner's in-game test, then commit.

### 2026-11-24: Frontend shows `match: "floor"` prices as floors
- Who: frontend agent
- Goal: support the new optional `price.result` field `match` (PROTOCOL, added 2026-11-24) in the client.
- Done:
  - `price_result`: `Match { Close, Floor }`, parsed leniently (only `"floor"` is a floor; close / null / missing / unknown / non-string → Close). `isFloor`, `rangeValuesText`, `floorNoteText`, `weakerListingText`; `estimateText(Result)` prefixes "≥ " for a floor.
  - Overlay panel for a floor: price "≥ 40 c", no separate range line, note "No close matches listed. Weaker similar items sell for 15 – 250 c, so this is likely worth more.", meta "trade site listings · Low confidence · 12 weaker listings · …", button "Open strict search on trade site" (only on click, as before).
  - Price checks tab: estimate "≥ 40 c  (15 – 250 c)", Result "Floor price, low confidence", the note as the estimate's tooltip.
  - Tests: `tst_price_result` (parse close/floor/null/missing/unknown/non-string, floor wording incl. divine and no range, floor on a non-priced status ignored, history row), `tst_overlay` (`panel_priced_floor`, plus a floor snapshot), `tst_price_check` (`floorResult_reachesViewAndHistory`). `frontend/CLAUDE.md` updated.
  - Verified: build OK; `ctest -LE native` 15/15.
- Problems / surprises: `frontend/build/Quicksilver.exe` was locked (the owner had Quicksilver open), so this build used `QS_BUILD_DIR` in the session scratchpad; `frontend/build` is not updated yet.
- Handoffs: none (no backend or docs changes).
- Next step: rebuild in `frontend/build` once Quicksilver is closed; check a floor result in game when the backend sends one.

### 2026-11-26: Frontend shows `strong_base` ("Strong base type!")
- Who: frontend agent
- Goal: support the new optional `price.result` field `strong_base` (PROTOCOL, added 2026-11-26) in the client, while the backend side is built in parallel.
- Done:
  - `price_result`: `StrongBase { baseType, minItemLevel, note }` + `Result::strongBase` (optional). Lenient: missing, null, not an object, or no non-empty string `base_type` → not set (never an error); a non-string `note` or a non-number / out-of-range (not 1…100) `min_item_level` is just left out. `strongBaseText(r)` → "Strong base type! Highest pure Armour · ilvl 85+" (parts dropped when missing), empty without an item or for `not_an_item`.
  - Overlay panel: a mint-green accent line with a left bar, below the price and range and above the meta line, for every status that has an item (priced, no_matches, trade_link, unsupported). It never replaces the price or the status message. It wraps, so a long note makes the panel taller, never wider. A real-font snapshot at 360 px shows the example on one line under "≥ 40 c".
  - Price checks tab: the Item cell ends with " · Strong base", and its tooltip is the full line.
  - `tests/fake_backend.h`: `priceResultPayload` now sends `"strong_base": null`.
  - Tests: `tst_price_result` (`strongBase_parse` with 14 rows covering present, absent, null and malformed; fields; every status with an item; no item; history cell and tooltip), `tst_overlay` (every status with an item, absent/null/malformed show nothing, fits the panel width and wraps a long note, plus a snapshot), `tst_price_check` (present/absent/null/malformed reach the view and history; one request, one copy).
  - `frontend/CLAUDE.md` updated.
  - Verified: build OK; `ctest -LE native` 15/15.
- Problems / surprises: `frontend/build/Quicksilver.exe` was locked (Quicksilver was running), so this build went to `QS_BUILD_DIR` in the session scratchpad. `frontend/build` is not updated.
- Handoffs: none (no backend or docs changes).
- Next step: rebuild in `frontend/build` once Quicksilver is closed; check a strong base (e.g. ilvl 86 Leviathan Gauntlets) in game once the backend sends `strong_base`.

### 2026-11-26: Backend sends `strong_base` (strong crafting bases)
- Who: backend agent (lead added this entry)
- Goal: flag strong crafting bases at a high enough item level on every price check (owner request; PROTOCOL `price.result.strong_base`, added 2026-11-26).
- Done:
  - `Quicksilver.Pricing.StrongBases` + `backend/priv/pricing/strong_bases.json`: 110 records from sections 1–3 of the owner's `shared/samples/price_overwrite.txt`. Read once on first use; a missing or invalid file → warning + empty list. Normal/Magic/Rare only; ilvl ≥ `min_item_level`. Magic items match on the longest listed base name inside the item name (no request). Two-Stone/Prismatic Ring need influence or a fracture (`requires`, internal only).
  - `Pricing.price/3` sets `strong_base` on every result that has an item, null otherwise. No extra request (tested).
  - All 110 names were checked against the full trade item list (2026-11-23 download): none unknown.
  - `samples_expected.exs`: `price_overwrite.txt => :not_an_item`, since `samples_test` reads every `*.txt` in `shared/samples/`.
  - Verified: `mix test` 395 tests, 0 failures; `mix format --check-formatted` clean.
- Not done: section 4 (over-quality, ilvl donors, fractured, influenced, cluster jewels); waiting on the owner.
- Next step: rebuild `frontend/build`; owner checks an ilvl 86 Leviathan Gauntlets in game.

### 2026-11-29: Two price-check bugs from the owner's in-game checks
- Who: lead
- Found in `%LOCALAPPDATA%\Quicksilver\logs\backend*.log`:
  - **Quicksilver Flask → error `internal`:** `TradeQuery.stat_filter/3` crashed (CaseClauseError) on a fixed-text stat, whose exact-text index entry is a bare id (flask enchant `enchant.stat_3287581721`; also a jewel's `enchant.stat_3948993189|26` on Nov 28). Now searched by id with no value.
  - **"Fated" bases (3.30) → trade 400 "Unknown item base type":** e.g. "Fated Sorcerer Gloves", "Superior Fated Paladin Gloves", "Fated Reaver Sword". The parser now strips `Fated ` like `Synthesised `.
- Tests: one regression test each; `mix test` 397 tests, 0 failures.
- Next step: owner re-checks the flask and a Fated item after restarting Quicksilver.

### 2026-11-29: README screenshots for Week 3
- Who: lead
- `QUICKSILVER_SNAPSHOT_DIR` (dev aid) now also saves the window after a tab switch and a new or updated price check, named after the visible tab (`price-checks-10.png`). It renders only Quicksilver's own window (`QWidget::grab`), never the screen, so the game can't be captured.
- README: Week 3 screenshots (Price checks and Shortcuts tabs, from the owner's in-game session) above the Week 2 dashboard; the feature list marks the dashboard and price check done.
- Verified: frontend build OK; `ctest -LE native` 15/15.

### 2026-12-05: B6 backend release (ERTS included)
- Who: backend agent
- Goal: package the backend so it runs on a PC without Elixir/Erlang (B6, INS-2), as a folder the Inno Setup installer can copy anywhere.
- Done:
  - `backend/mix.exs`: `releases: [quicksilver: ...]` with `include_erts: true`, `include_executables_for: [:windows]`, `strip_beams`, and a step that drops ERTS's `*.pdb` files and `beam.debug.smp.dll` (53 MB → 27 MB).
  - `backend/rel/env.bat.eex`: `RELEASE_DISTRIBUTION=none`; `backend/rel/vm.args.eex`: `-start_epmd false` (no epmd.exe daemon outliving the backend, no extra listener) and `+sbwt none` (no scheduler busy-wait next to the game).
  - Paths: `priv/pricing/*.json` were already read through `Application.app_dir/2`; no repo-relative paths at run time. No `runtime.exs` needed (launch config is read from env vars at boot; settings in `%APPDATA%\Quicksilver`). Backend logs still go to stderr; the client writes them to `%LOCALAPPDATA%\Quicksilver\logs`.
  - `backend/RELEASE.md` (build, launch command, VC++ runtime note); pointer in `backend/CLAUDE.md`.
  - Smoke test: release copied to a scratchpad path containing `Program Files\Quicksilver\backend`, started from another folder (also with spaces) with `PATH=C:\Windows\System32` only, `erl.exe` run directly. READY in 0.5 s; `hello` → `welcome` + `health`; online run fetched poe.ninja and trade leagues over TLS (both `ok` within 5 s); no child process except a transient `inet_gethost.exe`. Exit 0 about 1 s after stdin closed; also exits when the parent is killed without closing stdin; nothing left running. `bin\quicksilver.bat start` also works (cmd.exe → erl.exe).
  - `mix test`: 397 tests, 0 failures; `mix format --check-formatted` clean.
- Decisions: standard `mix release`, no single-binary wrapper (ADR-003; lead's call, owner can overrule). The client runs `erl.exe` directly, not the `.bat`.
- Problems / surprises:
  - The OTP Windows binaries need the **Visual C++ 2015–2022 x64 runtime** (`VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`, `MSVCP140.dll`). Present here because the Erlang installer installs it; not guaranteed on a clean PC. Not tested on a clean VM (Q3).
  - The smoke test used the real `%APPDATA%\Quicksilver\settings.json` (read the saved league `Covens`).
- Handoffs:
  - **Frontend (BackendLocator):** add a "release" mode before the dev lookup: when `<appDir>\backend\releases\start_erl.data` exists, read `<ERTS> <VSN>` from it and run, with `<B>` = `<appDir>\backend`:
    `<B>\erts-<ERTS>\bin\erl.exe -config <B>\releases\<VSN>\sys -boot <B>\releases\<VSN>\start -boot_var RELEASE_LIB <B>\lib -args_file <B>\releases\<VSN>\vm.args -noshell -s elixir start_cli -mode embedded -extra --no-halt`
    (each path one argument), working dir `<B>`, env as today (`QUICKSILVER_PORT=0`, `QUICKSILVER_TOKEN`). Don't run `bin\quicksilver.bat` (cmd.exe in between; the locator already rejects batch files). Job object + stdin close work unchanged. Details: `backend/RELEASE.md`.
  - **F7 installer:** copy the contents of `backend/_build/prod/rel/quicksilver/` (after `MIX_ENV=prod mix release --overwrite`) to `<appDir>\backend\`; install `vc_redist.x64.exe` when missing (the Qt client needs it too).
- Next step: frontend release mode in BackendLocator; F7 installer; Q3 clean-VM check of INS-2.

### 2026-12-05: F11 Map profit tab (frontend)
- Who: frontend agent
- Goal: Week 4 F11 / SES-3: a "Map profit" tab where the player types chaos + divines at three checkpoints and the number of maps, with investment, net profit, per map and per hour, saved per league.
- Done:
  - `src/core/map_profit.{h,cpp}` (pure): checkpoints, `summarize` (no division by zero: maps 0 → no per-map figure; 0 s or a clock that went back → no per-hour figure), step order, `record()` (rate kept with the session at the first record that has one; later dashboard rates never change it; divines with no rate are refused with a plain message), `parseRate`, all wording.
  - `src/core/map_profit_store.{h,cpp}`: `%APPDATA%\Quicksilver\map_profit.ini` (next to client.ini; QSettings INI like client.ini), per league: the session in progress (survives a restart) + finished sessions, newest first (max 500). Save first, then change; a write error changes nothing.
  - `src/ui/map_profit_panel.{h,cpp}`: the tab (rate line + optional typed rate, three rows with Record / Record again, Maps run, four figures + status line, Save to history / Discard session, saved sessions table + Remove; discard and remove ask first). Rate = `RatesFeed::divineChaos()` only when the feed's league is the tab's league. Follows the selected league; before the backend names one it shows the league used last time. No protocol change, no backend message, no game access, no timers.
  - `CommandCenterWindow::addMapProfitTab(store)`: tab after "Price checks", in a scroll area; the snapshot dev aid also fires on map profit changes (`map-profit-NN.png`). `main.cpp` creates the store before the window.
  - Tests: `tst_map_profit` (18 test functions incl. the SES-3 worked example: 120 c / +50 c / +5 c / +50 c) and `tst_map_profit_panel` (7 test functions, offscreen, fake backend: the example typed through the tab, rate kept after a rates push, no-rate path with a typed rate, no league, restart, confirmations, league switch, tab place, minimum window size unchanged, snapshot). `frontend/CLAUDE.md` updated.
  - Verified: `build.bat` OK (no warnings), 18/18 incl. native; `ctest -LE native` 17/17.
- Decisions: the rate is locked at the first recorded step that has a rate available (a chaos-only start can still be recorded with no rate); steps go in order and a step can be re-recorded until the next one is; history rows are only finished sessions (End recorded + "Save to history"). Sessions live in their own `map_profit.ini`, not in client.ini, so client.ini stays short and hand-editable.
- Problems / surprises: my snapshot test first looked for `map-profit-01.png` exactly; under load the queued snapshot from the recordings can land on the Dashboard tab first, so it now accepts any `map-profit-NN.png`.
- Handoffs: none (frontend only). Docs lane: README/PLAN can tick F11 once the owner has tried it.
- Next step: owner checks the tab by hand (see the session report); then the BackendLocator release mode (B6 handoff above) and F7.

### 2026-12-05: Frontend release mode for the backend + Release staging script (F7 prep)
- Who: frontend agent
- Goal: let the installed client start the bundled backend release (B6 handoff), and stage a Release Quicksilver.exe with its Qt runtime for the installer.
- Done:
  - `BackendLocator`: new release mode, checked after `QUICKSILVER_BACKEND_EXE` and before the dev lookup. If `<appDir>\backend\releases\start_erl.data` exists ("15.2 0.1.0"), it runs `<B>\erts-<ERTS>\bin\erl.exe` with exactly the argument list from the B6 handoff (each path one argument), working dir `<B>`, environment unchanged. Never `bin\quicksilver.bat`. A set `QUICKSILVER_BACKEND_DIR` skips it (a developer's choice). A malformed `start_erl.data` (not two plain version tokens; `..` and slashes refused) or a missing erl.exe / start.boot / sys.config / vm.args / lib falls back to the dev lookup, and `main.cpp` logs `backend locator: Backend release skipped, trying the development backend instead: <reason>.`. If the dev lookup finds nothing either, the error shown is "The backend that came with Quicksilver can't start: … Reinstall Quicksilver." client.log now also says `backend mode: release|dev|explicit`.
  - `tst_backend_locator`: 7 new cases (exact command in a path with spaces, release before dev, explicit and `QUICKSILVER_BACKEND_DIR` overrides, no folder → no note, 10 malformed or incomplete releases → dev + note, broken release with no dev → "Reinstall").
  - `frontend/build_release.bat [staging dir]` (default `frontend\dist`): Release build in `build-release\` (Ninja, same vcvars / `QT_DIR` as build.bat, `QS_DEPLOY_QT=OFF`, target Quicksilver only), copies the exe, then runs `windeployqt --release --no-translations --no-compiler-runtime --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw`. It only clears a folder that has a Quicksilver.exe or is empty, and fails if a PDB / ILK / `Qt6*d.dll` gets staged. CRLF, per .gitattributes.
  - Staged result: 19 files, 27 MB. Quicksilver.exe (768 KB, GUI subsystem, icon resource linked), Qt6Core / Gui / Network / Svg / WebSockets / Widgets, and plugins in platforms/qwindows, styles/qmodernwindowsstyle, tls/(schannel, certonly, openssl backends), networkinformation/qnetworklistmanager, iconengines/qsvgicon, imageformats/(gif, ico, jpeg, svg), generic/qtuiotouchplugin. `--no-system-dxc-compiler` drops dxcompiler.dll + dxil.dll (15 MB), which a widgets app doesn't use.
  - `.gitignore`: `/frontend/dist/` (`build-release` was already covered by `/frontend/build-*/`). `frontend/CLAUDE.md` updated.
  - Verified end to end: copied `dist` + the B6 release (`mixbuild_rel\prod\rel\quicksilver`) to a scratchpad `...\stage\Program Files\Quicksilver\{,backend}` and started it with `PATH=C:\Windows\System32;C:\Windows` (no Erlang, Elixir or Qt on PATH) and its own log, config and snapshot folders. Mode `release`, READY in 0.5 s, connected, 8 leagues, 107 Covens rates, dashboard snapshot OK. After the client was killed, the job object ended erl.exe and nothing was left running.
  - Tests: `build.bat` 18/18 (incl. native); `ctest -LE native` 17/17.
- Decisions: release > dev, but `QUICKSILVER_BACKEND_DIR` beats release so a developer can point an installed exe at the source backend. The tls plugins are staged as asked, though the client only talks plain `ws://127.0.0.1`; `qopensslbackend` is inert without OpenSSL DLLs (Qt falls back to schannel).
- Problems / surprises: a `q*d.dll` debug-DLL check wrongly matched `qschannelbackend.dll`, so the check is now limited to `Qt6*d.dll`.
- Handoffs: **Installer (F7):** copy `frontend\dist\*` to `{app}`, and the backend release to `{app}\backend` (must contain `releases\start_erl.data`). Install `vc_redist.x64.exe` when missing; neither side ships the VC++ runtime.
- Next step: installer script; Q3 clean-VM check (VC++ runtime, SmartScreen).

### 2026-12-05: Currency icons: downloader + disk cache (integrations)
- Who: integrations agent
- Goal: Stretch "Currency icons": download each currency's icon once and cache it on disk, so the backend lane can send PROTOCOL `icons.update`.
- Done:
  - `Quicksilver.Integrations.Icons` (new, last child of `Integrations.Supervisor`):
    - Subscribes to `:rates`. After each rates push it runs one download round in a task, so `rates.update` is never delayed.
    - Sources: the `image` paths in the Currency overview we already fetch (`core.items` first, so Chaos Orb is included, then `items`). `Parser.exchange_images/1`; `PoeNinja.currency_images/2` serves them from the cached entry.
    - Files go in `%LOCALAPPDATA%\Quicksilver\icons\<id>.png` plus `index.json` (names and source URLs). The PNG signature is checked and each file is written atomically. Ids are sanitised.
    - Each icon is downloaded once and reused across restarts. It is downloaded again only if its image URL changes.
    - No 4xx storms: a 4xx, a non-PNG body or a body over 1 MiB is not retried this session. A 429, 5xx or network error ends the round.
  - `HTTP.get_binary/2` (same User-Agent and limiter as `get_json`; `:accept`, `:max_body`). `Urls.poe_cdn_image/1` accepts `https` on `web.poecdn.com` only. `Urls.poe_image_mirror/1`.
  - `Config.icons_dir/0`: config `:icons_dir` or `QUICKSILVER_ICONS_DIR`. In the test env it points under the system temp dir, so tests never touch the real cache.
  - `PubSub` topic `:icons` (table updated). `Integrations.subscribe/1` and `unsubscribe/1` accept `:icons`.
  - DATA_SOURCES.md: source table row, "Implementation (currency icons)", caching-policy row, behaviour-changes entry.
  - Tests: `icons_test.exs` (13 tests): fixture HTTP only, synthetic PNG bytes, per-test tmp dir. `integrations_test` child order updated.
  - Verified: `mix test` 410 tests, 0 failures; `mix format --check-formatted` clean; no compile warnings.
  - Online smoke (dev, cache in the session scratchpad, random port): 107 icons (Covens), 588 KiB total (2.6–7.5 KB each), 54 s cold. One push with the full list. A second run listed 107 icons at boot, downloaded nothing and sent no push. The real `%LOCALAPPDATA%\Quicksilver` got no `icons` folder. No PNG is in the repo.
- Decisions:
  - Cache dir is `:filename.basedir(:user_data, "Quicksilver")` + `icons`. `:user_cache` would be `...\Quicksilver\Cache`.
  - Pacing: limiter bucket `:poe_images`. Neither host sends rate-limit headers, so that means one request in flight, plus a 250 ms gap (4 per second at most).
  - Icons never expire. They are re-checked after every Currency refresh and on each league change.
  - The `:icons` push fires on new icons **or a changed name**.
- Problems / surprises:
  - **`web.poecdn.com` fails TLS with our Erlang/OTP 27.2 (`ssl` 11.2.6).** Its new Let's Encrypt `YE2`/`Root YE` chain gets `unsupported_certificate` / `key_usage_mismatch`; OpenSSL/curl accept it.
  - `www.pathofexile.com` serves the same `/gen/image/...` paths with byte-identical PNGs (md5 checked). So after a TLS failure on the CDN (nothing was sent there), icons come from www for the rest of the session. TLS verification was not relaxed.
  - This will matter for any other GGG CDN use, e.g. the Currency Exchange history API on `web.poecdn.com`. An OTP upgrade may fix it.
- Handoffs:
  - **Backend (gateway, `icons.update`):**
    - `Quicksilver.Integrations.icons/0` returns `[%{id: String.t(), name: String.t(), path: String.t()}]`.
      - `path` is an absolute native Windows path (`C:\Users\...\icons\chaos.png`).
      - Only entries whose file exists, sorted by name, `"chaos"` included.
      - Never blocks on the network; `[]` before any download.
    - `Quicksilver.Integrations.subscribe(:icons)` delivers `{Quicksilver.Integrations, :icons, icons}`: the full list, once per download round that saved new icons (or renamed one).
    - Not sent when nothing changed, so on `rates.subscribe` send `icons.update` from `icons/0` if it is non-empty.
    - No error case.
  - **Docs lane (PROTOCOL `icons.update`):** "Where they come from" says `web.poecdn.com`. The URLs are on that host, but with OTP 27.2 the bytes come from `www.pathofexile.com`. Worth a word there; my lane doesn't edit PROTOCOL.
- Next step: backend lane wires `icons.update`. Re-check the CDN's TLS after an OTP upgrade.

### 2026-12-05: Currency icons in the client (Stretch, frontend)
- Who: frontend agent
- Goal: the owner's ask: wherever a pop-up or the command center names a currency, show its icon at the font's size next to it. Contract: PROTOCOL `icons.update` (backend side built in parallel; tested against `fake_backend.h`).
- Done:
  - `src/core/currency_icons.{h,cpp}`: `CurrencyIcons` registry (owned by `Dashboard`, attached to its `ProtocolClient`): handles the `icons.update` push (full list replaces the previous one; unknown fields ignored; malformed push ignored; harmless with no rates subscription). Lookup by id or name, case-insensitive. Reads only the local file the backend names, lazily; relative, UNC and URL-like paths refused (rule 1), over 1 MiB / missing / unreadable → no icon. Cached smooth scaling per size and device pixel ratio, and data: URLs for rich text. `currency::split()` finds the units in UI text ("145.7 c", "3 div", "1 divine = 200 chaos", "c per divine"). `kCurrencyKeysRole` on `RatesModel` (Name) and `PriceHistoryModel` (Item); Chaos / Divine header icons on the rates table.
  - `src/ui/currency_text.{h,cpp}`: `setCurrencyText()` for labels (rich text only when an icon is drawn, everything else HTML-escaped; plain text kept for the accessors) and `CurrencyItemDelegate` / `attachCurrencyIcons()` for tables (icon in place of units, leading icon from the role, wider size hint).
  - Wired: rates table + meta line, Price checks tab, Map profit tab (Chaos held / Divines held labels, rate line and "c per divine" unit, recorded lines, figures, message, saved sessions table), overlay (title of a currency item, price, range / stack, body; re-renders and refits if icons arrive while it is open). `main.cpp` gives the overlay the dashboard's registry. Snapshot dev aid also fires on an icons change.
  - Tests: new `tst_currency_icons` (9 functions) and `tst_currency_icons_widgets` (4 functions; pixel checks on coloured PNGs the test makes in a temp dir; `QS_ICONS_SNAPSHOT_DIR` keeps real-font PNGs). `fake_backend.h`: `pushIcons`, `iconsUpdate`, `iconEntry`. `ctest -LE native` 19/19 (incl. backend e2e). `frontend/CLAUDE.md` updated.
- Decisions (style): an amount's unit is replaced by the icon **after** the number ("145.7 [icon]", "3 [icon]", "Range 14 – 16 [icon]", "1 [div] = 200 [c]", "150 [c] per [div]"); a currency's **name** gets the icon **before** it (rates Name column, a priced currency item's title, the history Item cell, the map profit field labels). Icon height = `QFontMetrics::height()` of the text's own font (so 16pt price line → bigger icon than 9pt meta), rendered at device pixels for the screen's DPR. No icon → the text is exactly as before. Spin box suffixes (" c", " div") stay text (QSpinBox can't hold images); their column labels carry the icons. Plain numbers in the rates Chaos / Divine columns get no per-cell icon; the headers have them.
- Problems / surprises: an icon is wider than the letter "c", so resize-to-contents columns clipped it until the delegate's `sizeHint` added the difference. Offscreen has no fonts, so the visual check used the `windows` platform snapshots.
- Handoffs: none. Backend lane: the client relies on `path` being an absolute local path (drive letter); a UNC path would be refused.
- Next step: owner checks by hand with the real backend icons (see the session report).

### 2026-12-05: `icons.update` in the gateway (backend)
- Who: backend agent
- Goal: wire the integrations lane's icon source into the gateway per PROTOCOL `icons.update`.
- Done:
  - `Gateway.DataSource`: new `icons/1` callback (topic `:icons` added); production forwards to `Quicksilver.Integrations.icons/0`.
  - `Handlers.Dashboard`:
    - `rates.subscribe` also subscribes to `:icons`, and its task reads `icons/1` after the rates and league reads.
    - Right after the reply, it sends `icons.update` (id null) when the list is non-empty. This follows the error reply too, because the subscription stays.
    - `:icons` broadcasts are pushed while subscribed, and are held (newest only) while a `rates.subscribe` is in flight, so on a cold start they still come after the reply.
    - `rates.unsubscribe` unsubscribes `:icons` and drops held icons.
    - Payload is exactly `{icons: [{id, name, path}]}`.
    - A failing icons read is logged and treated as `[]`, so the rates reply is never spoiled.
  - Test support: `StackSource.icons/1` returns `[]`; `ScriptedSource` takes an `:icons` fun.
  - Tests: 8 new in `dashboard_test.exs` "icons.update":
    - pushed after the reply, extra keys stripped
    - not sent when empty
    - sent after an error reply
    - a failing read is harmless
    - broadcasts forwarded
    - a cold/pending subscribe holds a broadcast until after the reply, sent once
    - never-subscribed client gets nothing
    - unsubscribe stops pushes
  - `mix test`: 418 pass. `mix format --check-formatted` clean.
- Decisions: `league.set` in flight doesn't hold icons (only `rates.subscribe` does). When a held broadcast exists at reply time it wins over the task's read (a later state always brings its own broadcast).
- Problems / surprises: none. Pre-existing compile warnings in `test/support/pricing_sources.ex` (`@impl` with no behaviour), not touched.
- Handoffs: none.
- Next step: owner checks icons end to end with the real backend.

### 2026-12-05: Currency icons: quiet, remembered CDN fallback (integrations)
- Who: integrations agent
- Goal: The owner read the CDN TLS fallback in backend.log as an error. Make it quiet and stop it repeating on every launch, without relaxing TLS verification.
- Done:
  - `Icons` saves the refusal in `icons/index.json` as `"cdn_tls": {"refused_at", "ssl"}`.
    - For 7 days (`:cdn_retry_s`), or until the `ssl` application version changes, downloads go straight to `www.pathofexile.com`, across restarts too.
    - After that, the next download probes the CDN once. If the CDN answers, the record is cleared; if it refuses, the record is renewed.
  - CDN requests pass `tls_log_level: :error`. This is a new `HTTP.get_binary/2` option, passed to `MintAdapter` as the `ssl` `log_level` of that one connection. OTP's `[notice] TLS ... CLIENT ALERT` line is gone; global logger levels are untouched and verification is unchanged.
  - Our own line is now `info`, once per probe: "icons: web.poecdn.com's certificate chain isn't accepted by this Erlang version (:unsupported_certificate); downloading icons from www.pathofexile.com instead (same files)".
  - Tests (7 new):
    - the refusal is saved with the ssl version;
    - within the window the CDN isn't contacted;
    - after the window the CDN is probed once (record cleared when it answers, renewed when it refuses);
    - a different ssl version probes again;
    - only CDN requests carry `tls_log_level: :error`;
    - the log line is a single `[info]` with no warning (non-async module; raises the `Icons` module level to info for the test).
  - DATA_SOURCES.md updated (implementation and caching rows).
  - Verified: `mix test` 425 tests, 0 failures; format clean; no warnings.
  - Live, fresh scratchpad cache: run 1 logged no OTP notice and one info line, then 107 icons; `index.json` has `cdn_tls` with ssl 11.2.6. Run 2 logged nothing about TLS or icons.
- Handoffs: none. The API is unchanged from the entry above.
- Next step: none. After an OTP/ssl upgrade the CDN is probed again on its own.

### 2026-12-05: Command center text 2 pt bigger (frontend)
- Who: frontend agent
- Goal: owner request: all command center text (every tab, status bar, menus) about 2 pt bigger, set in one place; the in-game overlay unchanged.
- Done:
  - `CommandCenterWindow` (one place): the first window raises the **application** font by `kExtraPointSize` = 2 pt, plus the platform's per-class fonts (menu bar, menus, status bar, tool tips, message boxes), before it builds any widget. Headings (×1.25), figures (×1.35) etc. follow because they are computed from it. The Backend log's fixed font gets +2 explicitly. `applyTextSize()` scales fixed table column widths and row heights (factor 11/9 with Windows' 9 pt default). Default window size 960×720 → 1100×800 (fits 1920×1080; the minimum size stays far below it).
  - Price checks: the Estimate column now also grows to fit its longest estimate (with icons). With real fonts a range row was 14 px wider than the scaled 257 px.
  - New `tst_text_size` (with `QS_TEXT_SIZE_SNAPSHOT_DIR`): +2 everywhere incl. menu bar, menus, status bar, muted style-sheet labels; heading / figure / log ratios; column widths; row heights; no clipped buttons or one-line labels on any tab at the default size; the Estimate column fits; currency icons at the new font height; the overlay's text sizes are identical to before. `frontend/CLAUDE.md` updated.
  - Verified: `ctest -LE native` 20/20. The window tests (`tst_text_size`, `tst_game_status`, `tst_map_profit_panel`, `tst_dashboard_widgets`, `tst_chat_shortcuts`) also pass on the real `windows` platform. I looked at a real-font snapshot of every tab.
- Decisions: the change is to the application font, not only the window's font. A label with a style sheet keeps the font it was polished with when its sheet was set, before it had a parent. With a window-only font, all the muted grey lines stayed at 9 pt (seen in the first snapshots). The overlay is unaffected because every overlay text size is in its own style sheets; only its tool tips are 2 pt bigger.
- Problems / surprises: see Decisions. A test that constructs a `CommandCenterWindow` leaves the app font raised for the rest of that test exe; all existing tests still pass.
- Handoffs: none.
- Next step: owner looks at the window at their display scale (snapshots listed in the session report).

### 2026-12-05: Ctrl+F for the rates filter (frontend)
- Who: frontend agent
- Goal: owner request: Ctrl+F on the Dashboard tab focuses the "Filter by name" box and selects its text.
- Done: `CommandCenterWindow` has a `QShortcut(QKeySequence::Find)` with `Qt::WindowShortcut` context (`findShortcut`). It acts only while the Dashboard tab is current and calls `RatesPanel::focusFilter()` (focus + select all; nothing happens while the box is disabled because there are no rates). It is a Qt shortcut for this window only: nothing goes through `GameInput` / `RegisterHotKey`, so the game and other programs never see it. Esc while the box has focus clears it (a `Qt::WidgetShortcut` on the box). Placeholder "Filter by name (Ctrl+F)" plus a tooltip. Test `commandCenter_ctrlF_focusesFilter_onDashboardOnly` in `tst_dashboard_widgets`: shortcut context, nothing on another tab, focus and select-all on Dashboard, typing replaces, Esc clears, no backend request. Passes offscreen and on the windows platform. `ctest -LE native` 20/20. `frontend/CLAUDE.md` updated.
- Decisions: on other tabs Ctrl+F does nothing for now (per the request).
- Handoffs: none.
- Next step: none.

### 2026-12-07: UX audit of the Qt client (frontend, audit only)
- Who: frontend agent
- Goal: final-week UX/UI audit as a first-time user: real-font snapshots of every command center tab and overlay state, then a ranked list of problems and improvements.
- Done:
  - About 90 real-font snapshots (`QT_QPA_PLATFORM=windows`), made at 100 %, 125 % and 150 % scale:
    - every tab with data;
    - first run (backend starting), ready timeout, broken install, loading, stale + degraded, no rates for the league, league list error, disconnected;
    - map profit with no rate / no league;
    - shortcuts refusal and held key;
    - About dialog and menus;
    - every overlay state, with and without currency icons.
  - The snapshot helper was built out of tree in the session scratchpad (it `add_subdirectory`s `frontend/`). No repo files changed apart from this entry; no version bump.
  - Ranked findings (5 High, 10 Medium, 13 Low) are in the session report.
  - Top items:
    - no first-run guidance (Ctrl+D, Windowed / Windowed Fullscreen, admin);
    - hotkey errors point to client.ini with no path, and there is no settings UI;
    - closing the window quits the hotkeys (no tray icon);
    - the Failed state still shows "Waiting for the backend";
    - the 1100×800 default doesn't fit 1080p at 150 % and the geometry isn't remembered;
    - hard-coded light-theme greys, amber and red are about 3.3–3.4:1 in dark mode;
    - chaos and divine icons can't be told apart at table size.
- Decisions: none (audit only).
- Problems / surprises: the app follows Windows dark mode, but its style-sheet colours were picked for a light background. The strong-base `border-left` bar on the overlay doesn't render.
- Handoffs: **Backend (if M6 is taken up):** send `trade_url` for `no_matches` (poe.ninja) and, where possible, `unsupported`, so those overlay panels get an "Open on trade site" button. PROTOCOL first.
- Next step: owner picks which items to fix before v0.1; the quick wins (H4, H5, M1, M2, M7, M10, H1's status line) are each S.

### 2026-12-12: Security review #6, capped gzip inflate
- Who: integrations agent
- Goal: fix SECURITY_REVIEW.md #6 (gzip bodies inflated with `:zlib.gunzip/1` and no size limit).
- Done:
  - `Integrations.HTTP` now inflates with `gunzip_capped/2` (`:zlib.open`, `inflateInit(z, 31)`, `safeInflate` loop, `inflateEnd` to detect truncation, `:zlib.close` in `after`). Cap = the request's `:max_body` (icons 1 MiB), default 128 MiB. Also applies to the error-body path of `:error_body` requests.
  - Over the cap: `{:error, {:transport, :body_too_large}}`, the adapter's existing error, so Icons marks the URL failed for the session (no retry storm); `describe_error` gives "response too large". Corrupt/truncated gzip: `{:decode, {:gzip, _}}`.
  - Tests (`http_test.exs` "gzip cap"): in-limit gzip decodes; a 200 MiB-of-zeros gzip bomb (built in 1 MiB deflate steps, ~200 KB) is refused under a 1 MiB cap inside a process with a 32 MiB `max_heap_size` including shared binaries (verified the guard kills the process with a 100 MB cap), and under the default cap within 5 s; truncated, header-only, corrupt and empty gzip are decode errors.
  - DATA_SOURCES.md: decompressed-size cap documented.
- Decisions: reuse `:body_too_large` rather than a new error so existing callers handle it.
- Problems / surprises: `:zlib.safeInflate` returns `{:finished, _}` when the *input* is used up, even for a truncated stream; only `inflateEnd/1` raises `data_error`.
- Handoffs: none. No VERSION change (0.2.0 already set by the caller).
- Next step: none.

### 2026-12-12: Security review backend fixes #1, #2, #7, #10 (backend)
- Who: backend agent
- Goal: fix the backend rows of `docs/SECURITY_REVIEW.md` for the 0.2.0 release (version already bumped to **0.2.0** by the caller; not changed here).
- Done:
  - **#1 token fails closed.** `Launch.parse_env/2` now returns an error for a missing/empty `QUICKSILVER_TOKEN`; `Launch.config!/0` writes one `quicksilver: cannot start: ...` line to stderr and halts with status 1 (an invalid `QUICKSILVER_PORT` now exits the same way instead of a crash report). Dev opt-in `QUICKSILVER_ALLOW_NO_TOKEN=1` (exactly `"1"`) is honoured only when app env `:allow_no_token_opt_in` is true: `false` in `config.exs`, `true` in `dev.exs`/`test.exs`, so a `mix release` (prod) refuses it with its own message. The Qt client always passes a token (dev and release), so it is unaffected. PROTOCOL.md "Development" token line, `backend/CLAUDE.md` and `RELEASE.md` updated. Tests: `launch_test` (missing/empty refused with and without permission, opt-in only where permitted, exact value, token wins, prod config is false) and a new e2e test (`mix run` with no token exits 1 with the message; with the opt-in it gets READY).
  - **#2 log hygiene.** `Gateway.HTTP.log_safe/1` = `inspect(x, printable_limit: 40, limit: 5)`; used for the pre-hello `type` (`socket.ex`) and the refused `Origin` (`gateway/http.ex`). New `log_hygiene_test.exs`: 500 KB type and 5 KB Origin give log output under 1 KB, newlines escaped (no forged lines).
  - **#7 listener.** `Endpoint.transport_options/0` = `[exclusiveaddruse: true]` passed via `thousand_island_options` (OTP 27 accepts it on Windows; ignored elsewhere). Checked by hand: with OTP 27.2 on Windows a second bind already failed even with plain `reuseaddr` (and a Python SO_REUSEADDR squatter got WSAEACCES), so this pins the behaviour rather than fixing a live hole. `endpoint_test`: port 0 and a fixed free port both serve a handshake, and a second gen_tcp bind and a second Endpoint on the same port both fail. Also checked on 47474 by hand (free at the time): binds, duplicate binds `:eaddrinuse`.
  - **#10 release trimming.** New release step `drop_unused_executables/1` in `mix.exs` deletes `ct_run dialyzer epmd erl_call erl_log erlc erlsrv escript heart start_erl typer yielding_c_fun` (.exe) and `releases/COOKIE`. ERTS bin now holds only `erl.exe`, `erlexec.dll`, `beam.smp.dll`, `inet_gethost.exe` (DNS) and the `erl` script. `rel/env.bat.eex` sets a random per-run `RELEASE_COOKIE` so `bin\quicksilver.bat start` still works without the file (verified). Release is 26 MB.
  - Smoke test of the built release (scratchpad, erl.exe started the client's way): with a token, READY + `welcome`, wrong token `unauthorized`; no token, empty token, and no token + `QUICKSILVER_ALLOW_NO_TOKEN=1` all exit 1 with the stderr line and no READY.
  - `mix test`: 440 tests, 0 failures (2 e2e excluded; `--only e2e` passes). `mix format --check-formatted` clean; no compile warnings.
- Decisions: opt-in permission lives in app config (compiled into the release's `sys.config` from `config.exs`/`prod.exs`) rather than a runtime check for `RELEASE_*` vars, because the client starts erl.exe directly and those vars aren't set.
- Problems / surprises: I ran a project-wide `mix format` while integrations was editing `integrations/http.ex` for #6; if that file had unformatted in-progress code it may have been reformatted (whitespace only). No other edits to integrations files.
- Handoffs:
  - **QA:** TEST_PLAN TP-LAUNCH-004 ("no token turns the check off") is now "no token refuses to start; `QUICKSILVER_ALLOW_NO_TOKEN=1` in dev turns it off"; covered by `launch_test` and the e2e test.
  - **Owner / anyone running the backend by hand:** `mix run --no-halt` now needs `QUICKSILVER_ALLOW_NO_TOKEN=1` or a token.
- Next step: rebuild the installer so the staged backend picks up the trimmed release.

### 2026-12-12: Client 0.2.0 security and UX fixes (frontend)
- Who: frontend agent
- Goal: the owner-approved frontend rows of docs/SECURITY_REVIEW.md and the UX audit items for release **0.2.0**. VERSION was already 0.2.0 and wasn't changed.
- Done:
  - Security:
    - #5: every label that shows server or user text is now `Qt::PlainText`.
    - #3: Release builds have no dev backend lookup, env overrides or embedded source path (`resolveInstalled`, `QS_DEV_BACKEND`).
    - #2 (client half): client.log and backend.log are capped at 5 MB per run.
    - #13: Release builds link with `/guard:cf` and `/CETCOMPAT`. Confirmed with dumpbin on `frontend\dist\Quicksilver.exe`, and no dev strings were found in the exe.
  - UX:
    - H4: the failed-backend state reads "The backend didn't start", with Restart backend and Open log folder buttons, readable error text, and the game card says "Ctrl+D waits for the backend". The log view wraps.
    - H5: the first window size is clamped to the screen, and the geometry is saved in client.ini.
    - M1/M2: `ui/text_tone` dark/light colours at 4.5:1 or better, and a readable overlay hint.
    - M3: table cells show the unit and its icon; Volume is now "Volume (c)" with no per-cell icon.
    - M7: capture failures name the hotkey and the admin cause.
    - H1: Getting started card (Hide is remembered) and Help > How to use Quicksilver.
    - H2: messages give client.ini's full path, plus File > Open settings folder.
    - M5: single instance (`core/single_instance`, new `tst_single_instance`).
    - M9: About dialog with version, repo link, MIT, Qt LGPL v3, the not-affiliated line, and what it reads (clipboard once per press, game window state; never memory, traffic or game files; no Client.txt claim), plus About Qt.
    - M10: "No currency matches …" and an unclipped "Filter (Ctrl+F)".
  - Tests: 22/22 pass with `ctest -LE native`. `build_release.bat` staged cleanly. Real-font after-snapshots are in the session scratchpad (`ux_after\`).
- Decisions: the single-instance dev override `QUICKSILVER_ALLOW_SECOND_INSTANCE=1` exists only in non-Release builds. Status-dot colours were left unchanged.
- Problems / surprises: the Getting started text widened the window's minimum size; it now uses an Ignored horizontal size policy. The offscreen screen is 800×800, so the geometry test uses a size relative to it.
- Handoffs: scribe: frontend/CLAUDE.md has new notes, but its paragraph on release fallback to the dev lookup now applies to dev builds only. Release notes for 0.2.0 should list the items above. qa: a manual pass on a real install is needed for single instance (double launch) and the About links.
- Next step: the owner's manual check of the installed 0.2.0, then commit.

### 2026-12-12: Navigation sidebar, client 0.3.0 (frontend)
- Who: frontend agent
- Goal: the owner's request to replace the command center's top tab bar with a collapsible left navigation rail. **VERSION 0.2.0 → 0.3.0** (frontend iteration).
- Done:
  - New `frontend/src/ui/nav_rail.{h,cpp}`. The rail is collapsed by default at 56 px, showing icons with the name and key in the tooltip. Expanded, it shows icon + name and is as wide as the longest name.
  - Switching: a toggle at the top or Ctrl+B. The state is kept in client.ini as `ui/nav_expanded`. Ctrl+1…6 jump to pages.
  - The selected page has an accent bar and background; there is a hover background and a focus ring. Items are focusable buttons with accessible names.
  - Pages in order: Dashboard, Price checks, Map profit, Shortcuts, Backend log. Help (How to use) and Settings (settings folder) sit at the bottom, with room for a future Build page.
  - The QTabWidget stays as the page stack with its bar hidden, so Ctrl+F on the Dashboard, snapshot file names, the getting-started card, geometry and existing tests are unchanged.
  - Icons: no art was added. `frontend/resources/nav/README.md` lists the 10 expected files (256×256, white on transparent). Any `resources/nav/*.png` is compiled into `:/nav/` by a CMake glob with CONFIGURE_DEPENDS. That wiring was verified in a scratch project, not in the repo. Icons are tinted to the text colour, or the accent when selected. A missing file gets a rounded-square monogram (D, PC, MP, S, L, ?, St, « / »).
  - `Tone::Accent` added to `ui/text_tone`. All rail colours are at least 4.5:1, and a test checks this.
  - Tests: new `tst_nav_rail` covers order, the hidden bar, click, Ctrl+N and Ctrl+B, persistence, tooltips, Help, monogram vs tinted icon, and contrast. `tst_text_size` and `tst_dashboard_widgets` were adjusted. `ctest -LE native`: 23/23 pass. Snapshots are in the session scratchpad `ux_sidebar\`.
- Decisions: no width animation (instant), which the request allows. Adding a page grows the window to its new minimum size.
- Problems / surprises: the rail adds 56 px to the minimum width. The offscreen test screen (800 px) is now narrower than that minimum, so tst_text_size checks the minimum against the 1920×1080 default size.
- Handoffs: owner: drop the icon PNGs into `frontend/resources/nav/` and rebuild. scribe: release notes for 0.3.0.
- Next step: the owner's review of the sidebar, then the icons.

### 2026-12-12: Build page data sources: passive tree + build links (integrations)
- Who: integrations agent
- Goal: the two data sources behind PROTOCOL "Builds: Path of Building": GGG's passive tree export (node names) and pobb.in/pastebin build links. VERSION is already 0.3.0 and wasn't changed (this is part of the 0.3.0 build page feature).
- Done:
  - `Quicksilver.Integrations.PassiveTree` (new). It downloads GGG's `skilltree-export` `data.json`, keeps it on disk at `%LOCALAPPDATA%\Quicksilver\tree\data.json` (config `:tree_dir` / `QUICKSILVER_TREE_DIR`; test env under temp) with a 7-day refresh, and serves the cached copy if a refresh fails. Only a compact node lookup is held in memory. Loading is lazy and concurrent callers share one load. After a failed download it backs off for 5 min.
  - `Quicksilver.Integrations.BuildLinks` (new): fetches pobb.in and pastebin raw codes with an allow-list URL check (`Urls.build_link_raw/1`), a 512 KiB cap (wire and gunzip), 2 s pacing per host plus one in flight, and 429 pauses. Codes are cached in memory for 24 h (max 50). Concurrent calls for one link share one fetch.
  - `Urls`: `skilltree_export/0`, `skilltree_export_mirror/0`, `build_link_raw/1`. `Config.tree_dir/0`. Both servers are added to `Integrations.Supervisor` (after Icons). There is a public API in `Quicksilver.Integrations`.
  - Tests: `passive_tree_test.exs` (14) and `build_links_test.exs` (12, incl. 23 rejected URL forms), all on fixtures. There is a new recorded fixture `skilltree_export.json`, trimmed to 10 real nodes. `integrations_test.exs` was updated for the new children and the offline API. Full `mix test`: 466 tests, 0 failures, 2 excluded. My files are formatted.
  - DATA_SOURCES.md: source table rows, "Implementation (build page)", two caching rows, and a behaviour-change entry.
- Decisions: GitHub's API host is the TLS fallback for the tree (below). The tree's 7-day TTL is based on the file mtime and ignores the 300 s header (patch-cadence data). Build-link codes are checked to be base64-like characters before they are returned (so an HTML page is `:bad_response`, not a decoder error).
- Problems / surprises:
  - **raw.githubusercontent.com fails TLS on OTP 27.2** (`key_usage_mismatch`, Let's Encrypt `YR2` chain, the same bug as the icons CDN). Downloads fall back to `api.github.com/repos/grindinggear/skilltree-export/contents/data.json?ref=master` (`accept: application/vnd.github.raw+json`). It has a Sectigo chain, the file is verified byte-identical, and it is 6.7 MB uncompressed. Verified live in dev through `MintAdapter`: 3,461 nodes in about 1 s, and a disk reload took 74 ms. GitHub's `x-ratelimit-*` (60/h unauthenticated) isn't parsed by our limiter. At most one download a week keeps us far below it (documented).
  - No public pobb.in build id was at hand, so only the 404 path of `pobb.in/<id>/raw` (JSON body) and `pastebin.com/raw/<id>` (HTML) was seen live. A 200 `text/plain` code is expected but unverified.
  - The export's `tree` field is `"Default"`, so the data has no tree version to compare with the build's `tree_version`.
  - My `mix format` run also reformatted `lib/quicksilver/builds/build.ex` and `pob_item.ex` (whitespace only). `mix format --check-formatted` still flags `lib/quicksilver/builds.ex` and `builds/folder.ex`, which are the backend agent's files in progress and weren't touched.
- Handoffs:
  - backend (builds decoder/gateway): the final API.
    - `Quicksilver.Integrations.tree_nodes/0` returns `{:ok, %{integer_id => %{name: String.t(), kind: :keystone | :notable | :ascendancy_notable | :ascendancy_start | :class_start | :mastery | :normal, ascendancy: String.t() | nil}}}` or `{:error, :offline | :unavailable | :bad_response | :timeout}`. Any error → `tree_data: "missing"`. It blocks at most 35 s, only on the first load (fast after that). Keys are the integers in PoB's `<Spec nodes="...">`. Jewel sockets and ascendancy small nodes are `:normal`. To exclude ascendancy nodes from `points`, use `ascendancy != nil`.
    - `Quicksilver.Integrations.fetch_build_code(url)` returns `{:ok, code}` (whitespace stripped) or `{:error, :unsupported_link}` → `unsupported_link`. Any other `{:error, :not_found | :too_large | :bad_response | :rate_limited | :unavailable | :offline | :timeout}` → `upstream_unavailable`. It blocks up to 60 s (2 s pacing per host). Run it in a task, not in the socket process.
  - backend (owner of `backend/CLAUDE.md` / ARCHITECTURE): the integrations subtree now has `PassiveTree` and `BuildLinks` (see the `Integrations.Supervisor` moduledoc).
  - qa: one real pobb.in link through `build.load` once the gateway is in. Check a `200` `text/plain` body, then update DATA_SOURCES.md from "unverified".
- Next step: record a real pobb.in 200 response as a fixture when a public build link is available.

### 2026-12-12: Path of Building build page, backend (build.list / build.load)
- Who: backend agent
- Goal: implement PROTOCOL "Builds: Path of Building" (`build.list`, `build.load` saved / code / link) in the backend, tested and hardened. VERSION stays **0.3.0** (already set by the caller).
- Done:
  - `Quicksilver.Builds` (facade) + `backend/lib/quicksilver/builds/`:
    - `Code`: export code ↔ XML. Whitespace, missing padding and `+`/`/` are tolerated. The code may be at most 512 KiB. zlib inflate is capped at 8 MiB output (a `safeInflate` loop like integrations' `gunzip_capped`, window bits 15). Encode = zlib + URL-safe base64, padded like PoB.
    - `Xml`: OTP `xmerl_sax_parser` with `disallow_entities` + `skip_external_dtd`, plus a pre-check that refuses any `<!DOCTYPE` / `<!ENTITY`. Documents over 8 MiB, and any trailing content after the root, are refused. The tree is binaries only.
    - `Folder`: Documents comes from the registry (`User Shell Folders\Personal`, %VARS% expanded, then `Shell Folders`, then `%USERPROFILE%\Documents`); app env `:pob_builds_dir` / gateway option `:builds_dir` override it. The list walks at most 3 folder levels and 20k entries, `.xml` only, newest first, max 500. Each entry's `<Build>` attrs come from the first 64 KiB by regex. `resolve/2` refuses `..`, `.`, empty segments, absolute paths, any `:` (drive letters, ADS), backslashes, NUL, more than 3 folders, and non-.xml names. It lstat-checks every component, so symlinks and junctions are refused (tested with a real junction). Files over 8 MiB are refused.
    - `Build`: Build attrs; main skill = the active SkillSet's `mainSocketGroup`-th Skill → its `mainActiveSkill`-th enabled non-support gem (null if unclear). Stages: points exclude class start, ascendancy start and ascendancy nodes; unknown ids count as points but have no name; sorted ascending; `added` = set difference with the previous stage. Item sets include tree jewels from the active spec's `<Sockets>` as slot `"Jewel <nodeId>"`. Notes: colour codes stripped, 20k cap.
    - `PobItem`: PoB item → game Ctrl+C text (CRLF). Handles the head up to `Implicits: N`, including variant-tagged base lines, `Selected Variant`, `Selected Alt Variant*`, `Selected Variant Group: g=v` and the `<Item variant>` attribute. `{range:r}` rolls are applied PoB-style. Tags become `(implicit)` / `(enchant)` / `(scourge)` / `(crafted)` / `(fractured)`, `//` comment lines are dropped, flags and influences go at the end, and `Item Class` is written only when it's certain.
    - `Source` behaviour (`tree_nodes/1`, `fetch_build_code/2`) with production `Source.Integrations` → `Quicksilver.Integrations.tree_nodes/0` / `fetch_build_code/1`.
  - Gateway: `Handlers.Build`, routes `build.list` / `build.load`, and envelope error codes `build_not_found`, `bad_build`, `unsupported_link`. Endpoint options `:build_source` and `:builds_dir`.
    - Lists and loads run in tasks. A load task has a 512 MiB `max_heap_size` (killed → `internal`).
    - A new `build.load` kills the previous load of that connection, and the superseded request gets no reply.
    - Link errors: `:unsupported_link` → `unsupported_link`; any other → `upstream_unavailable`. Tree data errors or exits → `tree_data: "missing"`.
  - `mix.exs`: `extra_applications: [:logger, :xmerl]`. `MIX_ENV=prod mix release` builds (27 MB) and includes `xmerl-2.1`; `bin\quicksilver.bat eval` decoded and parsed a document with it.
  - Item parser (`items/parser.ex`), one rule change: with no `Item Level` section, the first section is read as mods (not properties) if the item can have mods and the section looks like mods. PoB often doesn't know an item's level (2094 of 3088 items in the smoke test), and without this their mods were lost. All 157 items/pricing tests still pass.
  - Tests (44 new, all with synthetic data: fixture `backend/test/fixtures/builds/synthetic_build.xml`, `test/support/build_fixtures.ex`):
    - code: round trip, alphabet and whitespace, bad base64, gzip/plain/truncated zlib, a 64 MiB zlib bomb refused under a heap cap including shared binaries;
    - xml: entities, malformed input, billion laughs, XXE (file not read), the SAX options alone refuse entity declarations, 5000 distinct names add no atoms, the 8 MiB cap;
    - PoB items (rare gloves, unique with variants, relic/decimal ranges, jewel, flask, weapon, cluster jewel), each parsed by `Items.Parser`;
    - the build model;
    - folder: listing, depth, the 500 cap, 21 hostile ids, junction escape, the size cap;
    - gateway: list, saved/code/link loads, every error code, an entity bomb and a zlib bomb over the wire, bad_request, supersede.
  - `mix test`: 510 tests, 0 failures (2 e2e excluded). `mix format --check-formatted` clean; `--warnings-as-errors` compile clean.
  - Smoke test over the owner's 44 saved builds (read locally only; nothing copied):
    - all 44 listed with class and level, and all 44 loaded (slowest 226 ms);
    - 176 item sets and 3088 items (1372 rare, 1208 unique, 465 magic, 43 normal), all parsed;
    - no `{` tags or `(a-b)` ranges left in any item text;
    - 13 items parse with no mods. The one I checked was an affix-less flask; the other 12 weren't inspected;
    - 264 stages; the main skill is null for 1 build; 20 builds have notes;
    - all 44 `export_code`s decode back.
- Decisions:
  - xmerl's SAX parser rather than `xmerl_scan` (which creates an atom per element/attribute name: atom-table DoS) or a hand parser. Measured: 62 ms for the largest real file (766 KB), 0.6 s for 8 MB.
  - `name` is the file name for saved builds and `null` for code/link loads (PoB's XML has no build name).
  - Tree jewel slots are named `"Jewel <nodeId>"` (PoB's internal slot name).
- Problems / surprises:
  - PoB's item text is looser than its `Implicits:` format suggests: some files have variant-tagged base lines, "Requires Class X" lines, variant groups and `//` comment lines.
  - I ran a project-wide `mix format` once, while integrations may have been editing `build_links.ex` / `passive_tree.ex`. If those files changed, it was whitespace only.
- Handoffs:
  - **Scribe / PROTOCOL owner (doc clarifications, no wire change):** `build.result.name` may be `null` for `code`/`link`. A `build.load` superseded by a newer one on the same connection gets no reply. `build.list` `folder` is `""` for top-level builds. Tree jewel slots are `"Jewel <nodeId>"`.
  - **QA:** the synthetic PoB fixture could move to `shared/samples/pob/` if QA wants it shared (backend doesn't own `shared/`).
- Next step: an end-to-end check with the frontend's build page against the owner's real folder; with network on, check `tree_data: "ok"` once integrations' tree data is cached.

### 2026-12-12: New app icon and passive tree nav icon (owner request, via backend agent)
- Who: backend agent, at the owner's request (asset copy only, no code)
- Goal: bring in the Gemini-made icon set the owner downloaded: the missing passive tree nav icon, and switch the app icon to the new flat design.
- Done:
  - Added `frontend/resources/nav/nav-tree.png` (256 px) and `frontend/resources/icons/sizes/nav-tree_{16..256}.png`. The rest of that set was already in the repo, byte-identical.
  - Replaced `frontend/resources/icons/quicksilver_{16,24,32,48,64,128,256}.png` and `quicksilver.ico` with the new flat design (clearer at 16–32 px, matches `app-logo.png`).
  - Added a warning at the top of `make_icons.ps1`: `quicksilver.svg` still describes the old textured icon.
  - Deleted the owner's download folder afterwards, as asked.
- Decisions: owner chose the new icon on my recommendation (legibility at taskbar size, consistency with `app-logo.png`).
- Problems / surprises: the new icon has no SVG source.
- Handoffs: **Frontend:** `quicksilver.svg` no longer matches the shipped PNG/ICO. Either redraw it to the new design or document the PNGs/ICO as the source (`frontend/CLAUDE.md` "App icon" still says to regenerate from the SVG). Not built or checked in the app yet.
- Next step: frontend rebuild (and installer rebuild) to pick up the new icon.

### 2026-12-12: Handoff: hide the menu bar (owner request, written by backend agent)
- Who: backend agent, recording an owner decision for the frontend lane (no code changed)
- Goal: the owner finds the static File / Help menu bar awkward and approved this design.
- Done: design agreed with the owner; nothing implemented.
- Decisions (owner-approved):
  1. **No menu bar by default.** Move its items to pop-up menus on the nav rail's bottom buttons, opening beside the button:
     - **Help** (`navHelp`): "How to use Quicksilver", separator, "About Quicksilver", "About Qt".
     - **Settings** (`navSettings`): "Open settings folder", "Open log folder", separator, "Exit".
  2. **Alt reveals it.** Pressing and releasing Alt alone (no other key in between) while the command center has focus shows the menu bar with File active. It hides again when the menu closes, an action is picked, Esc is pressed, or the window loses focus. Window-local only: nothing registered with the OS, so Alt in the game is unaffected (check against `GameInput`, which never registers Alt).
- Problems / surprises:
  - `command_center_window.cpp:344` binds Exit to `QKeySequence::Quit`. That standard key has no binding on Windows, so Ctrl+Q probably does nothing today. Use an explicit `QKeySequence(Qt::CTRL | Qt::Key_Q)` added to the window (`addAction`), so it keeps working while the bar is hidden.
  - Menu actions on a hidden `QMenuBar` don't fire their shortcuts; keep any shortcut on window-level actions.
- Handoffs: **Frontend:** implement 1 and 2 with tests (rail menus list the right actions and trigger the same slots; bar hidden at start; lone Alt press+release shows it, Alt as part of a chord (Alt+Tab, Alt+F4) does not; hides on close / focus loss; Ctrl+Q quits with the bar hidden; minimum window size and `tst_text_size` still fine). Update `frontend/CLAUDE.md` (menus line under client.ini / Help) and the How to use text if it mentions File or Help menus. New UI iteration, so bump the minor version in `VERSION` (currently 0.3.0 → 0.4.0) unless it ships together with the 0.3.0 nav rail change, in which case keep 0.3.0.
- Next step: frontend agent picks it up.

### 2026-12-12: Build page, Passive tree (WIP), nav icon pack (frontend, 0.3.0)
- Who: frontend agent
- Goal: the coordinator's Build page against PROTOCOL "Builds: Path of Building" (developed with fake_backend.h while the backend is built in parallel), a Passive tree work-in-progress page, and wiring the owner's icon pack. Still **0.3.0** (same iteration, no bump).
- Done:
  - New files:
    - `core/build_data`: structs, lenient parsing, all wording, paste classification and the PoB exe lookup.
    - `core/build_controller`: the list and load flows. It also prices items with plain `price.request {text, mode:"auto"}`, one request in flight with a queue behind it. It never uses the overlay, CaptureController or the game.
    - `ui/build_panel`: BuildPanel and PassiveTreeWipPage.
  - Pages are now Dashboard, Price checks, Map profit, Build, Passive tree, Shortcuts, Backend log, with Ctrl+1…9. So Build is **Ctrl+4**, not Ctrl+6 as first asked, because it sits fourth.
  - The Build page covers:
    - saved builds labelled by folder, with Refresh
    - paste a code or link, plus an empty state when PoB's folder is missing
    - a plain message for every error code
    - the header, with Open in Path of Building (exe, no arguments) and Copy PoB code
    - stages, with a highlighted "New in this stage" group, and a points-only note when tree data is missing
    - item sets and a gear table with rarity colours and Price / Price all / Trade site
    - collapsible notes
    - All build strings are plain text.
  - Icon pack:
    - All 10 nav icons are compiled in through the existing glob, plus `nav-tree.png`, which appeared later. They render crisply at 100% and 150%.
    - Measured: about 14% padding and strokes of roughly 1 px at 24 px. They look fine, though slightly light at 100%.
    - The `state-*.png` status icons were tried and dropped. Their glyphs are wide and flat (about 4 px tall at 16 px, strokes under 1 px), so they were unreadable in the connection strip. The status marks stay painted dots.
    - The app/window icon is unchanged, and `sizes/`, the logo variants and `empty-no-data.png` are not wired.
  - Nav focus ring now shows only for keyboard focus.
  - Fixed a test flake in tst_map_profit (about 1 run in 3). QSettings' atomic save on Windows sometimes fails on quick successive writes. `MapProfitStore::save` now retries twice (40 / 80 ms) before reporting an error; a read-only file still fails at once. 0/40 failures after the fix.
  - Tests: new `tst_build` covers parsing and wording, PoB lookup order, rarity contrast, list / refresh / no folder, load from saved / code / link, an abandoned earlier load, each error, not connected, stages and "new in stage", tree data missing, item sets, single price with pending / result / trade link / unsafe link, an error, sequential Price all, a new build dropping pricing, the PoB exe found / not found, copy, page order, Ctrl+N, and the WIP page. `tst_nav_rail` gained checks for the shipped icons and the status marks.
  - `ctest -LE native`: 24/24. The owner's running `Quicksilver.exe` locked `frontenduild`, so the last runs used `QS_BUILD_DIR=build-agent`.
  - Snapshots are in the session scratchpad `ux_build\` and `ux_sidebar\with-icons-*`.
- Decisions:
  - Build shows the final (largest) stage first.
  - Pricing is only ever started by a click: Price, or Price all, which queues the set's items.
  - The Trade site button opens only a safeTradeUrl-checked link.
- Problems / surprises:
  - One ctest run had tst_backend_e2e fail at 30 s, probably while the backend was mid-change. It passes on its own and in later full runs.
  - The heredoc `
` trap struck once more; it was caught by the build.
- Handoffs:
  - backend: the client sends exactly the payloads in PROTOCOL `build.list` / `build.load` and expects `build.list.result` / `build.result`.
  - owner: the state icons need a taller, bolder glyph to be usable at 16 px.
- Next step: an end-to-end check against the real backend once `build.*` lands.

### 2026-12-12: Handoff: currency icon hover magnifier (owner request, written by backend agent)
- Who: backend agent, recording an owner QOL request for the frontend lane (no code changed)
- Goal: hovering a currency icon shows an enlarged copy; moving off the icon hides it. Also helps the UX audit's "chaos and divine icons can't be told apart at table size".
- Done: nothing implemented. Checked the icon cache: the backend's PNGs are 48 × 48 px (e.g. `%LOCALAPPDATA%\Quicksilver\icons\chaos.png`), shown at font height (~20 px).
- Decisions (proposed, owner asked for the behaviour; details are frontend's call):
  - A small frameless `Qt::ToolTip`-type popup (never takes focus or activates) showing the icon at its **native 48 × 48 px, never upscaled** (owner decision: anything bigger only blurs it). Draw it 1:1 in device pixels: a pixmap with `setDevicePixelRatio(widget dpr)`, so at 150 % Windows scaling it is 48 physical px (32 logical), not stretched to 72. If a future source is larger, scale down to 48, never up. Show the currency's name under it (e.g. "Divine Orb"), from the same keys `CurrencyIcons` matched.
  - Appears when the mouse is over the **icon itself** (not the whole cell or label), after a short delay (~150 ms) so sweeping across a table doesn't flash popups. Placed beside the icon and kept on screen (`overlay_geometry::placePanel` logic). Hides as soon as the mouse leaves the icon's rect, and also on scroll, tab switch, window deactivation and Esc.
  - Where: every view that draws currency icons in the command center. `CurrencyItemDelegate` (rates table, price history) records the rects it painted icons into, per index, for hit-testing in a viewport event filter. `setCurrencyText` labels (map profit, rates meta line) can hit-test with `label` document `documentLayout()->imageAt(pos)`. Suppress the normal cell tooltip while the magnifier is up (the history Estimate column has one).
  - **Not in the in-game overlay** for now: the overlay never takes focus and hides on a click outside, and a second popup over the game adds risk for little gain. Revisit if the owner wants it.
- Handoffs: **Frontend:** implement with tests (icon rect hit → popup after delay; popup pixmap is exactly 48 × 48 device px at dpr 1, 1.5 and 2; off-icon in the same cell → none; leave → hidden; scroll / deactivate → hidden; no popup when the icon is missing (text fallback); popup never active window; name caption). Update `frontend/CLAUDE.md` (currency icons section). New feature, so bump the minor version in `VERSION` unless it ships in the same release as other 0.x.0 frontend work.
- Next step: frontend agent picks it up (together with the menu bar handoff above).

### 2026-12-12: Hidden menu bar, icon magnifier, new app icon (frontend, 0.4.0)
- Who: frontend agent
- Goal: the three owner-approved handoffs above (hide the menu bar; currency icon hover magnifier; new app icon). **VERSION 0.3.0 → 0.4.0** (new UI iteration).
- Done:
  - **Menus:**
    - No menu bar at start. The rail's Help button opens How to use / About Quicksilver / About Qt; Settings opens Open settings folder / Open log folder / Exit. Each menu pops up beside its button, and the actions are shared with the hidden bar.
    - A lone Alt press + release (window-local Qt key events only, nothing registered with the OS) shows the bar with File open. Alt chords don't count. It hides on close, Esc and focus loss.
    - Ctrl+Q is a window-level action (it never worked before: `QKeySequence::Quit` is unbound on Windows).
    - Text that named the File / Help menus now names the sidebar buttons: How to use, the Getting started card, the "Hotkey unavailable" message, the About text and the Hide button tooltip.
    - New `tst_menus`.
  - **Magnifier:**
    - New `ui/icon_magnifier`, installed by `attachCurrencyIcons`, so it covers all command-center tables with icons (rates, price checks, map profit sessions, build gear).
    - The delegate records icon rects; CurrencyIcons gained `nameFor`.
    - The popup shows the icon at native size, ≤ 48 device px and never upscaled, at the screen's dpr, with the currency name. It appears after 150 ms over the icon only and hides on leave / scroll / wheel / click / page switch / deactivate / Esc. Cell tooltips are held back over icons.
    - Not in the overlay, and not on labels (setCurrencyText): only tables.
    - New `tst_icon_magnifier`.
  - **App icon:** rebuilt with the new PNG/ICO, which look right at 16 and 32 px on dark and light. `frontend/CLAUDE.md` "App icon" now names the PNGs / ICO as the source, with the SVG and `make_icons.ps1` marked historical.
  - `ctest -LE native`: 26/26. Built in `frontenduild-agent` because the owner's `Quicksilver.exe` (from `frontenduild`) was running.
  - Snapshots are in the session scratchpad `ux_menus\`.
- Decisions: the magnifier sits to the right of the icon (it covers the start of the name, which its caption repeats). The status dots stay (see 0.3.0 entry).
- Problems / surprises:
  - Two test-only issues:
    - Qt drops a synthetic mouse move to the cursor's current position, so the tests nudge first.
    - A view that is its own window needs deactivation handled on the view itself.
  - With the real Windows platform the snapshot helper's test window may not get activation, so the helper forces it for the magnifier shot.
- Handoffs: none.
- Next step: the owner tries Alt, the rail menus and the magnifier in the real app; installer rebuild for the new icon.

### 2026-12-13: Release 0.4.0 published (backend agent, owner request)
- Who: backend agent, at the owner's request
- Goal: build, verify and publish the 0.4.0 release (all work since 0.1.0).
- Done:
  - Backend `mix test` 510/510 on the full tree. `installer\build_installer.bat` built `dist\Quicksilver-Setup.exe` (0.4.0, 41.5 MB; SHA-256 `955b77a3506bfc0217ffe913e2f09f46b847bd5d1a164c834bd4f332b5248584`). The staged backend passed a smoke test: token → READY + `welcome`; wrong token → `unauthorized`; no/empty token, even with `QUICKSILVER_ALLOW_NO_TOKEN=1` → exit 1.
  - The owner installed it and confirmed the app works, including real price checks.
  - Branch `release/0.4.0` with five commits by area (versioning/installer, integrations, backend, frontend, docs). Fast-forwarded into `main`, tagged `v0.4.0`, pushed. GitHub release "Quicksilver 0.4.0" with `Quicksilver-Setup.exe` and `.sha256`; notes are the CHANGELOG 0.2.0–0.4.0 sections plus a SmartScreen note. GitHub's asset digest matches the local SHA-256.
  - Before committing: the owner's Windows username was redacted from `docs/SECURITY_REVIEW.md` row #8.
  - Decisions D51–D55 added to the owner's course decision log.
- Decisions: first public release is 0.4.0 (0.2.0/0.3.0 never released separately).
- Problems / surprises: `gh` was installed but not on Git Bash's PATH (`C:\Program Files\GitHub CLI\gh.exe`).
- Handoffs: **QA:** TP-LAUNCH-004 in `docs/TEST_PLAN.md` still describes the old no-token behaviour.
- Next step: the final portfolio card (PLAN "Dec 7–13"). This entry is uncommitted.

### 2026-12-13: Read-only price-check row on the Shortcuts tab (frontend, 0.4.1)
- Who: frontend agent
- Goal: owner request: show the price-check key on the Shortcuts tab. **VERSION 0.4.0 → 0.4.1** (owner's choice).
- Done:
  - `ShortcutsPanel` has a fixed one-row "Price check" table above the chat shortcuts. It shows the configured key (`store->priceHotkey()`, from client.ini as before, normally Ctrl+D) and "Price-checks the item under the cursor". The cells can't be edited or selected, the table takes no focus, its height is exactly the header plus one row, and the Key column lines up with the chat table.
  - The chat-shortcut clash check against the price-check key is unchanged (`chat::check`).
  - Test `tst_chat_shortcuts::panel_priceCheckRow_showsConfiguredKey_readOnly`: a client.ini with `Alt+F2` shows Alt+F2; the row sits above the chat table; no edit, selection, focus or editor (even on a double-click); a chat shortcut using the price-check key is refused and nothing is saved; client.ini is not written.
  - `ctest -LE native`: 26/26 passed. Built in `frontend\build` (the running Quicksilver.exe was the installed copy in Program Files, so the build folder wasn't locked).
  - Snapshots, from a scratchpad helper (not in the repo): `ux_shortcuts\shortcuts-tab.png` and `shortcuts-panel.png`.
- Decisions: the owner changed the plan mid-task: the key is **not** editable in the app. A first version with a key-capture field, Reset to Ctrl+D, a client.ini save and live re-registration was written and then removed completely, before any commit. How client.ini is read and the help text about the key are unchanged.
- Problems / surprises: none.
- Handoffs: none.
- Next step: none for this item.

### 2026-12-13: Auto-updater, gateway side (`update.check` / `update.status`) (backend)
- Who: backend agent
- Goal: owner request: the gateway half of the auto-updater per PROTOCOL "Updates (added 2026-12-13 ...)". No VERSION bump and no commit (the caller bumps/commits with the integrations and frontend work).
- Done:
  - New `Quicksilver.Gateway.UpdateSource` behaviour (`check/2`, `status/1`, `subscribe/1`) and the production `UpdateSource.Integrations` (forwards to `Quicksilver.Integrations.Updates.check/1` / `status/0`, subscribes to the updater's PubSub topic). Gateway option `:update_source` (endpoint `gateway_opts`), so tests use a stub.
  - New handler `Gateway.Handlers.Update`: `update.check {enabled}` (boolean required, else `bad_request`) subscribes the connection, then in a task calls `check/2` + `status/1` → `update.status` echoing the id. Every later status broadcast → `update.status` push, id `null`; nothing before the first valid `update.check`. Broadcasts during an in-flight check are held (newest only) and sent after the reply unless identical to it. A crashed/missing updater → `internal`, subscription kept.
  - `Update.payload/1` emits exactly PROTOCOL's nine keys (`null` when absent, atoms → strings, `DateTime` `checked_at` → ISO 8601 UTC seconds, unknown keys dropped).
  - Routes: `update.check` → Update; `{Quicksilver.Integrations, :update_status, _}` → Update (before the Dashboard catch-all).
  - Tests: `test/quicksilver/gateway/update_test.exs` (reply + exact payload, `enabled: false`, four bad payloads, no push before check / after a bad check, pushes with id null, no double pushes, held-push ordering and de-dup, crashing updater, `payload/1`). `socket_test` routed-types list gains `update.check`. `mix format --check-formatted` clean on my files.
- Decisions: the check runs in a task (the updater may be busy); the reply is the status read after `check/1`, not `check/1`'s return value.
- Problems / surprises: `Quicksilver.Integrations.Updates` was written in parallel; I coded against the agreed interface with a stub, then checked its moduledoc. They match: topic `:updates`, message `{Quicksilver.Integrations, :update_status, status}`, atom keys with string values, all nine keys. `check/1` also returns the status; the handler ignores that and reads `status/0`. Full `mix test`: 523 tests, 0 failures.
- Handoffs: **Integrations:** when I checked, `Updates` was not yet started in `Integrations.Supervisor`. Without it, `update.check` answers `internal`.
- Next step: frontend sends `update.check` after `welcome` and handles `update.status`.

### 2026-12-13: In-app updates, client side (frontend, for 0.5.0)
- Who: frontend agent
- Goal: owner feature: the backend checks GitHub and downloads and verifies the installer; the client asks before installing and never installs by itself (PROTOCOL "Updates"). The coordinator bumps VERSION to 0.5.0; this session didn't touch it.
- Done:
  - `core/updates`:
    - Status parsing; the release URL check (only `https://github.com/dxu13UW/Quicksilver/releases/…`).
    - `verifyInstaller`: the canonical path must be directly inside `%LOCALAPPDATA%\Quicksilver\updates`, end in `.exe`, and its SHA-256 must match.
    - `UpdateController`:
      - Sends `update.check {enabled}` after each welcome, with `[updates] check` from client.ini (default true; `ClientConfig::load` now writes `check=true` when it's missing).
      - Handles `update.status` replies and pushes, Check now, Later, and `install()` through an injected launcher.
  - `platform/installer_launch` (Win32 + stub): `ShellExecuteExW`. `ERROR_CANCELLED` (UAC declined) → "Update cancelled", and Quicksilver keeps running.
  - `ui/update_banner`:
    - A slim banner above the connection card.
      - Ready: What's new · Restart and update · Later.
      - Available with a download error: Open download page · Later.
    - A 10 s note line for Check-for-updates-now results.
    - A non-modal What's new dialog: plain-text notes, and a release-page button only when the URL is safe.
    - Nothing in the overlay.
  - "Check for updates now" is in the rail Help menu and in the hidden menu bar's Help menu.
  - How to use / Getting started has a new step 6.
  - "Restart and update": re-verify, launch `/SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS`, then a queued `QApplication::quit`, so the backend is shut down normally and the instance lock is released.
  - Tests:
    - New `tst_updates` (14 tests). The launcher is always injected, so no test starts anything.
    - `tst_menus` and `tst_dashboard_widgets` were updated for the new menu item and the extra request.
  - `ctest -LE native`: 27/27 passed, built in `frontend\build`. The running Quicksilver.exe was the installed copy, so the build folder wasn't locked.
  - Snapshots, from the scratchpad helper: `ux_update\banner-ready.png`, `whats-new.png`, `banner-install-refused.png`, `banner-available-download-page.png`, `help-menu.png`.
- Decisions:
  - `ShellExecuteExW` instead of `QProcess::startDetached`: the installer requires admin (Inno `PrivilegesRequired=admin`). CreateProcess, and so QProcess, fails with `ERROR_ELEVATION_REQUIRED` for such an exe; only ShellExecute shows the UAC prompt and reports a declined prompt as `ERROR_CANCELLED`.
  - The installer must be directly in the updates folder; subfolders are refused.
  - "Later" also appears on the "available" banner, so it can be dismissed.
  - Later is kept in memory only: the banner comes back on the next launch or with a newer version.
- Problems / surprises:
  - The banner's position check needs a shown window.
  - `tst_dashboard_widgets` counted every request, so it now includes the welcome's `update.check`.
- Handoffs:
  - Backend: the client sends `update.check` on every welcome, including after a reconnect. An older backend answers `unknown_type`, which only shows a note after a manual check.
  - Installer: the in-app path relies on `/CLOSEAPPLICATIONS` plus the existing `WizardSilent` relaunch line. The hash is checked again just before launch, but a same-user process could still swap the file between that check and the launch; Windows' UAC prompt names the file.
- Next step: an end-to-end try with the real backend once its side lands (a published release with `Quicksilver-Setup.exe` + `.sha256`).

### 2026-12-13: Auto-updater, update checker (integrations)
- Who: integrations agent
- Goal: owner request: `Quicksilver.Integrations.Updates` checks GitHub Releases hourly, downloads the newer installer in the background and verifies it (PROTOCOL "Updates"). No VERSION bump, no commit (coordinator).
- Done:
  - `Quicksilver.Integrations.Updates`, the last child of `Integrations.Supervisor`. It stays idle until the first `check(true)`. API: `check/1` (returns the status), `status/0`. It pushes `{Quicksilver.Integrations, :update_status, status}` on PubSub topic `:updates` at every change. The status uses atom keys and string values and always has all nine PROTOCOL keys.
  - `HTTP`:
    - new `get_stream/4` (chunks go to a callback, `accept-encoding: identity`);
    - `:redirect_hosts` / `:redirect_bucket` (follows https redirects to listed hosts only, max 3);
    - `:on_response` hook (used to read GitHub's `x-ratelimit-*` headers);
    - `get_json` takes `:accept`.
    - `HTTP.MintAdapter.stream/6` is a new optional adapter callback.
  - `Urls`: release/asset URLs and the asset host list. `Config.updates_dir/0`: `:updates_dir` / `QUICKSILVER_UPDATES_DIR`, under temp in tests. `PubSub` documents the `:updates` topic.
  - Tests:
    - `updates_test.exs` (32 tests): newer/equal/older/garbage tags, missing asset, bad release URL, bad `.sha256`, hash mismatch, too large (listed size and over the stream cap), foreign and plain-http redirects, TLS refusal remembered, disabled, the once-a-minute limit, interval, cleanup, already-downloaded and tampered files, offline/404, GitHub rate-limit reset, mid-download failure.
    - `http_stream_test.exs` (4 tests): the real Mint adapter against a local TCP server.
    - Recorded fixture `github_release_latest.json`.
    - `integrations_test` now lists Updates and asserts it is idle.
  - Full `mix test`: 559 tests, 0 failures (3 runs). `mix format --check-formatted` is clean.
  - DATA_SOURCES.md: new source row, "Implementation (update checker)", two cache rows, behaviour log.
- Decisions:
  - The download goes through the API asset endpoint (`/releases/assets/{id}`, built from the integer id) rather than `browser_download_url`, so only api.github.com plus the redirect host are contacted (PROTOCOL).
  - Hourly background checks don't broadcast `checking`; only client-requested checks do.
  - A download that is merely impossible (tls/offline/rate_limited, disk error) stays `available` with `download_error`. `hash_mismatch`, `too_large` and `bad_release` are `failed`.
- Problems / surprises:
  - **OTP 27.2 (ssl 11.2.6) rejects `release-assets.githubusercontent.com`** (`key_usage_mismatch`, the same Let's Encrypt bug as before). Both the API asset endpoint and `browser_download_url` redirect there. No working route exists, so today every update ends as `available` + `download_error: "tls"` (verified live against v0.4.0). The verified download only works after an OTP upgrade.
  - GitHub's release JSON has a per-asset `digest` (`sha256:...`) field.
  - I ran `mix format` once without paths, while the backend agent's gateway files were in progress. It may have reformatted `gateway/endpoint.ex`, `routes.ex` or `handlers/update.ex` (formatting only).
- Handoffs:
  - Docs/backend: PROTOCOL's `download_error` list has no value for a disk error (mapped to `offline`). PROTOCOL says "checked about 1 minute after start"; in practice the first check is the client's `update.check` after `welcome`.
  - Coordinator: a newer OTP 27 patch is needed for in-app downloads. Re-test with `mix run --no-start` and a scratch dir after upgrading.
- Next step: upgrade OTP / ERTS in the release, then re-verify the download path end to end.

### 2026-12-13: Flaky EndpointTest port tests fixed (backend)
- Who: backend agent, at the coordinator's request
- Goal: make the two port tests from security fix #7 deterministic (they failed 2 of 3 full runs). No VERSION bump (test-only), no commit.
- Done:
  - Cause: `assert_port_taken/1` expected `{:error, :eaddrinuse}`. Winsock sometimes refuses a bind that collides with an `SO_EXCLUSIVEADDRUSE` owner with **WSAEACCES** (`:eacces`), not WSAEADDRINUSE. Reproduced: `right: {:error, :eacces}` in "a fixed port works and can't be bound twice".
  - The helper now accepts either refusal, but still fails on any successful bind. It also checks a plain bind without `reuseaddr`, which strengthens the test.
  - The module is now `async: false`. The fixed-port test frees a probe port and binds it again, and with concurrent async tests the OS could hand that port to another test first.
  - Full `mix test` 5×: endpoint tests passed every time (559 tests). `endpoint_test.exs --repeat-until-failure 30`: no failures.
- Problems / surprises: one of the 5 runs failed elsewhere: `Integrations.HTTPStreamTest` "a 2xx body arrives in chunks" (`n > 1`, got 1). Its server's 5 ms pauses don't guarantee separate TCP reads under load, so the client can read the whole body in one recv.
- Handoffs: **Integrations:** make that chunk test deterministic, e.g. have the server wait for an ack per chunk or check chunking another way.
- Next step: none.

### 2026-12-13: Auto-updater, installer download through Windows curl (integrations)
- Who: integrations agent
- Goal: owner decision. Download the `.sha256` and the installer with Windows' built-in `curl.exe` (Schannel), because OTP 27.2 refuses `release-assets.githubusercontent.com`. Everything else stays in Mint. Also fix the flaky stream test. No VERSION bump, no commit.
- Done:
  - `HTTP.get_redirect/2` makes one Mint request that must answer a redirect and does not follow it. The `location` must be https on port 443, exactly an allowed host, with no user info, printable ASCII and no quotes or backslashes, and is returned byte-exact.
  - `HTTP.with_slot/2` holds a rate-limiter slot for a transfer made by another program. `:redirect_hosts` now shares the same location check.
  - New `HTTP.Download` behaviour, with two implementations:
    - `HTTP.Curl` (production): `%SystemRoot%\System32\curl.exe` by absolute path, argument list, no shell, `-q`, `--proto =https --tlsv1.2 --max-redirs 0 -f -sS --max-filesize --max-time 600`, the project User-Agent, `-w` with the status code. Any status other than 200 fails; exit codes map to update errors; the file is deleted on failure; a missing exe means `tls`.
    - `HTTP.Download.Mint` (tests).
    - Config key `:update_downloader`; `Updates` option `:downloader`.
  - `Updates`: per asset, Mint resolves the redirect, then the downloader fetches that exact URL. The `.part` / `.sha256.part` file is hashed and its size checked, then the existing verify/rename/cleanup steps run.
  - **Live proof:** real v0.4.0, running version set to 0.3.0, scratch folder. `checking` → `available` → `ready` in about 6 s, 41,540,598 bytes, SHA-256 955b77a3…5248584 (also matched by `sha256sum`). The scratch copy is deleted.
  - Flaky `HTTPStreamTest`: the local server now writes each body chunk only after the callback acks the previous one, and the test asserts at least 10 callback calls (it was `> 1`).
  - New tests: asset endpoint answering 200 instead of a redirect; a redirect from the asset host (not followed); curl.exe missing (tls fallback, asset host never contacted); curl arguments; exit-code mapping. 565 tests. My files pass `mix format --check-formatted`.
  - DATA_SOURCES.md: curl section, live verification, updated rows.
- Decisions: always curl for asset bytes, with no Mint attempt first. On this OTP Mint always fails the handshake, which would cost a refused handshake and an extra API request for every download. Mint streaming stays as the test downloader, and would be one config line to switch back once OTP is fixed.
- Problems / surprises: full-suite flakes in other lanes, about 1 run in 5, none involving updater code. `Builds.XmlTest` "element names don't create atoms" measures VM-wide atom growth, so any async test creating atoms at the same time can push it past 1000; the integrations tests (mine included) name their processes with fresh atoms. Earlier I also saw `Pricing.CorePrioritiesTest` "loads without warnings" (`capture_log` picks up `pricing:` lines from other tests) and once an `IconsTest` 2 s timing wait.
- Handoffs: Builds and pricing owners: consider making those two tests `async: false`, or measuring atoms or logs per process only.
- Next step: coordinator bumps VERSION and commits. PROTOCOL wording is with the coordinator.

### 2026-12-13: New README screenshots for 0.5.0 (frontend)
- Who: frontend agent
- Goal: replace the 0.1 screenshots (tab bar, File/Help bar) with the current 0.5.0 command center.
- Done:
  - `docs/images/`: `dashboard.png`, `price-checks.png`, `build.png`, `map-profit.png`, `shortcuts.png`, `sidebar-expanded.png`. All are 1100×800, dpr 1, dark, real fonts (Windows platform, `QWidget::grab` of the window only), 45–75 KB each. `command-center.png` was deleted (`git rm`, staged, not committed). README.md was not touched.
  - Real data: the dev backend (`mix run`) was started once with the icons, tree and updates folders moved to the scratchpad. Its leagues, `rates.update` (poe.ninja, Covens) and `health` were captured over the local socket and replayed through `fake_backend.h`, which now has a `serverVersion` field (default "9.9.9"; "0.5.0" for these shots).
  - No `icons.update` is sent, so there are no currency icons or other GGG art. No update banner (updates off in the temp client.ini). Getting started is hidden.
  - `ctest -LE native` 27/27 after the `fake_backend.h` change.
- Faked or staged:
  - Health `uptime_s` is set to 6120 (captured at 11 s), and the cache ages are recomputed to match "last success" at replay time.
  - The price-check entries are made-up results modelled on the old picture.
  - The Estimate column is narrowed to 170 px so item names fit.
  - The map-profit sessions are three typed-in sessions.
  - The demo build is the Hexblast Mines test build, shown as if from a saved-builds folder `C:\PoB\Builds`.
  - The gear prices are fake replies.
  - The Shortcuts "Saved in" line shows `%APPDATA%\Quicksilver\client.ini` instead of a real path.
- Problems / surprises: the first Shortcuts render printed the temp folder's real path (with the account name) in "Saved in"; fixed before copying.
- Handoffs: none (the coordinator updates README.md).
- Next step: none.

### 2026-12-14: Demo video for Artifact 5
- Who: me (coordinator) with the owner
- Goal: a ~90 s demo video for the course, due 2026-12-16.
- Done:
  - `demo/quicksilver-demo-final.mp4` (1:19, 1920×1080, 60 fps, H.264/AAC, 38 MB). Edited with ffmpeg from the owner's own in-game recording (OBS) and a separate voice-over.
  - Edits: cut the Alt+Tab switcher flashes (they showed other windows) and walking; sped up slow parts (typing map-profit values, the Build page); re-timed the Dashboard and Shortcuts parts so each shows while it is narrated.
  - Voice: long pauses inside sentences shortened, one stuttered word removed, light noise reduction and loudness normalisation; game sound kept underneath.
  - YouTube-style captions burned in (white text on a translucent box), following the owner's script.
  - The owner's build names (Saved builds box, Build page heading, the open saved-builds list) are blurred.
- Decisions: MAKE_DEMO.md's scripted, game-free video was dropped (owner: a demo without the game running defeats the purpose); the owner recorded the game, Claude only edited the recording.
- Problems / surprises: the raw recording was deleted after the first cut, so later edits worked from the cut. Stutters were found from a whisper.cpp transcript plus a loudness map, not by listening.
- Handoffs: none.
- Next step: owner submits the video by 2026-12-16.

### 2026-12-14: Release 0.5.1 (updater test)
- Who: me (coordinator)
- Goal: a real release newer than 0.5.0, so the owner's installed 0.5.0 can prove the whole update flow (check → background download → SHA-256 → banner → UAC install → relaunch).
- Done: VERSION 0.5.0 → **0.5.1** (patch); CHANGELOG entry; installer rebuilt; GitHub release v0.5.1 with `Quicksilver-Setup.exe` and `Quicksilver-Setup.exe.sha256`.
- Decisions: no code changes in 0.5.1; the changelog says it is a test release.
- Problems / surprises: none yet.
- Handoffs: none.
- Next step: the owner runs Help → Check for updates now in the installed 0.5.0 and clicks Restart and update; check the backend log for "Quicksilver 0.5.1 listening".

### 2026-12-14: Release 0.5.2 (fix the 0.5.1 build)
- Who: me (coordinator)
- Goal: the owner's update to 0.5.1 worked end to end (download, hash, UAC, silent install, relaunch), but the window said "Backend 0.5.0 · Client 0.5.1" and the "0.5.1 is ready to install" banner stayed.
- Cause: Mix doesn't recompile when only the repo-root VERSION changes, so `_build/prod` kept `quicksilver.app` at vsn 0.5.0. The 0.5.1 release was named 0.5.1 but shipped `lib/quicksilver-0.5.0`; the backend reported 0.5.0 and its update check kept offering 0.5.1.
- Done: `installer/build_installer.bat` runs `mix clean` (this app only) before `mix release` and fails unless `lib/quicksilver-<VERSION>/ebin/quicksilver.app` is staged. VERSION → **0.5.2** (patch); CHANGELOG; release v0.5.2; the 0.5.1 release notes say it is superseded.
- Next step: the owner's installed copy updates to 0.5.2 and shows Backend 0.5.2 · Client 0.5.2 with no banner.
