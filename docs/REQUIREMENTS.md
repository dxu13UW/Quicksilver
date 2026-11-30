# Requirements (draft v0.1)

Defines **what "done" means** for Quicksilver. Each requirement has an ID, a priority, the PLAN item that delivers it, and a pass/fail check.
- QA tests against these IDs, and `docs/TEST_PLAN.md` refers to them.
- This file covers *what*, not *how*. Design lives in ARCHITECTURE.md, message formats in PROTOCOL.md, external APIs in DATA_SOURCES.md, and game rules in COMPLIANCE.md. Point to those files; don't repeat them here.
- **Change rule:** when you change a requirement, edit it here, note it in LOG.md, and update the affected PLAN item.

**Priority key**
- **M** = Must, for v0.1 at show and tell (Dec 7)
- **S** = Should, for v0.2 by final submission (Dec 13)
- **C** = Could, stretch

Numbers marked *(target)* are first guesses. Confirm or adjust them once something runs.

---

## 1. Scope

**In scope**
- Path of Exile 1 on Windows 10/11 x64, PC realm, Steam or standalone client.
- Features, in priority order: dashboard → price check → stash trade overlay → session summary.

**Out of scope for v0.1 and v0.2**
- Path of Exile 2, and console realms.
- macOS and Linux clients.
- Exclusive fullscreen mode (it would need injection, which COMPLIANCE.md forbids).
- Reading the user's stash through the OAuth API (stretch only).
- Any automation beyond one game action per user keypress.
- Accounts, a cloud backend, telemetry or analytics.

**Assumptions**
- The game runs in Windowed Fullscreen or Windowed mode.
- The user has an internet connection. Without one, the app falls back to cached data (see NFR-REL-3).

---

## 2. Functional requirements

### 2.1 Connection and lifecycle (CON)
| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| CON-1 | M | The client starts the backend on launch and stops it on exit. No backend process is left running. | After closing the client, Task Manager shows no backend process. | B1, F1 |
| CON-2 | M | The client and backend complete the `hello`/`welcome` handshake from PROTOCOL.md, including a `protocol_version` check. | With mismatched versions, the client shows a clear "version mismatch" message instead of failing silently. | B1, F1 |
| CON-3 | M | The backend pushes `health` every 5 s *(target)*. It covers each external source's status, cache age and rate-limit state. | The health panel updates without any user action. | B2 |
| CON-4 | M | If the backend crashes or restarts, the client shows "disconnected" and reconnects on its own. | Kill the backend process: the client shows disconnected and is reconnected within 5 s of the restart. | F1 |

### 2.2 Command center dashboard (DASH)
| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| DASH-1 | M | Show a table of currency rates in chaos and divine, with the time of the last update. | The table matches poe.ninja to within one refresh cycle. | I1, F2 |
| DASH-2 | M | A league selector lists current PC leagues. The selection is saved and restored on the next launch. | Choose a league, restart the app, and the same league is selected. Changing the league reloads the rates. | I2, F2 |
| DASH-3 | M | A backend health panel shows each source as OK, degraded or down, with cache ages. | Unplug the network: the sources turn degraded or down within one health cycle. | B2, F2 |
| DASH-4 | S | Show a history of recent price checks: item, estimate and time. | After 3 price checks, all 3 appear, newest first. | F5 |

### 2.3 Item price check (PC)
| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| PC-1 | M | A global hotkey sends exactly **one** Ctrl+C to the game, then reads the clipboard. The key must not clash with the game's default bindings. It is set in a config file (a settings screen is stretch). | QA confirms one keypress produces one Ctrl+C (COMPLIANCE.md). The hotkey works while the game has focus. | F4 |
| PC-2 | M | The parser extracts item class, rarity, name, base type, item level, sockets/links, corruption, influences, and implicit, explicit, crafted and fractured mods. | 100% of the fixtures in `shared/samples/` parse to the expected result. Unsupported item kinds return "unsupported" and never crash. | B3 |
| PC-3 | M | Items poe.ninja covers are priced from poe.ninja, following the routing table in ADR-004: currency, fragments, divination cards, essences, fossils, oils, uniques, gems, maps, cluster jewels and bases. No trade API request is made for these. | For each of those kinds, the estimate matches the poe.ninja value for that league, and the logs show no trade API request. | B4 |
| PC-4 | M | Rares, magic items, and items poe.ninja has no match for are priced with a trade API search plus one fetch, built from their parsed mods (ADR-004). **Rare gear (weapons, armour, jewellery, jewels; changed 2026-11-24 at the owner's request)** is searched **strict first**: every searched stat must match at 90% of the item's value, plus defences (armour pieces) or physical/elemental DPS (weapons). If that finds fewer than 2 listings, a **core** search follows (changed 2026-11-25): same base, the item's 2 highest-priority stats at 100%, with the order set per gear slot in an editable data file (gloves: chaos res → life → attributes …). If core finds nothing, one **relaxed** search (the earlier 80%, any n−1 query) follows. A core or relaxed price is shown as a floor (PROTOCOL `match: "floor"`). | A rare sample returns low/median/high and a listing count, or "no matches". Each price check makes at most 3 searches (each only after the previous one came up short) and 1 fetch. | B4, I3 |
| PC-8 | M | Trade API kill switch: a config setting `trade_api_enabled`. When it is off, or while the trade API is unreachable or locked out, rares show an "Open on trade site" link instead of an in-app price. Everything else keeps working. | With the switch off, a rare shows the link and the logs show zero trade API requests. | B4, F5 |
| PC-9 | S | When poe.ninja's estimate has very few listings, show it as low confidence, with a "check live listings" button that runs a trade search only when clicked. | A low-listing unique shows the button, and no trade request happens until it is clicked. | B4, F5 |
| PC-10 | S | A Normal, Magic or Rare item whose base type is on the strong crafting-base list, at or above that entry's item level, is flagged "Strong base type!" with a short reason, alongside its price (added 2026-11-26 at the owner's request). The list is an editable data file (`backend/priv/pricing/strong_bases.json`). | An ilvl 86 Leviathan Gauntlets shows the flag; a unique or a low item level base does not. No extra request is made. | B4, F5 |
| PC-5 | M | The overlay result panel shows: item name, estimate (chaos and divine), source, confidence and listing count. Clicking outside it or pressing Esc closes it. | The panel appears near the cursor and does not cover the hovered item. Esc closes it. | F5 |
| PC-6 | M | When a trade search is waiting on a rate limit, the overlay shows a "queued / cooling down" state instead of an error. | Press the hotkey 10 times in 5 s on rares. Each press cancels the previous check (`price.cancel`), so only the latest check stays queued; it shows `price.pending`, and no request fails. (Clarified 2026-11-23.) | B4, F5 |
| PC-7 | M | Text that isn't a PoE item (random clipboard contents) gets a short "not an item" message. | The backend answers `not_an_item` for non-item text (automated tests, including fuzzing). In the app, the hotkey only reads text the game itself just copied, so pressing it over nothing shows "No item found" instead; nothing crashes either way. (Reworded 2026-11-23, Q2 m9.) | B3, F5 |

### 2.4 Stash trade overlay (TR): dropped 2026-11-29
Dropped at the owner's request: GGG reworked trading a few leagues ago, so most trades now happen asynchronously (shop tabs, the Currency Exchange) instead of by whisper. Kept for reference; not built. TR-1 (finding `Client.txt`) returns with B7.

| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| TR-1 | M | Auto-detect `Client.txt` in the default Steam and standalone install paths, with a manual override in the config file. | Detection works on both install types, and the override takes priority. | B5 |
| TR-2 | M | Tail `Client.txt` and parse incoming trade whispers: buyer, item, price, league, stash tab name and left/top position. The parser must handle the standard whisper formats. | All whisper fixtures parse correctly. New whispers appear within 1 s *(target)* of being written to the log. | B5 |
| TR-3 | M | The overlay lists incoming trade requests. Each can be dismissed. | Three whispers give three entries. Dismissing one removes only that one. | F6 |
| TR-4 | M | Selecting a request highlights the item's cell in the open stash tab. | The highlight lands on the correct cell for a normal tab and a quad tab, at 1920×1080 and 2560×1440. | F6 |
| TR-5 | S | Quick-reply buttons (invite, "one moment", "sold", thanks). Each **user click sends exactly one** chat message. | QA confirms one message per click, with no follow-up actions sent automatically (COMPLIANCE.md). | F6 |
| TR-6 | M | Outgoing whispers and messages from the user themselves are ignored. | The user's own whisper does not create a trade request. | B5 |

### 2.5 Session summary (SES)
| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| SES-1 | S | Track the current zone and the time spent in it, from zone-change lines in `Client.txt`. | Zone and timer update within 2 s of entering a zone. | B7 |
| SES-2 | S | Count maps run today and their average duration. Leaving to the hideout and coming back to the same map counts as one map. | The counts match a manual count over a 30-minute session. | B7, F8 |
| SES-3 | S | Map profit from typed-in checkpoints (changed 2026-11-29; no stash access): the player types chaos + divines held at the start, after buying maps, and at the end, plus the number of maps. Divines convert at the current poe.ninja rate, kept with the session. Shows investment (start − after buying), net profit (end − start), profit per map, and profit per hour (after buying → end). Sessions are saved per league. | A worked example (start 500 c, after buying 380 c, end 1 div + 400 c at 150 c/div, 10 maps, 1 h) gives investment 120 c, profit 50 c, 5 c per map, 50 c per hour. Nothing is read from the game. | F11 |

### 2.6 Install and distribution (INS)
| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| INS-1 | M | `Quicksilver-Setup.exe` is a standard setup wizard with the pages listed in PLAN.md F7. That includes the "not affiliated with GGG" notice. | Walk through every page on a clean VM. | F7 |
| INS-2 | M | The app runs without the user installing Elixir, Erlang or Qt. | Clean Windows VM: install, launch, and the dashboard shows rates. | B6, F7 |
| INS-3 | M | Uninstalling through Apps & features removes the program. The user's settings stay unless they choose to remove them. | After uninstall, no program files remain, and the settings folder is kept unless removal was chosen. | F7 |
| INS-4 | M | The installer is published as v0.1 on GitHub Releases, with install notes, including the SmartScreen warning. | The release page has the installer and the notes. | F7 |

---

### 2.7 Chat command shortcuts (CMD)
Added 2026-11-23 at the owner's request (Week 3, F9).

| ID | Pri | Requirement | Acceptance check | Plan |
|---|---|---|---|---|
| CMD-1 | M | A "Shortcuts" tab in the command center lists key → chat text pairs (e.g. F5 → `/hideout`). The user can add, edit and remove them. They are saved in the client config file. The default list has F5 → `/hideout`. | Add, edit and remove a shortcut, then restart: the list is the same. | F9 |
| CMD-2 | M | Pressing a shortcut key while Path of Exile is the foreground window sends **exactly one** chat message or command: open chat, enter the text, send. Nothing else is sent. Holding the key doesn't repeat it. | QA confirms one message per press and no repeat on a held key (COMPLIANCE.md). In game, F5 in another player's hideout takes you to your own. | F9 |
| CMD-3 | M | Shortcut keys are active only while the game is in front; elsewhere the keys work as normal. | With a browser in front, F5 reloads the page. | F9 |
| CMD-4 | M | Validation: the text is a single line within a length limit, and a key can't be used twice or clash with the price-check hotkey. | Each invalid entry is refused with a plain message, and nothing is saved. | F9 |
| GS-1 | S | The command center shows whether Path of Exile is not running, running in the background, or in front, and says whether the game hotkeys are active. Detection only looks up the game window (class and process image); it reads no game memory and sends no input. | Starting, backgrounding and closing the game each change the line within about 2 s. | F10 |

## 3. Non-functional requirements (NFR)

### Performance
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-PERF-1 | M | Price check from hotkey press to overlay result: **≤ 2 s** for poe.ninja-priced items. | Time 20 checks; 95% of them meet the target. |
| NFR-PERF-2 | S | Price check for rares: **≤ 5 s** when no rate limit is active. | Time 10 checks. |
| NFR-PERF-3 | M | Running Quicksilver doesn't noticeably lower game FPS. | In-game FPS with the app running vs. not running, same scene: within ~5%. |
| NFR-PERF-4 | S | At idle, the backend uses < 150 MB RAM and the client < 150 MB *(target)*. | Task Manager after 30 min of idling. |

### Reliability
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-REL-1 | M | A crash in one backend part (for example the log watcher) doesn't take down the others. The supervisor restarts it. | Kill the process during a test; the other features keep working. |
| NFR-REL-2 | M | The app runs for 4 hours of normal play without crashing or growing in memory without limit. | 4-hour soak test before the demo. |
| NFR-REL-3 | M | When a data source is unreachable, the app shows the last cached data, marked stale with its age, instead of empty screens. | Go offline after the first load: the dashboard keeps its data with a "stale" marker. |

### Rate limits and external APIs
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-API-1 | M | Never break a rate-limit rule. Limits are read from response headers, never hardcoded (DATA_SOURCES.md). | No HTTP 429 during the PC-6 hammer test or the 4-hour soak. |
| NFR-API-2 | M | Every external request goes through the backend's clients, with the project User-Agent and contact info. | QA review: no HTTP calls outside the integrations modules. The frontend makes no external calls. |
| NFR-API-4 | M | Trade API requests happen only in response to a user's keypress or click. No background polling, no prefetching, and no automatic retries after errors (ADR-004, COMPLIANCE.md). | QA review, plus logs from a 30-minute idle run show zero trade requests. |
| NFR-API-3 | M | Each data source's cache follows its documented refresh time. For poe.ninja, honor its `Cache-Control` header. | Logs show no refetch before the cache expires. |

### Compliance and security
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-CMP-1 | M | Every rule in COMPLIANCE.md is followed. Any violation blocks release. | QA compliance review of each feature that sends input or reads game data. |
| NFR-CMP-2 | M | No code, UI layout, icons or wording copied from PoE Overlay. | QA side-by-side review before release. |
| NFR-SEC-1 | M | The backend accepts connections only on `127.0.0.1`. | Connecting from another machine on the network fails. |
| NFR-SEC-2 | S | The client must present a random token, created at each launch, in `hello` (ADR-002). | A WebSocket connection without the token is refused. |
| NFR-PRV-1 | M | No telemetry. Nothing leaves the PC except requests to the documented data sources. | QA review, and a network capture during the soak test. |

### Usability
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-UX-1 | M | The overlay never takes keyboard focus away from the game. Clicks pass through to the game everywhere except on overlay panels. | Play with the overlay open: movement keys and clicks always reach the game. |
| NFR-UX-2 | M | The overlay follows the game window if it moves or changes size. | Resize or move a windowed game: panels stay aligned. |
| NFR-UX-3 | S | Errors are shown in plain language with a next step (e.g. "poe.ninja unreachable, showing data from 12 min ago"). | Review every error message the user can see. |

### Maintainability
| ID | Pri | Requirement | Check |
|---|---|---|---|
| NFR-MNT-1 | M | Backend tests run offline, using recorded API responses and the fixtures in `shared/samples/`. | `mix test` passes with the network disabled. |
| NFR-MNT-2 | M | Both sides match PROTOCOL.md exactly. Any protocol change bumps `protocol_version`. | QA protocol conformance check (qa agent, check 1). |

---

## 4. Open items
- Confirm the *(target)* numbers once B1/F1 run (Week 2).
- PC-9's "very few listings" threshold gets tuned in Week 3.
- The PC-1 hotkey is Ctrl+D (OPEN_QUESTIONS #6, resolved 2026-11-23).
- TR-4: decide which screen resolutions and UI scale settings the demo must support.
