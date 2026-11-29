defmodule Quicksilver.Pricing.TradeQuery do
  @moduledoc """
  Pure construction of a trade search body for a parsed item (PC-4, PC-9).

  `build/4` takes the item, the trade static data groups
  (`Quicksilver.Integrations.trade_static(:stats)` and `(:items)`, either may
  be `nil` when unavailable) and a mode, and returns `{body, info}`:

    * `body`: `%{"query" => ..., "sort" => %{"price" => "asc"}}`, with
      `status: online`.
    * `info`: `%{matched: [stat ids], unmatched: [mod texts], mode: :strict |
      :relaxed}` for logging (gear also has `dropped`).

  Modes (PC-4, changed 2026-11-24): `:strict` and `:relaxed` (below).
  `build/3` (mode `:default`) is `:strict` for rare gear (`strict?/1`) and
  `:relaxed` for everything else; `:strict` on an item that isn't rare gear
  builds the relaxed query, since strictness is only defined for gear.
  `core/4` builds the middle search (below). `Quicksilver.Pricing` runs
  strict, then core, then relaxed, each only when the one before came up
  short.

  ## What goes into the query

  | item | query |
  |---|---|
  | rare / magic | `type` = base (magic: the longest non-unique base of the trade item list contained in the name); rarity; the stats below |
  | unique | `name` (without `Foulborn `: the trade item list has no Foulborn names) + `type`; rarity `unique`; a Foulborn item's mutated mods (advanced text) as explicit stats when they map to one |
  | gem | transfigured (the trade item list has its name as `text` with a `disc`): `type: {option: base, discriminator: disc}`; else `type` = name; `gem_level` and `quality` minimums |
  | map | `type` = map base; `map_tier`; `map_blighted` / `map_uberblighted` |
  | everything else (currency, cards, fragments, bases) | `type` = name or base |

  Flasks (normal / magic) also get `misc_filters.ilvl.min` = the item level
  (item level gates flask mod tiers), and a magic flask searches all of its
  explicit and enchant mods instead of the gear rules below.

  Plus, where they apply: links >= 5 (`socket_filters.links.min`) and the
  item's `corrupted` state (rares, uniques, gems).

  ## Stats for rares and magic items (QA Q2 M1: a query that finds listings)

    1. **Pseudo totals.** Life, Strength / Dexterity / Intelligence (also "all
       Attributes" and hybrids), elemental and chaos resistances from every mod
       kind (explicit, implicit, crafted, fractured) are summed and searched as
       `pseudo.pseudo_total_*`: total life (the site's total counts 1 life per
       2 Strength), total elemental resistance, total chaos resistance, each
       attribute. Only totals that matter are searched: life >= 40, elemental
       resistance >= 30, chaos resistance >= 15, an attribute >= 40.
    2. **Value mods.** Other explicit / fractured mods are searched only if on
       the value list (`@value_stats`: movement speed, gem levels, damage, crit,
       attack/cast speed, % life/ES/mana, added damage, damage over time
       multipliers) and, when advanced text gives the tier, it is 1-3. Filler
       (flat armour, stun duration, crafted mods, ...) is left out.
    3. **Rare cluster jewels**: their enchants and explicit mods (the notables).
    4. **Relaxed** (magic items, rare cluster jewels, other rares, and the
       fallback search for rare gear): each `min` is 80% of the item's value,
       rounded down. With more than 3 filters the group is
       `{"type": "count", "value": {"min": n - 1}}` (any n - 1 of them), else
       `"and"`. This is the whole query as it was before 2026-11-24.

  ## Strict: rare gear (owner request 2026-11-24)

  Rare weapons, armour, jewellery (quivers included) and jewels (`strict?/1`;
  not cluster jewels), so that a T1 item is compared with T1 items rather than
  with anything that has 80% of any n - 1 of its stats:

    * The same stat selection as above, but every `min` is **90%** of the
      item's value (rounded down) and the group is always **`"and"`**.
    * A **fractured** mod folded into a searched pseudo total stays in the
      total, and its `fractured.*` stat is added too (min 90%) when the mod
      maps to one, so fractured items are compared with fractured items.
      (Fractured value mods are searched by their `fractured.*` id anyway.)
    * Armour pieces: `armour_filters` `ar` / `ev` / `es` min = 90% of the
      displayed (augmented) Armour / Evasion Rating / Energy Shield
      (`Item.defences`), for each one the item shows.
    * Weapons: `weapon_filters` `pdps` / `edps` min = 90% of the physical /
      elemental DPS as the trade site computes it (`Item.weapon`: average of
      each displayed range × attacks per second), each only when > 0.
    * Links, corrupted, base `type` and rarity as in the relaxed query.

  ## Core: the item's 2 key stats at 100% (owner request 2026-11-25)

  `core/4` builds the middle search of the ladder: the same base `type`,
  rarity, corrupted state and links as strict, plus the item's **2
  highest-priority stats at 100%** of the item's value (rounded down), in one
  `"and"` group. The order per item class is data
  (`priv/pricing/core_priorities.json`, `Quicksilver.Pricing.CorePriorities`;
  stat keys in `priv/pricing/README.md`). A stat counts only if the item has
  it above 0, a pseudo total only at or above the minimums above, and a mod
  only with an unknown tier or tier 1-3. A chosen stat from a fractured mod
  also adds the mod's `fractured.*` stat. Defences / DPS are searched only
  when they are a chosen stat (`es` on an armour piece showing Energy Shield,
  `pdps` / `edps` / `best_dps`). `nil` when the item has no priority stat.

  `Quicksilver.Pricing` makes **at most 3 searches + 1 fetch** per check
  (PC-4): strict; core only after strict found < 2; relaxed only after core
  found nothing (or was skipped). Nothing else is ever searched
  automatically (NFR-API-4).

  ## Mod text -> stat id

  Numbers in the mod text are replaced by `#` (`"+46% to Cold Resistance"` ->
  `"+#% to Cold Resistance"`; a minus sign stays in the text and makes the
  value negative, so it gets no `min`) and looked up among the stat entries of
  the mod's kind (`explicit`, `fractured`, `enchant`). Entries with options
  (e.g. `"Added Small Passive Skills grant: #"`) are matched with each
  option's text in place of `#`. Mods without a stat entry are skipped
  (`info.unmatched`); value-list misses are in `info.dropped`.
  """

  alias Quicksilver.Items.Item
  alias Quicksilver.Pricing.CorePriorities

  @min_fraction 0.8
  @strict_fraction 0.9
  @count_above 3

  # Rare gear searched strict-first (PC-4): weapons, armour, jewellery
  # (quivers included), jewels. By the `Item Class:` line.
  @gear_classes MapSet.new([
                  "Bows",
                  "Claws",
                  "Daggers",
                  "Rune Daggers",
                  "One Hand Axes",
                  "One Hand Maces",
                  "One Hand Swords",
                  "Thrusting One Hand Swords",
                  "Sceptres",
                  "Staves",
                  "Warstaves",
                  "Two Hand Axes",
                  "Two Hand Maces",
                  "Two Hand Swords",
                  "Wands",
                  "Body Armours",
                  "Boots",
                  "Gloves",
                  "Helmets",
                  "Shields",
                  "Amulets",
                  "Rings",
                  "Belts",
                  "Quivers",
                  "Jewels",
                  "Abyss Jewels"
                ])
  @stat_kinds %{explicit: "explicit", fractured: "fractured", enchant: "enchant"}

  # Pseudo totals: {key, pseudo stat id, smallest total worth searching}.
  @pseudo [
    {:life, "pseudo.pseudo_total_life", 40},
    {:ele, "pseudo.pseudo_total_elemental_resistance", 30},
    {:chaos, "pseudo.pseudo_total_chaos_resistance", 15},
    {:str, "pseudo.pseudo_total_strength", 40},
    {:dex, "pseudo.pseudo_total_dexterity", 40},
    {:int, "pseudo.pseudo_total_intelligence", 40}
  ]

  @attrs %{"Strength" => :str, "Dexterity" => :dex, "Intelligence" => :int}

  # Explicit mod templates worth a filter of their own.
  @value_stats [
    ~r/^#% increased Movement Speed$/,
    ~r/^\+# to Level of all .*Gems$/,
    ~r/^#% increased (Spell|Physical|Elemental|Fire|Cold|Lightning|Chaos) Damage$/,
    ~r/^#% increased Damage$/,
    ~r/^#% increased Elemental Damage with Attack Skills$/,
    ~r/^\+#% to (Global )?Critical Strike Multiplier$/,
    ~r/^#% increased (Global )?Critical Strike Chance( for Spells)?$/,
    ~r/^#% increased (Attack|Cast) Speed$/,
    ~r/^#% increased maximum (Life|Energy Shield|Mana)$/,
    ~r/^#% increased Energy Shield$/,
    ~r/^\+# to maximum Energy Shield$/,
    ~r/^Adds # to # (Physical|Fire|Cold|Lightning|Chaos) Damage( to Attacks| to Spells)?$/,
    ~r/^\+#% to (Fire |Cold |Lightning |Chaos |Physical )?Damage over Time Multiplier$/
  ]

  @doc """
  True for rare gear, which is searched strict-first (PC-4): a rare (not a
  cluster jewel) whose item class is a weapon, armour piece, jewellery or
  jewel.
  """
  @spec strict?(Item.t()) :: boolean()
  def strict?(%Item{rarity: :rare, cluster: nil, item_class: class}) when is_binary(class),
    do: MapSet.member?(@gear_classes, class)

  def strict?(%Item{}), do: false

  @doc """
  Builds the search body. `mode`: `:default` (strict for rare gear, else
  relaxed), `:strict` or `:relaxed`. See the moduledoc.
  """
  @spec build(Item.t(), [map()] | nil, [map()] | nil, :default | :strict | :relaxed) ::
          {map(), map()}
  def build(%Item{} = item, stats_groups, items_groups, mode \\ :default)
      when mode in [:default, :strict, :relaxed] do
    mode = if mode != :relaxed and strict?(item), do: :strict, else: :relaxed
    index = stat_index(stats_groups)
    {stats, info} = stat_filters(item, index, pseudo_ids(stats_groups), mode)

    query =
      %{"status" => %{"option" => "online"}}
      |> put_identity(item, items_groups)
      |> put_filters(item)
      |> put_strict_filters(item, mode)
      |> put_stats(stats, mode)

    {%{"query" => query, "sort" => %{"price" => "asc"}}, Map.put(info, :mode, mode)}
  end

  # --- Core search ---------------------------------------------------------------------

  @core_count 2

  # Pseudo stat keys (priorities file) -> fold keys.
  @core_pseudo %{
    life: :life,
    ele_res: :ele,
    chaos_res: :chaos,
    str: :str,
    dex: :dex,
    int: :int
  }

  # Mod-based stat keys -> templates (after numbers become "#").
  @core_mods %{
    es: [
      ~r/^\+# to maximum Energy Shield$/,
      ~r/^#% increased maximum Energy Shield$/,
      ~r/^#% increased Energy Shield$/
    ],
    life_pct: [~r/^#% increased maximum Life$/],
    movement_speed: [~r/^#% increased Movement Speed$/],
    gem_levels: [~r/^\+# to Level of all .*Gems$/],
    spell_damage: [~r/^#% increased Spell Damage$/],
    damage: [
      ~r/^#% increased (Spell|Physical|Elemental|Fire|Cold|Lightning|Chaos) Damage$/,
      ~r/^#% increased Damage$/,
      ~r/^\+#% to (Fire |Cold |Lightning |Chaos |Physical )?Damage over Time Multiplier$/
    ],
    added_damage: [
      ~r/^Adds # to # (Physical|Fire|Cold|Lightning|Chaos) Damage( to Attacks| to Spells)?$/
    ],
    crit_multi: [~r/^\+#% to (Global )?Critical Strike Multiplier$/],
    crit_chance: [~r/^#% increased (Global )?Critical Strike Chance( for Spells)?$/],
    attack_speed: [~r/^#% increased Attack Speed$/],
    cast_speed: [~r/^#% increased Cast Speed$/]
  }

  @doc """
  The core search body for rare gear (see the moduledoc): `{body, info}`
  with `info.keys` = the chosen stat keys, or `nil` when the item isn't rare
  gear or has no priority stat to search.
  """
  @spec core(Item.t(), [map()] | nil, [map()] | nil, CorePriorities.t()) :: {map(), map()} | nil
  def core(%Item{} = item, stats_groups, items_groups, priorities) do
    if strict?(item) do
      {totals, rest, folded} = fold(item.mods)

      c = %{
        item: item,
        index: stat_index(stats_groups),
        pseudo: pseudo_ids(stats_groups),
        totals: totals,
        rest: rest,
        folded: folded
      }

      case choose(CorePriorities.keys_for(priorities, item.item_class), c) do
        [] -> nil
        picks -> {core_body(item, items_groups, picks, c), core_info(picks)}
      end
    end
  end

  # The first @core_count keys that resolve, one per searched id.
  defp choose(keys, c) do
    Enum.reduce_while(keys, [], fn key, picks ->
      case resolve(key, c) do
        nil ->
          {:cont, picks}

        pick ->
          picks =
            if Enum.any?(picks, &(&1.id == pick.id)), do: picks, else: picks ++ [pick]

          if length(picks) >= @core_count, do: {:halt, picks}, else: {:cont, picks}
      end
    end)
  end

  defp core_body(item, items_groups, picks, c) do
    query =
      %{"status" => %{"option" => "online"}}
      |> put_identity(item, items_groups)
      |> put_filters(item)

    query =
      Enum.reduce(picks, query, fn
        %{filter: {group, key, min}}, q -> put_filter(q, group, key, %{"min" => min})
        _stat, q -> q
      end)

    stats = for %{stat: stat} <- picks, do: stat

    {fractured, _info} =
      picks
      |> Enum.flat_map(&Map.get(&1, :mods, []))
      |> Enum.filter(&(&1.kind == :fractured))
      |> mapped(c.index, 1.0)

    filters = Enum.uniq_by(stats ++ fractured, & &1["id"])
    %{"query" => put_stats(query, filters, :strict), "sort" => %{"price" => "asc"}}
  end

  defp core_info(picks) do
    %{
      mode: :core,
      keys: Enum.map(picks, & &1.key),
      matched: Enum.map(picks, & &1.id),
      unmatched: []
    }
  end

  # A stat key -> nil | %{key, id, value, stat: filter | filter: {group, key, min}, mods}
  defp resolve(key, c) when is_map_key(@core_pseudo, key) do
    fold_key = Map.fetch!(@core_pseudo, key)
    {^fold_key, id, at_least} = List.keyfind(@pseudo, fold_key, 0)
    value = pseudo_value(fold_key, c.totals)

    if MapSet.member?(c.pseudo, id) and value > 0 and value >= at_least do
      mods = for {mod, keys} <- c.folded, fold_key in keys, do: mod

      %{
        key: key,
        id: id,
        value: value,
        stat: %{"id" => id, "value" => %{"min" => floor_num(value)}},
        mods: mods
      }
    end
  end

  defp resolve(:attributes, c) do
    [:str, :dex, :int]
    |> Enum.map(&resolve(&1, c))
    |> Enum.reject(&is_nil/1)
    |> Enum.max_by(& &1.value, fn -> nil end)
  end

  defp resolve(key, %{item: %Item{weapon: %{} = w}}) when key in [:pdps, :edps] do
    value = if key == :pdps, do: w.physical_dps, else: w.elemental_dps
    name = Atom.to_string(key)

    if is_number(value) and value > 0,
      do: %{
        key: key,
        id: "weapon_filters." <> name,
        value: value,
        filter: {"weapon_filters", name, floor_num(value)}
      }
  end

  defp resolve(key, _c) when key in [:pdps, :edps], do: nil

  defp resolve(:best_dps, c) do
    [:pdps, :edps]
    |> Enum.map(&resolve(&1, c))
    |> Enum.reject(&is_nil/1)
    |> Enum.max_by(& &1.value, fn -> nil end)
  end

  # An armour piece showing Energy Shield: the displayed value.
  defp resolve(:es, %{item: %Item{defences: %{energy_shield: es}}})
       when is_integer(es) and es > 0,
       do: %{key: :es, id: "armour_filters.es", value: es, filter: {"armour_filters", "es", es}}

  defp resolve(key, c) when is_map_key(@core_mods, key) do
    templates = Map.fetch!(@core_mods, key)

    Enum.find_value(c.rest, fn mod ->
      with true <- mod.kind in [:explicit, :fractured],
           true <- mod.tier == nil or mod.tier <= 3,
           t = template(mod.text),
           true <- Enum.any?(templates, &Regex.match?(&1, t)),
           %{"value" => %{"min" => min}} = filter when min > 0 <-
             stat_filter(mod, c.index, 1.0) do
        %{key: key, id: filter["id"], value: min, stat: filter}
      else
        _ -> nil
      end
    end)
  end

  defp resolve(_key, _c), do: nil

  # --- Identity: name / type / rarity ---------------------------------------------

  defp put_identity(q, %Item{rarity: :rare} = item, _items) do
    q |> put_type(item.base_type) |> put_type_filter("rarity", %{"option" => "rare"})
  end

  defp put_identity(q, %Item{rarity: :magic} = item, items) do
    base = item.base_type || magic_base(item.name, items)
    q |> put_type(base) |> put_type_filter("rarity", %{"option" => "magic"})
  end

  # Foulborn uniques are listed under the plain unique name (the trade item
  # list has no "Foulborn" names; checked against /items 2026-11-23).
  defp put_identity(q, %Item{rarity: :unique} = item, _items) do
    name = if item.name, do: String.replace_prefix(item.name, "Foulborn ", "")

    q
    |> then(&if name, do: Map.put(&1, "name", name), else: &1)
    |> put_type(item.base_type)
    |> put_type_filter("rarity", %{"option" => "unique"})
  end

  # Transfigured gems: the trade item list has `{type: base, text: name,
  # disc}` (Lightning Tendrils of Eccentricity = Lightning Tendrils / alt_x);
  # the search takes the base plus the discriminator.
  defp put_identity(q, %Item{rarity: :gem} = item, items) do
    case transfigured(item.name, items) do
      {base, disc} -> Map.put(q, "type", %{"option" => base, "discriminator" => disc})
      nil -> put_type(q, item.name)
    end
  end

  defp put_identity(q, %Item{map: %{}} = item, _items), do: put_type(q, item.base_type)

  defp put_identity(q, %Item{rarity: r} = item, _items) when r in [:currency, :divination_card],
    do: put_type(q, item.name)

  defp put_identity(q, item, _items), do: put_type(q, item.base_type || item.name)

  defp put_type(q, nil), do: q
  defp put_type(q, type), do: Map.put(q, "type", type)

  # The longest non-unique base type contained in a magic item's name.
  defp magic_base(name, groups) when is_binary(name) and is_list(groups) do
    groups
    |> Enum.flat_map(& &1.entries)
    |> Enum.filter(&(not &1.unique and is_binary(&1.type) and String.contains?(name, &1.type)))
    |> Enum.map(& &1.type)
    |> Enum.max_by(&String.length/1, fn -> nil end)
  end

  defp magic_base(_name, _groups), do: nil

  defp transfigured(name, groups) when is_binary(name) and is_list(groups) do
    Enum.find_value(groups, fn g ->
      Enum.find_value(g.entries, fn e ->
        if e.text == name and is_binary(e.disc) and is_binary(e.type), do: {e.type, e.disc}
      end)
    end)
  end

  defp transfigured(_name, _groups), do: nil

  # --- Filters -----------------------------------------------------------------------

  defp put_filters(q, item) do
    q
    |> put_links(item)
    |> put_corrupted(item)
    |> put_gem(item)
    |> put_map(item)
    |> put_item_level(item)
  end

  # Flasks: item level decides which mod tiers can roll (and what a crafting
  # base is worth), so listings must be at least the item's level.
  defp put_item_level(q, %Item{item_level: ilvl, rarity: r} = item)
       when is_integer(ilvl) and r in [:normal, :magic] do
    if flask?(item),
      do: put_filter(q, "misc_filters", "ilvl", %{"min" => ilvl}),
      else: q
  end

  defp put_item_level(q, _item), do: q

  defp flask?(%Item{item_class: c}) when is_binary(c), do: String.ends_with?(c, "Flasks")
  defp flask?(_item), do: false

  defp put_links(q, %Item{sockets: %{links: links}}) when links >= 5,
    do: put_filter(q, "socket_filters", "links", %{"min" => links})

  defp put_links(q, _item), do: q

  defp put_corrupted(q, %Item{rarity: r, corrupted: c}) when r in [:rare, :unique, :gem],
    do: put_filter(q, "misc_filters", "corrupted", %{"option" => to_string(c)})

  defp put_corrupted(q, _item), do: q

  defp put_gem(q, %Item{gem: %{level: level} = gem}) do
    q
    |> then(
      &if level, do: put_filter(&1, "misc_filters", "gem_level", %{"min" => level}), else: &1
    )
    |> then(
      &if gem.quality,
        do: put_filter(&1, "misc_filters", "quality", %{"min" => gem.quality}),
        else: &1
    )
  end

  defp put_gem(q, _item), do: q

  defp put_map(q, %Item{map: %{tier: tier} = map}) do
    q
    |> then(
      &if tier,
        do: put_filter(&1, "map_filters", "map_tier", %{"min" => tier, "max" => tier}),
        else: &1
    )
    |> then(
      &if map.blighted,
        do: put_filter(&1, "map_filters", "map_blighted", %{"option" => "true"}),
        else: &1
    )
    |> then(
      &if map.blight_ravaged,
        do: put_filter(&1, "map_filters", "map_uberblighted", %{"option" => "true"}),
        else: &1
    )
  end

  defp put_map(q, _item), do: q

  # Strict only: defences (armour pieces) and DPS (weapons) at 90%.
  defp put_strict_filters(q, item, :strict) do
    q
    |> put_min_filter("armour_filters", "ar", item.defences && item.defences.armour)
    |> put_min_filter("armour_filters", "ev", item.defences && item.defences.evasion)
    |> put_min_filter("armour_filters", "es", item.defences && item.defences.energy_shield)
    |> put_min_filter("weapon_filters", "pdps", item.weapon && item.weapon.physical_dps)
    |> put_min_filter("weapon_filters", "edps", item.weapon && item.weapon.elemental_dps)
  end

  defp put_strict_filters(q, _item, :relaxed), do: q

  defp put_min_filter(q, group, key, value) when is_number(value) and value > 0,
    do: put_filter(q, group, key, %{"min" => floor_num(value * @strict_fraction)})

  defp put_min_filter(q, _group, _key, _value), do: q

  defp put_type_filter(q, key, value), do: put_filter(q, "type_filters", key, value)

  defp put_filter(q, group, key, value) do
    filters = Map.get(q, "filters", %{})
    group_map = Map.get(filters, group, %{"filters" => %{}})
    group_map = put_in(group_map, ["filters", key], value)
    Map.put(q, "filters", Map.put(filters, group, group_map))
  end

  defp put_stats(q, [], _mode), do: q

  defp put_stats(q, filters, :relaxed) when length(filters) > @count_above do
    group = %{"type" => "count", "value" => %{"min" => length(filters) - 1}, "filters" => filters}
    Map.put(q, "stats", [group])
  end

  defp put_stats(q, filters, _mode),
    do: Map.put(q, "stats", [%{"type" => "and", "filters" => filters}])

  # --- Stats ---------------------------------------------------------------------------

  defp stat_filters(%Item{rarity: r, cluster: %{}} = item, index, _pseudo, _mode)
       when r in [:rare, :magic] do
    item.mods
    |> Enum.filter(&(&1.kind in [:explicit, :fractured, :enchant]))
    |> mapped(index, @min_fraction)
  end

  # Magic flasks: every explicit mod matters (a flask has at most two), plus
  # enchants; the value list and pseudo totals don't apply.
  defp stat_filters(%Item{rarity: :magic} = item, index, pseudo, mode) do
    if flask?(item) do
      item.mods
      |> Enum.filter(&(&1.kind in [:explicit, :fractured, :enchant]))
      |> mapped(index, @min_fraction)
    else
      gear_stat_filters(item, index, pseudo, mode)
    end
  end

  defp stat_filters(%Item{rarity: :rare} = item, index, pseudo, mode),
    do: gear_stat_filters(item, index, pseudo, mode)

  defp stat_filters(%Item{rarity: :unique, foulborn: true} = item, index, _pseudo, _mode),
    do: foulborn_stat_filters(item, index)

  defp stat_filters(_item, _index, _pseudo, _mode), do: {[], %{matched: [], unmatched: []}}

  defp gear_stat_filters(item, index, pseudo, mode) do
    fraction = if mode == :strict, do: @strict_fraction, else: @min_fraction
    {totals, rest, folded} = fold(item.mods)

    searched =
      for {key, id, at_least} <- @pseudo,
          MapSet.member?(pseudo, id),
          value = pseudo_value(key, totals),
          value >= at_least,
          do: {key, %{"id" => id, "value" => %{"min" => floor_num(value * fraction)}}}

    pseudo_filters = Enum.map(searched, &elem(&1, 1))
    fractured_filters = fractured_filters(mode, folded, searched, index, fraction)

    {kept, dropped} =
      Enum.split_with(rest, &(&1.kind in [:explicit, :fractured] and valuable?(&1)))

    {filters, info} = mapped(kept, index, fraction)
    filters = Enum.uniq_by(pseudo_filters ++ fractured_filters ++ filters, & &1["id"])

    {filters,
     info
     |> Map.put(:matched, Enum.map(filters, & &1["id"]))
     |> Map.put(:dropped, Enum.map(dropped, & &1.text))}
  end

  # Strict: a fractured mod folded into a searched pseudo total also gets its
  # own fractured.* stat (when it maps to one), so fractured items are
  # compared with fractured items. The mod stays in the total as well.
  defp fractured_filters(:strict, folded, searched, index, fraction) do
    keys = MapSet.new(searched, &elem(&1, 0))

    {filters, _info} =
      folded
      |> Enum.filter(fn {mod, mod_keys} ->
        mod.kind == :fractured and Enum.any?(mod_keys, &MapSet.member?(keys, &1))
      end)
      |> Enum.map(&elem(&1, 0))
      |> mapped(index, fraction)

    filters
  end

  defp fractured_filters(:relaxed, _folded, _searched, _index, _fraction), do: []

  # A Foulborn unique: its mutated mods, when they map to explicit stats.
  defp foulborn_stat_filters(item, index) do
    item.mods
    |> Enum.filter(&(&1.mutated and &1.kind == :explicit))
    |> mapped(index, @min_fraction)
  end

  defp mapped(mods, index, fraction) do
    {filters, unmatched} =
      Enum.reduce(mods, {[], []}, fn mod, {acc, missing} ->
        case stat_filter(mod, index, fraction) do
          nil -> {acc, [mod.text | missing]}
          filter -> {[filter | acc], missing}
        end
      end)

    filters = filters |> Enum.reverse() |> Enum.uniq_by(& &1["id"])
    {filters, %{matched: Enum.map(filters, & &1["id"]), unmatched: Enum.reverse(unmatched)}}
  end

  defp valuable?(mod) do
    t = template(mod.text)
    (mod.tier == nil or mod.tier <= 3) and Enum.any?(@value_stats, &Regex.match?(&1, t))
  end

  # Sums life / attributes / resistances over all mod kinds; returns the
  # totals, the mods that weren't folded, and the folded mods with the totals
  # they went into (`{mod, [key]}`), both in order.
  defp fold(mods) do
    {totals, rest, folded} =
      Enum.reduce(mods, {%{}, [], []}, fn mod, {totals, rest, folded} ->
        case fold_one(mod.text) do
          [] ->
            {totals, [mod | rest], folded}

          parts ->
            keys = Enum.map(parts, &elem(&1, 0))
            {Enum.reduce(parts, totals, &add/2), rest, [{mod, keys} | folded]}
        end
      end)

    {totals, Enum.reverse(rest), Enum.reverse(folded)}
  end

  defp add({key, value}, totals), do: Map.update(totals, key, value, &(&1 + value))

  @attr "(Strength|Dexterity|Intelligence)"
  @ele "(Fire|Cold|Lightning)"

  defp fold_one(text) do
    cond do
      m = Regex.run(~r/^\+(\d+) to maximum Life$/, text) ->
        [{:life, int(m)}]

      m = Regex.run(~r/^\+(\d+) to all Attributes$/, text) ->
        [{:str, int(m)}, {:dex, int(m)}, {:int, int(m)}]

      m = Regex.run(~r/^\+(\d+) to #{@attr} and #{@attr}$/, text) ->
        [{@attrs[Enum.at(m, 2)], int(m)}, {@attrs[Enum.at(m, 3)], int(m)}]

      m = Regex.run(~r/^\+(\d+) to #{@attr}$/, text) ->
        [{@attrs[Enum.at(m, 2)], int(m)}]

      m = Regex.run(~r/^\+(\d+)% to all Elemental Resistances$/, text) ->
        [{:ele, 3 * int(m)}]

      m = Regex.run(~r/^\+(\d+)% to #{@ele} and #{@ele} Resistances$/, text) ->
        [{:ele, 2 * int(m)}]

      m = Regex.run(~r/^\+(\d+)% to #{@ele} and Chaos Resistances$/, text) ->
        [{:ele, int(m)}, {:chaos, int(m)}]

      m = Regex.run(~r/^\+(\d+)% to #{@ele} Resistance$/, text) ->
        [{:ele, int(m)}]

      m = Regex.run(~r/^\+(\d+)% to Chaos Resistance$/, text) ->
        [{:chaos, int(m)}]

      true ->
        []
    end
  end

  defp int([_, n | _]), do: String.to_integer(n)

  # The trade site's total life counts 1 life per 2 Strength.
  defp pseudo_value(:life, t), do: Map.get(t, :life, 0) + div(Map.get(t, :str, 0), 2)
  defp pseudo_value(key, t), do: Map.get(t, key, 0)

  defp pseudo_ids(groups) when is_list(groups) do
    for g <- groups, e <- g.entries, e.type == "pseudo", into: MapSet.new(), do: e.id
  end

  defp pseudo_ids(_), do: MapSet.new()

  defp stat_filter(mod, index, fraction) do
    type = Map.fetch!(@stat_kinds, mod.kind)

    case Map.get(index, {type, mod.text}) do
      {id, option} ->
        %{"id" => id, "value" => %{"option" => option}}

      # A fixed-text stat (no number, e.g. a flask enchant "Used when you
      # become Frozen", or a cluster jewel's "...|26" id): matched as is.
      id when is_binary(id) ->
        %{"id" => id}

      nil ->
        case Map.get(index, {type, template(mod.text)}) do
          nil -> nil
          id -> put_min(%{"id" => id}, mod.text, fraction)
        end
    end
  end

  defp put_min(filter, text, fraction) do
    case numbers(text) do
      [] ->
        filter

      nums ->
        value = Enum.sum(nums) / length(nums)

        if value > 0,
          do: Map.put(filter, "value", %{"min" => floor_num(value * fraction)}),
          else: filter
    end
  end

  defp floor_num(v) when v >= 1, do: trunc(Float.floor(v * 1.0))
  defp floor_num(v), do: Float.floor(v * 1.0, 2)

  @doc false
  # The numbers in a mod text, signed ("-10% to ..." -> -10.0).
  def numbers(text) do
    for [n] <- Regex.scan(~r/-?\d+(?:\.\d+)?/, text) do
      {f, _} = Float.parse(n)
      f
    end
  end

  @doc false
  # Mod text → stat template: every number becomes "#".
  def template(text), do: String.replace(text, ~r/\d+(?:\.\d+)?/, "#")

  # {stat type, text} → id, and {stat type, option text} → {id, option id}.
  defp stat_index(groups) when is_list(groups) do
    types = Map.values(@stat_kinds)

    for group <- groups,
        entry <- group.entries,
        entry.type in types and is_binary(entry.text),
        pair <- index_pairs(entry),
        into: %{},
        do: pair
  end

  defp stat_index(_), do: %{}

  defp index_pairs(%{options: [_ | _] = options} = e) do
    for o <- options, is_binary(o.text) do
      {{e.type, String.replace(e.text, "#", o.text)}, {e.id, o.id}}
    end
  end

  defp index_pairs(e), do: [{{e.type, e.text}, e.id}]
end
