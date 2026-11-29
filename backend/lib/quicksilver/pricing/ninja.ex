defmodule Quicksilver.Pricing.Ninja do
  @moduledoc """
  Pure matching of a parsed item against poe.ninja lines (ADR-004, PC-3,
  PC-9), and the confidence rule. Lines are what
  `Quicksilver.Integrations.item_prices/2` returns in `items` (exchange rows
  or stash lines, `Quicksilver.Integrations.Parser`).

  ## Matching rules, per kind

  | kind | rule |
  |---|---|
  | exchange kinds (currency, fragment, card, essence, ...) | `name` equals the item name |
  | unique kinds | `name` equals the item name (`Foulborn ` kept: poe.ninja lists Foulborn uniques under that name); an unidentified unique matches by `base_type` only when one unique name has that base. Then links: a 5- or 6-link item takes the line with those `links`, anything else the line without links. Foulborn items: the line whose required `mutated_modifiers` all appear among the item's mods, plus one of its `mutated_optional` (either/or) ones if it has any, compared as templates (`(1-34)%` matches `20%`); the line requiring the most mods wins; no described line fits → no match (trade API). Several lines still left: the most-listed one, `:ambiguous` |
  | gem | `name` equals the item name and `corrupted` agrees; the line with the item's `gem_level` (else the highest level below it: `:approx`), then the highest `gem_quality` bucket not above the item's (else the lowest: `:approx`) |
  | map kinds | a line named after the map base (`Blighted ` / `Blight-ravaged ` prefixed for those types; `(Tier N)` suffix ignored) with a matching or no `map_tier`; else the generic `"Map (Tier N)"` / `"Blighted Map (Tier N)"` line of the item's tier (verified line format, DATA_SOURCES 2026-11-23); unique maps match as uniques (their `"Map (Tier N)"` base is ignored) |
  | cluster_jewel | `base_type` equals the jewel size, `cluster_passives` equals the item's passive count, `name` equals the small-passive grant (`"Added Small Passive Skills grant: "` with or without); the highest `ilvl` bucket not above the item level |
  | base | `base_type` (or `name`) equals the base, `influences` equal the item's as a set; the highest `ilvl` bucket not above the item level (none below 82) |

  Several lines left after the rules (e.g. map series): the most-listed one,
  `:ambiguous`.

  ## Confidence (PC-9; thresholds recorded in DATA_SOURCES.md)

  From poe.ninja's `listing_count` (stash lines): **< 5 → low, 5–19 → medium,
  ≥ 20 → high**. Exchange rows have no listing count; their traded volume in
  units (`volume_chaos / chaos`) gets the same thresholds; with neither, `medium`.
  An `:approx` or `:ambiguous` match is always `low`.
  """

  alias Quicksilver.Items.Item
  alias Quicksilver.Pricing.Route

  @low_below 5
  @high_from 20

  @type quality :: :exact | :approx | :ambiguous

  @doc "Confidence thresholds: `{low_below, high_from}` (listings)."
  def thresholds, do: {@low_below, @high_from}

  @doc "Finds the line for `item` among the lines of `kind`."
  @spec match(Route.kind(), Item.t(), [map()]) :: {:ok, map(), quality()} | :no_match
  def match(kind, %Item{} = item, lines) when is_list(lines) do
    cond do
      Route.exchange_kind?(kind) -> exchange(item, lines)
      Route.unique_kind?(kind) -> unique(item, lines)
      kind == :gem -> gem(item, lines)
      kind in [:map, :blighted_map, :blight_ravaged_map] -> map(kind, item, lines)
      kind == :cluster_jewel -> cluster(item, lines)
      kind == :base -> base(item, lines)
      true -> by_name(item.name, lines)
    end
  end

  @doc """
  Exact-match filters for `Quicksilver.Integrations.item_prices/2` (`:name` /
  `:base_type`), so large types (`SkillGem`, `BaseType`) aren't copied whole.
  Map types are small and matched by tier, so they aren't filtered.
  """
  @spec filters(Route.kind(), Item.t()) :: keyword()
  def filters(kind, %Item{} = item) do
    cond do
      Route.exchange_kind?(kind) -> keep(name: item.name)
      Route.unique_kind?(kind) and item.name != nil -> keep(name: item.name)
      Route.unique_kind?(kind) -> keep(base_type: item.base_type)
      kind == :gem -> keep(name: item.name)
      kind == :cluster_jewel -> keep(base_type: item.base_type)
      kind == :base -> keep(name: item.base_type)
      true -> []
    end
  end

  defp keep(opts), do: Enum.reject(opts, fn {_k, v} -> v == nil end)

  @doc "`\"high\" | \"medium\" | \"low\"` for a matched line. See the moduledoc."
  @spec confidence(map(), quality()) :: String.t()
  def confidence(_line, quality) when quality in [:approx, :ambiguous], do: "low"

  def confidence(line, :exact) do
    case listing_count(line) || volume_units(line) do
      nil -> "medium"
      n when n < @low_below -> "low"
      n when n < @high_from -> "medium"
      _ -> "high"
    end
  end

  @doc "poe.ninja's listing count for a line, or nil (exchange rows have none)."
  @spec listing_count(map()) :: non_neg_integer() | nil
  def listing_count(line) do
    case Map.get(line, :listing_count) do
      n when is_integer(n) -> n
      _ -> nil
    end
  end

  defp volume_units(line) do
    with v when is_number(v) <- Map.get(line, :volume_chaos),
         c when is_number(c) and c > 0 <- Map.get(line, :chaos) do
      v / c
    else
      _ -> nil
    end
  end

  # --- Kinds ---------------------------------------------------------------------

  defp exchange(item, lines), do: by_name(item.name, lines)

  defp by_name(name, lines) do
    case Enum.filter(lines, &(&1.name == name)) do
      [] -> :no_match
      found -> pick(found, :exact)
    end
  end

  defp unique(%Item{name: nil, base_type: base} = item, lines) do
    candidates = Enum.filter(lines, &(Map.get(&1, :base_type) == base))

    case candidates |> Enum.map(& &1.name) |> Enum.uniq() do
      [name] -> unique(%{item | name: name}, candidates)
      _ -> :no_match
    end
  end

  defp unique(item, lines) do
    named =
      Enum.filter(lines, fn l ->
        l.name == item.name and same_base?(Map.get(l, :base_type), item.base_type)
      end)

    with [_ | _] <- named, [_ | _] = linked <- by_links(item, named) do
      case foulborn_variants(item, linked) do
        [] -> :no_match
        [line] -> {:ok, line, :exact}
        several -> pick(several, :ambiguous)
      end
    else
      _ -> :no_match
    end
  end

  # Unique maps carry a generic `"Map (Tier N)"` base on poe.ninja.
  defp same_base?(nil, _), do: true
  defp same_base?(_, nil), do: true
  defp same_base?(line_base, base), do: line_base == base or String.contains?(line_base, "(Tier ")

  # 5L/6L items take the line with those links; others the unlinked line.
  defp by_links(item, lines) do
    links = item.sockets && item.sockets.links
    unlinked = Enum.filter(lines, &(Map.get(&1, :links) in [nil, 0]))

    cond do
      is_integer(links) and links >= 5 ->
        case Enum.filter(lines, &(Map.get(&1, :links) == links)) do
          [] -> unlinked
          found -> found
        end

      unlinked != [] ->
        unlinked

      true ->
        lines
    end
  end

  # Foulborn variants differ by their mutated mods (poe.ninja
  # `mutated_modifiers`; the either/or ones are also in `mutated_optional`).
  # A line fits when every required (non-optional) text is among the item's
  # mods and, if it has optional ones, at least one of them is; texts are
  # compared as templates, so "(1-34)%" matches "20%". Of the lines that fit,
  # those requiring the most mods win (a "Culling Strike, Minimap Icons" item
  # isn't a plain "Culling Strike" one). Lines described but none fitting →
  # nothing (the item's variant isn't listed); no line described → unchanged.
  defp foulborn_variants(%Item{foulborn: true} = item, lines) do
    texts = MapSet.new(item.mods, &normalise/1)
    described = Enum.filter(lines, &match?([_ | _], Map.get(&1, :mutated_modifiers)))

    fitting =
      for l <- described, fits?(l, texts), do: {length(required(l)), l}

    cond do
      described == [] ->
        lines

      fitting == [] ->
        []

      true ->
        top = fitting |> Enum.map(&elem(&1, 0)) |> Enum.max()
        for {n, l} <- fitting, n == top, do: l
    end
  end

  defp foulborn_variants(_item, lines), do: lines

  defp fits?(line, texts) do
    optional = Map.get(line, :mutated_optional) || []

    Enum.all?(required(line), &MapSet.member?(texts, normalise(&1))) and
      (optional == [] or Enum.any?(optional, &MapSet.member?(texts, normalise(&1))))
  end

  defp required(line),
    do: (Map.get(line, :mutated_modifiers) || []) -- (Map.get(line, :mutated_optional) || [])

  defp gem(item, lines) do
    named =
      Enum.filter(lines, fn l ->
        l.name == item.name and Map.get(l, :corrupted) == true == item.corrupted
      end)

    level = (item.gem && item.gem.level) || 1
    quality = (item.gem && item.gem.quality) || 0

    with [_ | _] <- named,
         {:ok, at_level, q1} <- best_at_most(named, &gem_level/1, level),
         {:ok, at_quality, q2} <- best_at_most(at_level, &gem_quality/1, quality) do
      # Quality is bucketed by poe.ninja (0 / 20 / 23...): the highest bucket
      # not above the item's is the right line, so only "all buckets above"
      # counts as approximate.
      q2 =
        if q2 == :approx and Enum.all?(at_quality, &(gem_quality(&1) <= quality)),
          do: :exact,
          else: q2

      pick(at_quality, worst(q1, q2))
    else
      _ -> :no_match
    end
  end

  defp gem_level(l), do: Map.get(l, :gem_level) || 1
  defp gem_quality(l), do: Map.get(l, :gem_quality) || 0

  # The lines with the highest value of `get` not above `max` (:exact when
  # equal); if all are above, the lowest (:approx).
  defp best_at_most(lines, get, max) do
    {below, above} = Enum.split_with(lines, &(get.(&1) <= max))

    cond do
      below != [] ->
        top = below |> Enum.map(get) |> Enum.max()
        {:ok, Enum.filter(below, &(get.(&1) == top)), if(top == max, do: :exact, else: :approx)}

      above != [] ->
        low = above |> Enum.map(get) |> Enum.min()
        {:ok, Enum.filter(above, &(get.(&1) == low)), :approx}

      true ->
        :none
    end
  end

  # poe.ninja lists normal maps as generic "Map (Tier N)" lines and blighted
  # ones as "Blighted Map (Tier N)"; conqueror/guardian maps have their own
  # names. A line named after the map's base wins over the generic one.
  defp map(kind, item, lines) do
    base = item.base_type || ""

    {specific, generic} =
      case kind do
        :blighted_map -> {["Blighted " <> base], "Blighted Map"}
        :blight_ravaged_map -> {["Blight-ravaged " <> base], "Blight-ravaged Map"}
        :map -> {[base], "Map"}
      end

    tier = item.map && item.map.tier
    tier_ok? = fn l -> Map.get(l, :map_tier) in [nil, tier] end

    by_base = Enum.filter(lines, &(strip_tier(&1.name) in specific and tier_ok?.(&1)))

    by_tier =
      Enum.filter(lines, fn l ->
        strip_tier(l.name) == generic and is_integer(tier) and Map.get(l, :map_tier) == tier
      end)

    cond do
      by_base != [] -> pick(by_base, :exact)
      by_tier != [] -> pick(by_tier, :exact)
      true -> :no_match
    end
  end

  defp strip_tier(name), do: String.replace(name, ~r/\s*\(Tier \d+\)$/, "")

  defp cluster(%Item{cluster: %{passives: n, small_passive_grants: grants}} = item, lines) do
    grant_names =
      Enum.flat_map(grants, &[&1, "Added Small Passive Skills grant: " <> &1])

    found =
      Enum.filter(lines, fn l ->
        Map.get(l, :base_type) in [nil, item.base_type] and
          Map.get(l, :cluster_passives) in [nil, n] and l.name in grant_names
      end)

    by_ilvl(found, item.item_level)
  end

  defp cluster(_item, _lines), do: :no_match

  defp base(item, lines) do
    influences = item.influences |> Enum.map(&influence_name/1) |> Enum.sort()

    found =
      Enum.filter(lines, fn l ->
        (Map.get(l, :base_type) == item.base_type or l.name == item.base_type) and
          Enum.sort(Map.get(l, :influences) || []) == influences
      end)

    by_ilvl(found, item.item_level)
  end

  # Lines carry an item-level bucket: take the highest bucket not above the
  # item's level. Lines without `ilvl` match any level.
  defp by_ilvl([], _ilvl), do: :no_match

  defp by_ilvl(lines, ilvl) do
    {bucketed, plain} = Enum.split_with(lines, &is_integer(Map.get(&1, :ilvl)))

    eligible = Enum.filter(bucketed, &(is_integer(ilvl) and &1.ilvl <= ilvl))

    cond do
      eligible != [] ->
        top = eligible |> Enum.map(& &1.ilvl) |> Enum.max()
        pick(Enum.filter(eligible, &(&1.ilvl == top)), :exact)

      plain != [] ->
        pick(plain, :exact)

      true ->
        :no_match
    end
  end

  # poe.ninja influence names as in its BaseType variants ("Shaper/Hunter").
  defp influence_name(:searing_exarch), do: "Searing Exarch"
  defp influence_name(:eater_of_worlds), do: "Eater of Worlds"
  defp influence_name(atom), do: atom |> Atom.to_string() |> String.capitalize()

  # One line: as given. Several: the most-listed one, ambiguous.
  defp pick([line], quality), do: {:ok, line, quality}

  defp pick(lines, _quality),
    do: {:ok, Enum.max_by(lines, &(listing_count(&1) || 0)), :ambiguous}

  defp worst(a, b) when :exact == a and :exact == b, do: :exact
  defp worst(_, _), do: :approx

  # Mod text with every number (and poe.ninja "(a-b)" range) replaced by "#".
  defp normalise(%{text: text}), do: normalise(text)

  defp normalise(text) when is_binary(text) do
    text
    |> String.replace(~r/\(-?\d+(?:\.\d+)?-\d+(?:\.\d+)?\)/, "#")
    |> String.replace(~r/\d+(?:\.\d+)?/, "#")
    |> String.downcase()
  end

  defp normalise(_), do: ""
end
