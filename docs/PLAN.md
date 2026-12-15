# Plan

**Deadlines**
- Show and tell: Monday, Dec 7, in class.
- Final submission: Sunday, Dec 13, 11:59 PM.
- Portfolio link due at the end of every week.

Week dates below are my assumption. Adjust them if the course calendar differs.

Status key: ☐ not started · ◐ in progress · ☑ done · ✗ dropped

---

## Week 1 (Nov 9–15): Scaffold. No code.
- ☑ Repository structure, README, CLAUDE.md
- ☑ Subagent definitions (backend, frontend, integrations, QA, scribe)
- ☑ Architecture, protocol draft, data sources, compliance docs
- ☑ Resolve items in `OPEN_QUESTIONS.md` that block Week 2
- ☐ Collect 20+ sample item texts (Ctrl+C in game) into `shared/samples/`. These are test fixtures, not code.
- ☑ Install toolchains: Elixir/Erlang, Qt 6 + CMake + MSVC, Git (Qt 6.8.3 + VS 2022 Build Tools on 2026-11-19)
- ◐ Portfolio card placeholder updated, link submitted (card updated 2026-11-15; submit link)

## Week 2 (Nov 16–22): Walking skeleton + command center shell
Goal: both halves run and talk to each other, and the dashboard shows real data.

- ☑ **B1** Elixir app boots under a supervisor and serves a WebSocket on localhost
- ☑ **B2** Health/heartbeat messages per PROTOCOL.md
- ☑ **I1** poe.ninja client with cache and refresh schedule (currency + one item category)
- ☑ **I2** League list from the official API; league selection stored in backend config
- ☑ **F1** Qt app with command center window; connects to backend and shows connection status
- ☑ **F2** Dashboard: currency rates table, league selector, backend health panel
- ☑ **Q1** QA test plan for protocol messages; first backend tests
- ☑ Log entries and portfolio update (card drafted 2026-11-21; owner submits link)

## Week 3 (Nov 23–29): Item price check (Thanksgiving week, so plan light)
- ☑ **F3** Overlay window: transparent, always-on-top, click-through except on its own panel (built and tested; in-game check passed 2026-11-29)
- ☑ **F4** Global hotkey that copies the hovered item and sends the text to the backend (built and tested; in-game check passed 2026-11-29)
- ☑ **B3** Item text parser (rarity, base, mods, links, sockets, corruption) tested against `shared/samples/`
- ☑ **B4** Pricing per ADR-004: poe.ninja for everything it covers; trade API (on demand) for rares; `trade_api_enabled` kill switch with an "Open on trade site" fallback
- ☑ **I3** Trade API client that obeys rate-limit headers dynamically
- ☑ **F5** Price result panel in overlay; history list in command center (built and tested; in-game check passed 2026-11-29)
- ☑ **F9** Chat command shortcuts (added 2026-11-23 at the owner's request): a "Shortcuts" tab in the command center binds keys to one chat message or command each (default F5 → `/hideout`), active only while the game is in front (REQUIREMENTS CMD-1…4) (built and tested; in-game check passed 2026-11-29)
- ☑ **F10** Game client status (added 2026-11-24 at the owner's request): the command center shows whether Path of Exile is not running, running in the background (hotkeys off), or in front (hotkeys on) (REQUIREMENTS GS-1) (in-game check passed 2026-11-29)
- ☑ **Extra: strong base flag** (added 2026-11-26 at the owner's request): the price panel adds "Strong base type!" for listed crafting bases at a high enough item level (REQUIREMENTS PC-10) (in-game check passed 2026-11-29). The list's "special override" rules (over-quality, ilvl donors, fractured, influenced, clusters) are not included yet.
- ☑ **Q2** QA: parser fixtures, rate-limit behaviour, compliance review of hotkey flow and of the shortcut keys
- ~~**Owner:** email GGG for an OAuth client for stash access~~ Dropped 2026-11-29 at the owner's request: S1 is redone as typed-in currency checkpoints, so no OAuth is needed (`docs/OAUTH_APPLICATION.md` kept for reference).

## Week 4 (Nov 30–Dec 6): Map profit tracker + ship v0.1
Changed 2026-11-29 at the owner's request: the stash trade overlay (B5 whispers, F6) is dropped. GGG reworked trading a few leagues ago, so most trades now happen asynchronously (shop tabs, the Currency Exchange) instead of by whisper. Its slot goes to S1.
- ~~**B5** Client.txt tailer; parse incoming trade whispers~~ Dropped 2026-11-29 (async trading). The Client.txt tailer itself is still wanted later for B7 (zones and map count).
- ~~**F6** Trade overlay: request list, stash-cell highlight, quick replies~~ Dropped 2026-11-29 (async trading).
- ◐ **F11** Map profit tracker (S1, moved from stretch 2026-11-29; REQUIREMENTS SES-3): a "Map profit" tab where the player types chaos + divines at three checkpoints (start, after buying maps, end) and the number of maps. It shows investment, net profit, profit per map and per hour, saved per league. Frontend only: the divine rate comes from the dashboard's rates, so no protocol change. Built before the installer work. (Built and tested 2026-12-05; owner's hand check pending.)
- ☑ **B6** Package the Elixir release so it runs without the user installing Elixir (2026-12-05: `mix release` with ERTS, 27 MB; see `backend/RELEASE.md`)
- ◐ **F7** Windows installer wizard (`Quicksilver-Setup.exe`) bundling the Qt client and the backend release (2026-12-05: `installeruild_installer.bat` builds it, 41 MB; Inno Setup, MIT license, installs the VC++ runtime when missing; clean-machine test pending in Q3)
  - Wizard pages: Welcome → License → "Not affiliated with Grinding Gear Games" notice (COMPLIANCE.md) → Install folder → Shortcuts (Start Menu, optional desktop) → Install → Finish with a "Launch Quicksilver" checkbox
  - Registers an uninstaller in Windows "Apps & features"; uninstall removes everything except the user's settings, unless they choose to remove those too
  - Tool decided in ADR-003: Inno Setup (accepted 2026-12-05)
- ☐ Publish **v0.1** on GitHub Releases with the installer attached
- ☐ **Q3** QA: install on a clean machine or VM; end-to-end smoke test
- ☐ Demo script and recording for show and tell
- ☐ **S3** (moved from stretch 2026-11-25 at the owner's request; **only after v0.1 is published**) "Completed Trades" tab plus the record key, as one item (see S3 under Stretch for the full design):
  - **Record key:** one capture of the PoE window, held in memory and discarded after reading. Crop Faustus's panel, then each gold "ORDER COMPLETED" card. Read the numbers with Windows OCR (amounts, ratio asked, ratio filled at, badges). Calibrated first for the owner's 2560×1440.
  - **Currency icons:** match each card's icon against a local icon library. The backend downloads the exchange items' icons from the `image` paths in poe.ninja's exchange data (web.poecdn.com), through the rate limiter, and caches them in `%LOCALAPPDATA%\Quicksilver` once per league. GGG artwork, so never committed or bundled. A close call asks the owner once and remembers the answer.
  - **The tab:** per league, filterable by character; the owner can correct an entry before it is saved.
  - **Before code:** a COMPLIANCE.md entry (one screen read per key press; no input, no timer). Also helpful: the owner's two Faustus tests (hover tooltip, Ctrl+C on a card), and what the badges mean.

## Week 5 (Dec 7–13, final): Polish, security, finish
Final submission: Sunday, Dec 13, 11:59 PM. Every frontend/backend change bumps `VERSION` (CLAUDE.md "Versioning").
- ☐ Show and tell (Dec 7)
- ☑ **Q4** Security review (`docs/SECURITY_REVIEW.md`): local WebSocket exposure, input handling, files, outbound HTTP, installer, repo hygiene, dependencies. Fix every High/Critical finding; document accepted risks.
- ☑ **F12** UI/UX pass from an audit of every tab and overlay state: first-run guidance, clearer errors and empty states, consistency, keyboard use, contrast.
- ☐ **Q3** Install on a clean machine (Windows Sandbox or VM); end-to-end smoke test.
- ☑ **Release:** v0.4.0 published on GitHub Releases (2026-12-13) with the installer, its SHA-256, install notes (SmartScreen) and `CHANGELOG.md`.
- ☑ **Sidebar navigation** (0.3.0) and **Build page: Path of Building** (0.3.0): saved builds, export codes and pobb.in / pastebin links; tree stages in levelling order with "new in this stage"; gear per item set with one-click pricing.
- ☑ **Hidden menu bar, icon magnifier, new app icon** (0.4.0).
- ☑ **Docs for a complete project:** README (install, first use, features, privacy and what the app reads, troubleshooting), `CHANGELOG.md`, `SECURITY.md` (how to report a problem), up-to-date ARCHITECTURE and TEST_PLAN results.
- ✗ **B7/F8** Session summary: not started; left for after the course (owner's choice, 2026-12-12)
- ☐ Fix issues found at the demo
- ☐ Final portfolio card: title, link, reflection

## 1.0.0 plan (after the course; set by the owner 2026-12-13)
The next big iteration. Every item is a new feature, so the release that completes this list is **1.0.0** (CLAUDE.md "Versioning"); smaller steps on the way are 0.5.0, 0.6.0, and so on.
- ☐ **Drawn passive tree** (replaces the "Work in progress" Passive tree page):
  - Draw the tree from GGG's official `skilltree-export` data the backend already downloads (group positions, orbits, node links): nodes as circles sized by type (small, notable, keystone, ascendancy), links as lines. No GGG artwork (same rule as currency icons).
  - Highlight the selected stage's allocated nodes, with the nodes new in that stage in a second colour; hover shows the node's name and stats; mouse-wheel zoom and drag to pan; a stage picker; reached from the Build page.
  - **Protocol:** node positions and links, sent once per tree version (add to PROTOCOL first); the build result already lists allocated node ids per stage.
- ☐ **Settings in the app:** a Settings page that edits everything in `client.ini` (price-check hotkey, chat shortcuts' keys, league, overlay options, and so on) with proper controls and validation, so nobody has to open the settings folder and edit the file by hand. Changes apply without a restart where possible.
- ☐ **Export Map profit sessions to Excel:** save the saved sessions (date, map, start / after-buying / end values, profit, profit per hour) as an `.xlsx` file, one row per session. Written locally by the client; nothing uploaded.
- ☐ **Passive tree guide in the overlay:** a default hotkey shows the selected build's next passive tree stage (the path to take, the nodes to allocate next) as an in-game overlay panel, so the player doesn't have to tab out to the command center. Display only, like the price panel: the hotkey only shows Quicksilver's own window and sends nothing to the game (COMPLIANCE). The default key must not clash with Ctrl+D or the game's own keys; changeable in Settings.
- ☐ **Map profit in divines above a threshold:** when a profit (or a checkpoint value) is worth at least a set amount of chaos, show it in divines by default (e.g. "3.4 div" instead of "640 c"), using the current divine rate; below it, keep chaos. The threshold is a setting, defaulting to one divine's worth. The exact chaos figure stays available (tooltip, export).
- ☐ **System tray** (added by the owner 2026-12-14):
  - Quicksilver gets a system tray icon. Clicking it shows the command center again; its menu has Show and Quit.
  - By default, the window's X **hides** the command center instead of closing the program: the backend, hotkeys, overlay and update checks keep running.
  - A hotkey shows the hidden command center again, in game or anywhere else. It has a default key that must not clash with Ctrl+D, the other Quicksilver keys or the game's own keys, and it can be changed in Settings. It only shows Quicksilver's own window and sends nothing to the game (COMPLIANCE).
  - A setting chooses what X does: **hide to tray** (default) or **quit Quicksilver**. Quit from the tray menu always quits fully (backend included).
  - Single instance: starting Quicksilver again while it's hidden shows the existing window.
- ☐ **Installer removes old backend versions** (added by the owner 2026-12-14):
  - Each update adds `backend\lib\quicksilver-<version>` and `backend\releases\<version>` next to the old ones, so the install grows with every release (0.5.2 still carries the 0.4.0 and 0.5.0 copies).
  - Before copying the new files, the installer deletes the old backend's `lib`, `releases` and `erts-*` folders (Inno Setup `[InstallDelete]`), so only the version being installed remains. That also clears dependency folders left behind when a library is upgraded. User data in `%APPDATA%` / `%LOCALAPPDATA%` is untouched.
  - Test: update an install that has older versions and check that only the new version remains and the backend still starts.

## Stretch (only if ahead)
- ◐ **Currency icons** (added 2026-11-29 at the owner's request; built 2026-12-05 as PROTOCOL `icons.update`, owner's hand check pending): every mention of a currency (rates table, price panel, Price checks tab, map profit tab) shows the currency's small icon beside the name or amount.
  - **Where icons come from:** the `icon` / `image` paths poe.ninja already returns for each currency (web.poecdn.com). The **backend** downloads them through the rate limiter and caches them in `%LOCALAPPDATA%\Quicksilver\icons`, once per league. The frontend never fetches them itself (CLAUDE.md rule 1).
  - **Protocol:** an optional icon field per currency (e.g. a local cache path or a small PNG sent once), added to PROTOCOL first.
  - **Copyright:** the icons are GGG artwork, so they are never committed or bundled with the installer; they are downloaded on the user's PC only (same rule as S3).
  - **Shared with S3:** the same icon cache is the library S3 matches Faustus card icons against, so building this first makes S3 smaller.
- **Strong base rules** (section 4 of the owner's `shared/samples/price_overwrite.txt`, deferred 2026-11-29): flag over-quality (24–30%) top bases, ilvl 86+ armour donors for the Recombinator, T1 fractured mods, influenced or synthesised ilvl 84+ bases, and cluster jewels, alongside the PC-10 base list.
- **Build-specific stat priorities** for the core price search (PC-4): the per-slot order lives in `backend/priv/pricing/core_priorities.json` ("default" profile). Later, let the owner pick or edit a profile per build in the command center.
Added 2026-11-24 at the owner's request: a stash-value tracker like the one the owner uses on Wealthy Exile ("how much did I make over x maps").
- **S1** Map session profit from typed-in currency (redesigned 2026-11-29 at the owner's request; replaces S2; **scheduled as F11 in Week 4**):
  - **Three checkpoints**, each typed in by the player as chaos + divines held (no stash access):
    1. **Start:** before buying maps.
    2. **After buying:** maps (and anything else for the run) bought. Start − this = the investment.
    3. **End:** all maps run and the loot sold.
  - The player also types the number of maps (later: counted from Client.txt with B5/B7).
  - Quicksilver converts divines with the current poe.ninja rate (kept with the session), stamps each checkpoint's time, and shows: investment, net profit (end − start), profit per map, and profit per hour (from "after buying" to "end").
  - Sessions are saved locally per league in a history list.
  - No new data source, no OAuth, nothing read from the game.
- ~~**S2** Stash snapshots via a GGG OAuth client~~ Dropped 2026-11-29: the owner prefers S1's typed-in checkpoints over an OAuth application. Kept for reference:
  - The user signs in once through GGG's page and ticks the stash tabs that count.
  - **Snapshot** (a button, never a timer) fetches those tabs, prices them with the poe.ninja data, and saves the total locally.
  - A history shows the change between any two snapshots. It replaces S1's typed totals.
- **S3** Currency Exchange log (added 2026-11-24 at the owner's request; Client.txt has no exchange amounts, only Faustus's voice lines):
  - With Faustus's exchange window open, the owner presses a record key (e.g. Ctrl+Shift+E). Quicksilver takes **one** capture of the PoE window and reads it with the Windows built-in text reader (OCR).
  - **Only completed orders count:** cards with the gold frame and the text "ORDER COMPLETED". Grey "ORDER LISTED" cards are ignored.
  - **For each completed card it records:**
    - the time;
    - the amounts (e.g. 352 ⇄ 2);
    - the **ratio asked** (e.g. 176 : 1) and the **ratio it filled at** (e.g. 179 : 1);
    - the two badge quantities (e.g. 179 and 1), as collected or returned;
    - the two currencies.
  - A card recorded earlier isn't stored twice.
  - **The card shows icons, not item names.** Before building, test whether hovering a card shows a tooltip and whether Ctrl+C on a card copies text. If neither does, the owner picks the two currencies from a short list, or the icons are matched against known currency icons.
  - The window holds 10 orders and a collected order disappears, so the key is pressed **before** collecting.
  - It shows what it read, for the owner to correct before saving; it's stored locally.
  - **Where it lives:** a command center tab named **"Completed Trades"**: the recorded exchanges, newest first, with time, gave → got, ratio asked, ratio filled at, and the collected quantities.
  - **Per league:** each record is tagged with the league selected in Quicksilver. A new league starts an empty log. Earlier leagues' logs are kept read-only and can be picked from a league filter, never deleted automatically.
  - **Per character:** each record is tagged with the active character, and the tab filters by character ("All characters" by default).
    - Client.txt names the character only on level-up lines (`: <name> (<class>) is now level N`), which are rare at high level. So the tab has a character picker that remembers the choice, and a new level-up line for another character switches it automatically.
    - Exchange orders may belong to the account rather than a character: the tag means "who was playing when it was recorded".
  - **Compliance:**
    - one screen read per manual key press, and the owner knows what is read (GGG overlay rules);
    - no input to the game, no timer, and nothing reacts to what is on screen;
    - add a COMPLIANCE.md entry before building.
  - Sample screenshots: `shared/samples/screenshots/` (git-ignored: they can show account names).
- More data sources (see DATA_SOURCES.md)
- Settings UI for hotkeys and overlay position
