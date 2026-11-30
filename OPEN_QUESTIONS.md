# Open questions

## Blocking Week 2
1. ~~**Final project name?**~~ **Resolved 2026-11-15:** **Quicksilver**, after the speed flask and as a nod to Elixir.
2. ~~**Steam or standalone PoE client?**~~ **Resolved 2026-11-15:** support both. Auto-detect the default paths, with an override in settings.
3. ~~**Backend style?**~~ **Resolved 2026-11-15:** a single Mix app with Bandit + WebSock, no Phoenix (ADR-002).
4. ~~**Qt Widgets or QML?**~~ **Resolved 2026-11-15:** Qt Widgets (ADR-001).
5. ~~**Public GitHub repository?**~~ **Resolved 2026-11-15:** public.

## Decide by Week 3
6. ~~**Hotkeys:** which key for price check?~~ **Resolved 2026-11-23:** **Ctrl+D**. It is unbound in PoE by default and the usual key in PoE price tools. It is set in the config file (PC-1); a settings screen is stretch.
7. ~~**Price check scope for v0.1?**~~ **Resolved 2026-11-15:** both. poe.ninja for everything it covers, and the trade API for rares, on demand and behind a kill switch (ADR-004).

## Decide by Week 4
8. **Installer tool** (ADR-003)
9. **Real users:** who will test it (friends, guildmates, a subreddit or Discord post)?

## Later / stretch
10. ~~Apply for a GGG OAuth app for stash access?~~ **Resolved 2026-11-24:** yes. The owner emails GGG this week (`docs/OAUTH_APPLICATION.md`); stash snapshots (PLAN S2) wait for approval. Workarounds were ruled out: no Wealthy Exile API was found, another tool's OAuth access can't be reused, and POESESSID cookies and site scraping are out (COMPLIANCE). S1 (profit per map from typed-in totals) needs no stash access. **Changed 2026-11-29:** the owner decided not to apply after all; S1 is redesigned as three typed-in currency checkpoints (start, after buying maps, end) and S2 is dropped.
11. Any other "new" features beyond PoE Overlay's set?
