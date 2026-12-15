# Changelog

Versions follow the rule in `CLAUDE.md` ("Versioning"): a new feature or iteration bumps the minor version, a small bug fix bumps the patch. The number lives in the repo-root `VERSION` file.

## 0.5.2 (2026-12-14)
- Fixed: the 0.5.1 installer contained a backend that still called itself 0.5.0, so after updating to 0.5.1 the "ready to install" banner kept coming back. The installer build now rebuilds the backend whenever the version changes and refuses to build if the versions don't match.

## 0.5.1 (2026-12-14)
- A test release for the automatic updater: Quicksilver 0.5.0 should find it within an hour (or at once with Help → Check for updates now), download it in the background and offer to restart and update. No other changes.

## 0.5.0 (2026-12-13)
- **Automatic updates:** Quicksilver checks GitHub for a new release when it starts and every hour after that. It downloads the installer in the background and checks it against the release's SHA-256, then shows a banner: What's new · Restart and update · Later. Nothing installs until you click (Windows asks for admin permission), and Quicksilver restarts on the new version. Help → Check for updates now checks right away; `[updates] check=false` in `client.ini` turns checking off.
- This is the first version that can update itself; versions before 0.5.0 have to be updated by hand once.

## 0.4.1 (2026-12-13)
- The Shortcuts tab now lists the price-check key (Ctrl+D) above the chat shortcuts, read-only.

## 0.4.0 (2026-12-13)
- **Cleaner window:** the menu bar is hidden. Help and Settings menus open from the bottom of the sidebar; tap Alt to show the menu bar; Ctrl+Q quits.
- **Icon magnifier:** hover a currency icon in any table to see it full size with its name.
- **New app icon.**

## 0.3.0 (2026-12-13)
- **Sidebar navigation:** a collapsible sidebar replaces the tabs (Ctrl+B toggles it; Ctrl+1–7 jump to pages), with a new icon set.
- **Build page (Path of Building):**
  - pick one of your saved Path of Building builds, or paste an export code or a pobb.in / pastebin link;
  - see each passive tree stage in levelling order, with its keystones and notables and what's new since the previous stage;
  - see the gear for each item set, and price any item with one click;
  - "Open in Path of Building" and "Copy PoB code" buttons.
- **Passive tree page:** a placeholder for a drawn tree, coming later.
- The backend downloads GGG's official passive tree data once a week to name tree nodes.

## 0.2.0 (2026-12-13)
Polish and security.

**Security** (from `docs/SECURITY_REVIEW.md`)
- The backend refuses to start without its per-launch token (it used to run unprotected).
- The installed app ignores development-only settings and never looks for a source checkout.
- Log lines written from untrusted input are shortened, and log files are capped in size.
- Server-provided text is always shown as plain text.
- Compressed downloads are size-limited after decompression.
- The local port is bound exclusively.
- The installer locks the install folder's permissions, so a custom location isn't writable by other Windows users.
- The build checks Microsoft's signature on the bundled VC++ runtime and publishes a SHA-256 checksum.
- Release builds use Control Flow Guard and CET shadow-stack compatibility.
- Unused Erlang tools are dropped from the bundled backend.

**UI/UX** (from a full audit of every tab and overlay state)
- A "Getting started" card and Help → How to use Quicksilver.
- Clearer messages when the backend fails to start or no item is found.
- The window fits the screen at 150 % scaling and remembers its size and position.
- Better text contrast in dark mode.
- Currency units stay readable next to small icons.
- Only one copy of Quicksilver runs at a time.
- A fuller About box (license, Qt notice, what the app reads).
- The rates filter says when nothing matches.

## 0.1.0 (2026-12-05)
First release.
- **Dashboard:** poe.ninja currency rates for the selected league, league picker, data-source health.
- **Price check (Ctrl+D):** hover an item in game; the overlay shows its value from poe.ninja or the official trade site (rares, with a confidence level), and a "Strong base type!" note for crafting bases worth keeping. Every check is kept in the Price checks tab.
- **Chat shortcuts:** one key sends one chat command, e.g. F5 → `/hideout`.
- **Game status:** shows whether Path of Exile is running and in front.
- **Map profit tracker:** type your chaos and divines before buying maps, after buying them, and after selling the loot; see profit per map and per hour.
- **Currency icons** next to every price, downloaded once by the backend and cached on your PC.
- **Windows installer** with a bundled backend (no Elixir needed) and the VC++ runtime.
