# Quicksilver

*Named after the speed utility flask, and a nod to the Elixir backend.*

A companion app for Path of Exile 1: a standalone **command center** window plus an **in-game overlay**, backed by a local **Elixir** service that talks to poe.ninja and the official trade site.

Built solo for Artifact 5 (The Moonshot), with Claude Code subagents acting as the team.

## Demo video
**[Watch the demo (1:19, narrated, with captions)](demo/quicksilver-demo-final.mp4)**: Quicksilver running over Path of Exile, showing the Ctrl+D price check, the dashboard, chat shortcuts, map profit tracking and the Build page. GitHub plays it in the browser; use **Download raw file** to save it.

## Install
1. Download `Quicksilver-Setup.exe` from the [latest release](https://github.com/dxu13UW/Quicksilver/releases/latest).
2. Optional: check the download against the SHA-256 checksum on the release page (`Get-FileHash Quicksilver-Setup.exe` in PowerShell).
3. Run it. The installer isn't code-signed, so Windows SmartScreen may say "Windows protected your PC": choose **More info → Run anyway**.
4. Follow the wizard. It installs the Microsoft Visual C++ runtime if your PC needs it. Nothing else is required: the backend comes bundled.

Windows 10 or 11, 64-bit. To uninstall, use **Settings → Apps**. The uninstaller asks whether to also delete your settings and saved sessions.

## First use
1. Start Quicksilver. The dashboard fills with currency rates for the current league within a few seconds.
2. Run Path of Exile in **Windowed** or **Windowed Fullscreen** mode, so the overlay can appear above it.
3. In game, hover an item and press **Ctrl+D**. The price appears next to the cursor and in the **Price checks** tab.
4. Press **F5** in game to go to your hideout (a chat shortcut you can change in the **Shortcuts** tab).

If the game runs as administrator, run Quicksilver as administrator too, or Windows blocks its key presses. The **?** button at the bottom of the sidebar → *How to use Quicksilver* shows these steps in the app. Tap **Alt** to show the menu bar.

## Features
- **Price check (Ctrl+D):** hover an item in game; the overlay shows its value from poe.ninja, or from the official trade site for rares (with a confidence level and a "≥" floor when nothing close is listed). Crafting bases worth keeping get a "Strong base type!" note.
- **Dashboard:** live poe.ninja currency rates for your league, with currency icons, a filter (Ctrl+F) and data-source health.
- **Map profit tracker:** type your chaos and divines before buying maps, after buying them, and after selling the loot. Quicksilver shows the cost, profit, profit per map and profit per hour, saved per league.
- **Build page (Path of Building):** pick a saved PoB build or paste a code or pobb.in link. Quicksilver shows each passive tree stage in levelling order (keystones, notables, what's new since the last stage) and the gear for each item set, with one-click price checks. A drawn passive tree is planned for 1.0.0 (see `docs/PLAN.md`).
- **Chat shortcuts:** one key sends one chat command, e.g. F5 → `/hideout`, only while the game is in front.
- **Game status:** shows whether Path of Exile is running and in front (hotkeys are only active then).

*Dropped along the way: a trade-whisper overlay, because most PoE trades now happen asynchronously (shop tabs, the Currency Exchange). Planned after the course: a session summary (maps run and time per zone) from the game's log file.*

## Screenshots
Pictures of the command center in version 0.5.0. Currency icons are left out of these images because they are Grinding Gear Games' artwork; the app downloads and shows them on your own PC.

### Dashboard
![Quicksilver dashboard: connection status, league selector, poe.ninja currency rates in chaos and divines with 7-day change and volume, and data-source health](docs/images/dashboard.png)

*Live poe.ninja currency rates for the selected league, in chaos and divines, with a filter (Ctrl+F). Below them, the health of each data source. The top bar shows the backend connection and whether Path of Exile is running and in front (hotkeys on).*

![The sidebar expanded, showing Dashboard, Price checks, Map profit, Build, Passive tree, Shortcuts, Backend log, Help and Settings](docs/images/sidebar-expanded.png)

*The sidebar collapses to icons or expands to show page names (Ctrl+B). Ctrl+1 to Ctrl+7 jump to a page. Help and Settings sit at the bottom; tap Alt to show the menu bar.*

### Price checks
![Price checks page: seven in-game checks with time, item, estimate, source and result, including trade-site floor prices](docs/images/price-checks.png)

*Hover an item in game and press **Ctrl+D**: Quicksilver sends one Ctrl+C, prices the item from poe.ninja or the official trade site, and shows the result in an overlay panel next to the cursor. Every check also lands here. Rares are searched strictly first; when nothing close is listed, the price is shown as a "≥" floor.*

### Build (Path of Building)
![Build page: a saved Path of Building build with its passive tree stages, the nodes new in the selected stage, and its gear with prices](docs/images/build.png)

*Load a saved Path of Building build, an export code or a pobb.in link. The passive tree is listed in levelling stages, with what's new since the previous stage; the gear for each item set can be priced with one click.*

### Map profit
![Map profit page: start, after-buying and end checkpoints in chaos and divines, and three saved sessions with profit per map and per hour](docs/images/map-profit.png)

*Type the chaos and divines you hold before buying maps, after buying, and at the end. Quicksilver works out what the run cost and earned, per map and per hour, and keeps a history. Nothing is read from the game.*

### Shortcuts
![Shortcuts page: the Ctrl+D price-check key, then F5 sends /hideout and F6 sends /menagerie](docs/images/shortcuts.png)

*Bind a key to one chat message or command, such as F5 → `/hideout`. Keys work only while the game is in front, and each press sends exactly one message.*

## Privacy and what Quicksilver reads
- **The clipboard,** once per Ctrl+D press: the game copies the hovered item's text, and Quicksilver prices it. Your clipboard then holds that item text.
- **Path of Exile's window,** to see whether it is running and in front. Never its memory, network traffic or files.
- **Path of Building builds:** read from PoB's saved-builds folder only when you open the Build page; never changed.
- **Online:** only the bundled backend goes online, to poe.ninja, Grinding Gear Games' sites, GGG's passive tree data on GitHub, and pobb.in / pastebin when you paste a link, over verified HTTPS and within their rate limits. Nothing about you is uploaded.
- **On your PC:** settings and saved map sessions in `%APPDATA%\Quicksilver`; logs and the currency-icon cache in `%LOCALAPPDATA%\Quicksilver`.

See `SECURITY.md` and `docs/COMPLIANCE.md`.

## Troubleshooting
| Problem | Try this |
|---|---|
| Ctrl+D does nothing | Make sure the game is in front and the status line says hotkeys are on. If the game runs as administrator, run Quicksilver as administrator too. |
| "No item found" | Hover the item itself (not empty space) and press Ctrl+D again. |
| The overlay doesn't show over the game | Switch the game to Windowed or Windowed Fullscreen (not exclusive Fullscreen). |
| "Backend failed to start" | Click **Restart backend**. If it keeps failing, reinstall, and include `%LOCALAPPDATA%\Quicksilver\logsackend.log` in an issue. |
| Ctrl+D is taken by another program | Change the hotkey in `client.ini` (⚙ at the bottom of the sidebar → Open settings folder) and restart Quicksilver. |

## Build from source
- **Backend:** Elixir 1.18 / OTP 27. `cd backend && mix deps.get && mix test`. Release: see `backend/RELEASE.md`.
- **Client:** Qt 6.8.3 (MSVC 2022 64-bit), CMake, VS 2022 Build Tools. `frontenduild.bat` builds a Debug client and runs the tests.
- **Installer:** Inno Setup 6. `installeruild_installer.bat` builds `dist\Quicksilver-Setup.exe` and its checksum.

## Repository map
| Path | What lives there |
|---|---|
| `CLAUDE.md` | What every agent must know before touching anything |
| `docs/PLAN.md` | Milestones and work items, week by week |
| `docs/REQUIREMENTS.md` | What "done" means: numbered requirements with acceptance checks |
| `docs/ARCHITECTURE.md` | How the pieces fit together |
| `docs/PROTOCOL.md` | The contract between the C++ client and the Elixir service |
| `docs/DATA_SOURCES.md` | External APIs, rate limits, and caching rules |
| `docs/COMPLIANCE.md` | GGG tool rules and copyright boundaries |
| `docs/decisions/` | Architecture decision records (ADRs) |
| `LOG.md` | Running log of plans, sessions, and changes |
| `OPEN_QUESTIONS.md` | Things still undecided |
| `CHANGELOG.md` | What changed in each version |
| `SECURITY.md` | How to report a problem; how the app stays safe |
| `installer/` | Inno Setup script and build script for `Quicksilver-Setup.exe` |
| `.claude/agents/` | Subagent definitions (backend, frontend, integrations, QA, scribe) |
| `backend/` | Elixir service |
| `frontend/` | C++ / Qt 6 client |
| `shared/` | Protocol schemas and sample item texts used by both sides |

## License and notices
- Quicksilver is released under the MIT License (`LICENSE`). It uses Qt under the LGPL v3.
- This product isn't affiliated with or endorsed by Grinding Gear Games in any way. Path of Exile is a trademark of Grinding Gear Games. Currency icons are Grinding Gear Games artwork: the app downloads them to your PC and never redistributes them.
