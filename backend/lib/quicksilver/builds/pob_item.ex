defmodule Quicksilver.Builds.PobItem do
  @moduledoc """
  Rewrites an item as Path of Building stores it into the text the game puts
  on the clipboard for Ctrl+C, so `Quicksilver.Items.Parser` reads it and a
  normal `price.request` can price it. Pure.

  PoB's item text (`Item:BuildRaw` in PoB) looks like:

      Rarity: RARE
      Doom Grip
      Sorcerer Gloves
      Unique ID: …                      <- metadata lines ("Key: value")
      Item Level: 84
      Quality: 20
      Sockets: B-B-G
      LevelReq: 72
      Selected Variant: 2
      Implicits: 1                      <- the next N mod lines are implicits
      {crafted}+25 to maximum Life
      {range:0.5}+(40-50) to maximum Life
      {variant:1}{fractured}…
      Corrupted

  What is done with it:

    * `Rarity:` is title-cased (`RELIC` becomes `Unique`, as the game shows
      relics). Name lines: two for rare/unique (name, base), one otherwise.
    * Metadata lines are dropped except Item Level, Quality, Sockets,
      LevelReq (→ a `Requirements:` section), Radius and Limited to.
    * Mod lines lose their `{…}` tags. `{variant:a,b}` lines are kept only
      for the selected variant (`Selected Variant:`, else the item's
      `variant` attribute, else PoB's default: the last variant) or a
      selected alt variant. Roll ranges `(a-b)` become the value at the
      line's `{range:r}` (default 0.5), rounded like PoB does.
    * Implicits get ` (implicit)`, `{enchant}` lines ` (enchant)` and
      `{scourge}` lines ` (scourge)`, each kind in its own section; explicit
      `{crafted}` / `{fractured}` lines get ` (crafted)` / ` (fractured)`.
    * Flag lines (`Corrupted`, `Mirrored`, influences, `Synthesised Item`,
      `Fractured Item`, …) go to the end, as the game prints them;
      `Fractured Item` is added when a mod is fractured.
    * `Item Class:` is written when the slot or base name makes it certain
      (armour slots, jewellery, flasks, jewels, wands, bows, …); otherwise
      it is left out, which the parser accepts.

  Lines are joined with CRLF, like the game's clipboard.
  """

  @flag_lines ~w(Corrupted Mirrored Split Unidentified) ++
                [
                  "Synthesised Item",
                  "Fractured Item",
                  "Shaper Item",
                  "Elder Item",
                  "Crusader Item",
                  "Redeemer Item",
                  "Hunter Item",
                  "Warlord Item",
                  "Searing Exarch Item",
                  "Eater of Worlds Item"
                ]

  # Metadata keys PoB writes before the mod lines (Item.lua BuildRaw/ParseRaw).
  @meta_keys [
    "Unique ID",
    "Item Level",
    "Quality",
    "Sockets",
    "LevelReq",
    "Implicits",
    "Crafted",
    "Prefix",
    "Suffix",
    "Variant",
    "Selected Variant",
    "League",
    "Source",
    "Upgrade",
    "Radius",
    "Limited to",
    "Requires Level",
    "Catalyst",
    "CatalystQuality",
    "Cluster Jewel Skill",
    "Cluster Jewel Node Count",
    "Talisman Tier",
    "Armour",
    "Evasion",
    "Energy Shield",
    "Ward",
    "ArmourBasePercentile",
    "EvasionBasePercentile",
    "EnergyShieldBasePercentile",
    "WardBasePercentile",
    "Unreleased",
    "Item Class",
    "Has Alt Variant",
    "Has Alt Variant Two",
    "Has Alt Variant Three",
    "Has Alt Variant Four",
    "Has Alt Variant Five",
    "Selected Alt Variant",
    "Selected Alt Variant Two",
    "Selected Alt Variant Three",
    "Selected Alt Variant Four",
    "Selected Alt Variant Five",
    "Has Variants",
    "Foil Type",
    "Requires"
  ]

  @rarities %{
    "NORMAL" => "Normal",
    "MAGIC" => "Magic",
    "RARE" => "Rare",
    "UNIQUE" => "Unique",
    "RELIC" => "Unique"
  }

  @tags_re ~r/^((?:\{[^}]*\})+)/
  @range_re ~r/(\+?)\((-?\d+(?:\.\d+)?)-(-?\d+(?:\.\d+)?)\)/

  @doc """
  Converts PoB item text. `opts`: `:slot` (PoB's slot name, used for the item
  class) and `:variant` (the `<Item variant>` attribute). Returns
  `{:ok, game_text}` or `:error` when the text has no `Rarity:` line and name.
  """
  @spec to_game_text(String.t(), keyword()) :: {:ok, String.t()} | :error
  def to_game_text(raw, opts \\ []) when is_binary(raw) do
    lines =
      raw
      |> String.replace("\r\n", "\n")
      |> String.split("\n")
      |> Enum.map(&String.trim/1)
      # PoB's unique database has "//" comment lines.
      |> Enum.reject(&(&1 == "" or String.starts_with?(&1, "//")))

    with ["Rarity: " <> rarity_raw | rest] <- lines,
         {:ok, rarity} <- Map.fetch(@rarities, String.upcase(String.trim(rarity_raw))) do
      need = if rarity in ["Rare", "Unique"], do: 2, else: 1
      {head, body} = split_head(rest, need)
      meta = for line <- head, kv = key_value(line), do: kv
      selected = selected_variants(meta, opts)

      names =
        head
        |> Enum.reject(&header_line?/1)
        |> Enum.map(&mod_line/1)
        |> Enum.filter(&keep?(&1, selected))
        |> Enum.map(& &1.text)
        |> Enum.take(need)

      if names == [] do
        :error
      else
        flags = Enum.filter(head, &(&1 in @flag_lines))
        {:ok, build(rarity, names, {meta, flags, selected}, body, opts)}
      end
    else
      _ -> :error
    end
  end

  # Splits the lines after `Rarity:` into the head (name lines and metadata)
  # and the body (mod lines and trailing flags). Current PoB ends the head
  # with `Implicits: N`; before that line anything goes (variant-tagged base
  # lines, "Requires Class Templar", ...). Older items without it: the name
  # lines, then known metadata keys.
  defp split_head(lines, need) do
    case Enum.find_index(lines, &String.starts_with?(&1, "Implicits:")) do
      nil -> split_legacy(lines, need)
      i -> Enum.split(lines, i + 1)
    end
  end

  defp split_legacy(lines, need) do
    {head, body, _need} =
      Enum.reduce(lines, {[], [], need}, fn line, {head, body, need} ->
        cond do
          body != [] -> {head, [line | body], need}
          meta?(line) -> {[line | head], body, need}
          need > 0 -> {[line | head], body, need - 1}
          true -> {head, [line], need}
        end
      end)

    {Enum.reverse(head), Enum.reverse(body)}
  end

  defp key_value(line) do
    case Regex.run(~r/^([A-Za-z][A-Za-z ]*):\s*(.*)$/, line) do
      [_, k, v] -> {k, String.trim(v)}
      nil -> nil
    end
  end

  defp header_line?(line),
    do: line in @flag_lines or key_value(line) != nil or String.starts_with?(line, "Requires ")

  defp build(rarity, names, {meta, head_flags, selected}, body, opts) do
    {body_flags, mods} = Enum.split_with(body, &(&1 in @flag_lines))
    flags = head_flags ++ body_flags
    implicit_count = meta |> get("Implicits") |> int() || 0
    {implicits, explicits} = Enum.split(mods, implicit_count)

    implicits = implicits |> Enum.map(&mod_line/1) |> Enum.filter(&keep?(&1, selected))
    explicits = explicits |> Enum.map(&mod_line/1) |> Enum.filter(&keep?(&1, selected))

    flags =
      if Enum.any?(explicits, &(&1.kind == :fractured)) and "Fractured Item" not in flags,
        do: flags ++ ["Fractured Item"],
        else: flags

    base = List.last(names)
    class = item_class(opts[:slot], base)

    header =
      if(class, do: ["Item Class: " <> class], else: []) ++ ["Rarity: " <> rarity | names]

    props =
      [
        quality(get(meta, "Quality")),
        prefixed("Radius: ", get(meta, "Radius")),
        prefixed("Limited to: ", get(meta, "Limited to"))
      ]
      |> Enum.reject(&is_nil/1)

    requirements =
      case int(get(meta, "LevelReq")) do
        n when is_integer(n) and n > 0 -> ["Requirements:", "Level: #{n}"]
        _ -> []
      end

    sockets = prefixed("Sockets: ", get(meta, "Sockets"))
    ilvl = prefixed("Item Level: ", get(meta, "Item Level"))

    sections =
      [
        header,
        props,
        requirements,
        List.wrap(sockets),
        List.wrap(ilvl),
        for(%{kind: :enchant, text: t} <- implicits, do: t <> " (enchant)"),
        for(%{kind: :scourge, text: t} <- implicits, do: t <> " (scourge)"),
        for(
          %{kind: k, text: t} <- implicits,
          k not in [:enchant, :scourge],
          do: t <> " (implicit)"
        ),
        for(%{kind: k, text: t} <- explicits, do: explicit_text(k, t)),
        Enum.uniq(flags)
      ]
      |> Enum.reject(&(&1 == []))

    sections
    |> Enum.map(&Enum.join(&1, "\r\n"))
    |> Enum.join("\r\n--------\r\n")
  end

  defp explicit_text(:crafted, t), do: t <> " (crafted)"
  defp explicit_text(:fractured, t), do: t <> " (fractured)"
  defp explicit_text(:enchant, t), do: t <> " (enchant)"
  defp explicit_text(:scourge, t), do: t <> " (scourge)"
  defp explicit_text(_kind, t), do: t

  defp meta?(line) when line in @flag_lines, do: true

  defp meta?(line) do
    case String.split(line, ":", parts: 2) do
      [key, _] -> key in @meta_keys
      _ -> false
    end
  end

  defp get(meta, key) do
    Enum.find_value(meta, fn {k, v} -> if k == key, do: v end)
  end

  defp prefixed(_prefix, nil), do: nil
  defp prefixed(_prefix, ""), do: nil
  defp prefixed(prefix, value), do: prefix <> value

  defp quality(nil), do: nil

  defp quality(value) do
    case int(value) do
      n when is_integer(n) and n > 0 -> "Quality: +#{n}%"
      _ -> nil
    end
  end

  defp int(nil), do: nil

  defp int(value) do
    case Integer.parse(String.trim(value)) do
      {n, _} -> n
      :error -> nil
    end
  end

  # --- Variants ---------------------------------------------------------------------

  defp selected_variants(meta, opts) do
    variant_count = Enum.count(meta, fn {k, _} -> k == "Variant" end)

    main =
      int(get(meta, "Selected Variant")) || int(opts[:variant]) ||
        if(variant_count > 0, do: variant_count)

    alts =
      for {"Selected Alt Variant" <> _, v} <- meta, n = int(v), is_integer(n), do: n

    # "Selected Variant Group: 2=7" (items whose variants come in groups).
    groups =
      for {"Selected Variant Group", v} <- meta,
          [_, n] <- [String.split(v, "=", parts: 2)],
          n = int(n),
          is_integer(n),
          do: n

    alts = alts ++ groups ++ List.wrap(int(opts[:variant_alt]))
    MapSet.new(Enum.reject([main | alts], &is_nil/1))
  end

  defp keep?(%{variants: nil}, _selected), do: true
  defp keep?(%{variants: vs}, selected), do: Enum.any?(vs, &MapSet.member?(selected, &1))

  # --- Mod lines --------------------------------------------------------------------

  defp mod_line(line) do
    {tags, text} =
      case Regex.run(@tags_re, line) do
        [all, tags] -> {tags, binary_part(line, byte_size(all), byte_size(line) - byte_size(all))}
        nil -> {"", line}
      end

    tags =
      Regex.scan(~r/\{([^}:]*)(?::([^}]*))?\}/, tags)
      |> Enum.map(fn
        [_, k, v] -> {k, v}
        [_, k] -> {k, nil}
      end)

    range = tags |> tag("range") |> float() || 0.5

    variants =
      case tag(tags, "variant") do
        nil -> nil
        v -> v |> String.split(",") |> Enum.map(&int/1) |> Enum.reject(&is_nil/1)
      end

    kind =
      cond do
        has?(tags, "enchant") -> :enchant
        has?(tags, "scourge") -> :scourge
        has?(tags, "fractured") -> :fractured
        has?(tags, "crafted") -> :crafted
        true -> :explicit
      end

    %{text: apply_ranges(String.trim(text), range), kind: kind, variants: variants}
  end

  defp tag(tags, key), do: Enum.find_value(tags, fn {k, v} -> if k == key, do: v end)
  defp has?(tags, key), do: Enum.any?(tags, fn {k, _} -> k == key end)

  defp float(nil), do: nil

  defp float(v) do
    case Float.parse(v) do
      {f, _} when f >= 0 and f <= 1 -> f
      _ -> nil
    end
  end

  # "(10-20)" → the value at `range`, PoB style: integers round half up;
  # decimal ranges keep the precision of their bounds.
  defp apply_ranges(text, range) do
    Regex.replace(@range_re, text, fn _all, plus, lo, hi ->
      {a, _} = Float.parse(lo)
      {b, _} = Float.parse(hi)
      value = a + (b - a) * range
      decimals = max(decimals(lo), decimals(hi))

      number =
        if decimals == 0 do
          Integer.to_string(floor(value + 0.5))
        else
          :erlang.float_to_binary(Float.round(value, decimals), decimals: decimals)
        end

      # "+(-25-50)%" at a low roll reads "-10%", not "+-10%".
      if String.starts_with?(number, "-"), do: number, else: plus <> number
    end)
  end

  defp decimals(s) do
    case String.split(s, ".") do
      [_, d] -> String.length(d)
      _ -> 0
    end
  end

  # --- Item class -------------------------------------------------------------------

  @slot_classes %{
    "Helmet" => "Helmets",
    "Body Armour" => "Body Armours",
    "Gloves" => "Gloves",
    "Boots" => "Boots",
    "Belt" => "Belts",
    "Amulet" => "Amulets",
    "Ring 1" => "Rings",
    "Ring 2" => "Rings",
    "Ring 3" => "Rings"
  }

  @base_suffix_classes [
    {" Wand", "Wands"},
    {" Bow", "Bows"},
    {" Claw", "Claws"},
    {" Sceptre", "Sceptres"},
    {" Quiver", "Quivers"},
    {" Buckler", "Shields"},
    {" Shield", "Shields"},
    {" Staff", "Staves"}
  ]

  @doc false
  # The `Item Class:` line when it's certain, else nil.
  def item_class(slot, base) do
    base = base || ""

    cond do
      Map.has_key?(@slot_classes, slot) ->
        Map.fetch!(@slot_classes, slot)

      # Magic items have one line with affixes around the base, so these
      # look for the base words anywhere.
      String.contains?(base, "Life Flask") ->
        "Life Flasks"

      String.contains?(base, "Mana Flask") ->
        "Mana Flasks"

      String.contains?(base, "Hybrid Flask") ->
        "Hybrid Flasks"

      String.contains?(base, " Flask") ->
        "Utility Flasks"

      String.contains?(base, " Tincture") ->
        "Tinctures"

      String.contains?(base, "Eye Jewel") ->
        "Abyss Jewels"

      Regex.match?(~r/\b(Cobalt|Crimson|Viridian|Prismatic|Timeless|Cluster) Jewel\b/, base) ->
        "Jewels"

      weapon_slot?(slot) ->
        base_class(base)

      true ->
        nil
    end
  end

  defp weapon_slot?(nil), do: true
  defp weapon_slot?(slot), do: String.starts_with?(slot, "Weapon")

  defp base_class(base) do
    Enum.find_value(@base_suffix_classes, fn {suffix, class} ->
      if String.ends_with?(base, suffix), do: class
    end)
  end
end
