# Pricing data

## `core_priorities.json`: what the "core" trade search looks for

Rare gear is priced with up to three trade searches (REQUIREMENTS PC-4):
**strict** (every stat at 90%), then **core**, then **relaxed** (80%, any n-1).
Each runs only when the one before it found too few listings. The core search
takes the item's **2 highest-priority stats at 100%** of the item's value,
plus base type, rarity, corrupted state and links. This file sets that
priority, per item class. Code: `Quicksilver.Pricing.CorePriorities`
(loading) and `Quicksilver.Pricing.TradeQuery.core/4` (the query).

### Format

```json
{
  "default": {
    "Gloves": ["chaos_res", "life", "attributes", "ele_res", "es", "attack_speed"],
    "Weapons": ["best_dps", "crit_multi"]
  }
}
```

- `default` is the profile in use. Build-specific profiles can be added next
  to it later (e.g. `"cold_dot": {...}`); only `default` is read for now.
- Each key is an `Item Class:` line exactly as the game prints it (`"Body
  Armours"`, `"Abyss Jewels"`). `"Weapons"` applies to every weapon class
  that has no entry of its own (`"Bows"`, `"Wands"`, ...).
- Each value is an ordered list of stat keys, most important first. The core
  search uses the **first 2 the item actually has**. A stat counts only when:
  - the item has it with a value above 0;
  - for totals, the total is at least the strict search's minimum (life 40,
    elemental resistance 30, chaos resistance 15, an attribute 40);
  - for a mod, its tier (advanced Ctrl+Alt+C text) is unknown or 1-3;
  - and it maps to a trade stat.
- An empty list means "no core search" for that class: strict, then relaxed.
- A class missing from the file uses the built-in default (the same as this
  file when it was shipped).
- Keys starting with `_` are ignored (comments).
- Unknown stat keys are dropped with a warning in the log. If the file is
  missing or isn't valid JSON of this shape, the built-in defaults are used
  and a warning is logged. The file is read once, the first time it's needed;
  restart the backend after editing it.

### Stat keys

| key | what it searches |
|---|---|
| `life` | `pseudo_total_life` (life plus 1 per 2 Strength) |
| `ele_res` | `pseudo_total_elemental_resistance` |
| `chaos_res` | `pseudo_total_chaos_resistance` |
| `str`, `dex`, `int` | `pseudo_total_strength` / `_dexterity` / `_intelligence` |
| `attributes` | the largest of the three attribute totals |
| `es` | Armour pieces showing Energy Shield: `armour_filters.es` (the displayed value). Otherwise a `+# to maximum Energy Shield`, then a `#% increased (maximum) Energy Shield` mod |
| `life_pct` | `#% increased maximum Life` |
| `movement_speed` | `#% increased Movement Speed` |
| `gem_levels` | `+# to Level of all ... Gems` |
| `spell_damage` | `#% increased Spell Damage` |
| `damage` | `#% increased (Physical / Elemental / Fire / Cold / Lightning / Chaos / Spell) Damage`, `#% increased Damage`, damage over time multipliers |
| `added_damage` | `Adds # to # <type> Damage` (to Attacks / to Spells) |
| `crit_multi` | `+#% to (Global) Critical Strike Multiplier` |
| `crit_chance` | `#% increased (Global) Critical Strike Chance (for Spells)` |
| `attack_speed` | `#% increased Attack Speed` |
| `cast_speed` | `#% increased Cast Speed` |
| `pdps`, `edps` | `weapon_filters.pdps` / `.edps` (weapons) |
| `best_dps` | the larger of `pdps` / `edps` |

A chosen stat that comes from a fractured mod also adds that mod's
`fractured.*` stat, as the strict search does. Each `min` is the item's value
rounded down (for `Adds # to #`, the average of the two).

## `strong_bases.json`: strong crafting bases

A price check flags an item as a **strong base type** (PROTOCOL "Price
check", `strong_base`) when its base and item level make it worth keeping
for crafting, whatever its price. Code: `Quicksilver.Pricing.StrongBases`
(loading and lookup); `Quicksilver.Pricing` adds the field to every
`price.result` that has an item.

Source: sections 1-3 of `shared/samples/price_overwrite.txt` (the owner's
PoE1 3.30 list), converted 2026-11-26. Section 4 (over-quality, ilvl
donors, fractured, influenced, cluster jewels) isn't base + item level data
and is not in this file.

### Format

```json
{
  "version": 1,
  "bases": [
    {"base_type": "Leviathan Gauntlets", "min_item_level": 85, "note": "Highest pure Armour"},
    {"base_type": "Simplex Amulet", "min_item_level": 0, "note": null},
    {"base_type": "Two-Stone Ring", "min_item_level": 85, "note": "Only if influenced or fractured",
     "requires": "influenced_or_fractured"}
  ]
}
```

- `base_type`: the base exactly as the game prints it (and as the trade
  site's item list has it). One record per base; no `A / B` entries.
- `min_item_level`: the lowest item level that counts. `0` means any item
  level ("Any ilvl" in the source list).
- `note`: a short reason shown to the user next to "Strong base type!";
  `null` for none.
- `requires` (optional): `"influenced_or_fractured"` means the item must
  also have an influence (Shaper, Elder, a Conqueror, Searing Exarch, Eater
  of Worlds) or be fractured. No other value is known; an entry with an
  unknown `requires` is dropped with a warning (rather than flagging items
  the condition was meant to exclude).
- `version` must be `1`. Keys starting with `_` are ignored (comments).

### Matching

- Normal, Magic and Rare items only; never uniques.
- Magic items: their name line mixes affixes and base, so the longest
  `base_type` from this file found inside the name is used. All names here
  were checked against the full trade item list (2026-11-23 download): every
  one exists, and no other non-unique base contains one of them except
  "Archon Kite Shield Piece", which is never a magic item.
- The lookup is in memory on the parsed item: no request, nothing slower.

### Errors

Bad entries (missing or empty `base_type`, a `min_item_level` that isn't a
whole number of 0 or more, a non-string `note`, unknown `requires`, a
repeated `base_type`) are dropped with a warning in the log. If the file is
missing or isn't valid JSON of this shape, no item is flagged and a warning
is logged; the backend never crashes over it. The file is read once, the
first time it's needed; restart the backend after editing it.
