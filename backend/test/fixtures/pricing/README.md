# Pricing fixtures (trimmed live data)

Recorded 2026-11-23 with **one** request each to `/api/trade/data/stats` and
`/api/trade/data/items`, sent through the app's own rate-limited client
(`Quicksilver.Integrations.HTTP.get_json/2` + `RateLimiter`, bucket
`:trade_data`). The full responses were not committed; these are trimmed:

- `trade_data_stats_belt.json`: every `pseudo.pseudo_total_*` stat, plus every
  explicit / implicit / crafted / fractured stat whose text is one of the mod
  templates of `shared/samples/rare_belt.txt` (all same-text entries kept, so
  collisions show).
- `trade_data_items_gems.json`: the `gem` entries for Lightning Tendrils and
  (Vaal) Ice Shot, including their transfigured `{type, text, disc}` entries,
  and the `accessory` entries for Headhunter and the Leather/Heavy Belt bases.

Same file shape as `test/fixtures/integrations/` (`status`, `headers`, `body`).
