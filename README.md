# Quicksilver

*Named after the speed utility flask, and a nod to the Elixir backend.*

A companion app for Path of Exile 1: a standalone **command center** window plus an **in-game overlay**, backed by a local **Elixir** service that talks to the official trade API, poe.ninja, and other data sources.

Built solo for Artifact 5 (The Moonshot), with Claude Code subagents acting as the team.

### Week 3: price checks and chat shortcuts

![Quicksilver Price checks tab: seven in-game checks with time, item, estimate, source and result, including trade-site floor prices and strong bases](docs/images/price-checks.png)

*Hover an item in game and press **Ctrl+D**: Quicksilver sends one Ctrl+C, prices the item from poe.ninja or the official trade site, and shows the result in an overlay panel next to the cursor. Every check also lands in the **Price checks** tab. Rares are searched strictly first; when nothing close is listed, the price is shown as a "≥" floor. Crafting bases worth keeping are marked "Strong base". The status line at the top shows whether Path of Exile is running and in front (hotkeys on).*

![Quicksilver Shortcuts tab: F5 sends /hideout and F4 sends /destroy](docs/images/shortcuts.png)

*The **Shortcuts** tab binds a key to one chat message or command, such as F5 → `/hideout`. Keys work only while the game is in front, and each press sends exactly one message.*

### Week 2: the dashboard

![Quicksilver command center: connection status, league selector, poe.ninja currency rates and data-source health](docs/images/command-center.png)

*The command center starts and supervises the backend, shows live poe.ninja currency rates for the selected league, and reports the health of each data source.*

## Features (MVP priority order)
1. ✅ **Command center dashboard**: currency rates, league info, recent price checks, backend health (Week 2).
2. ✅ **Item price check**: hotkey on a hovered item → overlay shows estimated value (Week 3). Also in Week 3: chat shortcuts and a game status line.
3. **Map profit tracker**: type in your chaos and divines before buying maps, after buying them, and after selling the loot; Quicksilver shows profit per map and per hour (Week 4).
4. **Session summary**: maps run and time per zone from the game's log file.

*Dropped: a trade-whisper overlay. Most PoE trades now happen asynchronously (shop tabs, the Currency Exchange) rather than by whisper.*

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
| `.claude/agents/` | Subagent definitions (backend, frontend, integrations, QA, scribe) |
| `backend/` | Elixir service |
| `frontend/` | C++ / Qt 6 client |
| `shared/` | Protocol schemas and sample item texts used by both sides |

## Notices
- This product isn't affiliated with or endorsed by Grinding Gear Games in any way.
- Quicksilver reads the game's `Client.txt` log file for zone changes (planned, for the session summary). It reads the clipboard only when you press the price-check hotkey. It never reads game memory or modifies game files.
