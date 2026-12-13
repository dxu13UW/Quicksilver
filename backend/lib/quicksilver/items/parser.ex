defmodule Quicksilver.Items.Parser do
  @moduledoc """
  Parses the text Path of Exile 1 (English client) puts on the clipboard for
  Ctrl+C on an item into a `Quicksilver.Items.Item` (REQUIREMENTS PC-2, PC-7).

  Pure: no processes, no I/O. It reads arbitrary clipboard text, so `parse/1`
  never raises; anything it can't read as an item is `{:error, :not_an_item}`.

  ## Format, as handled here

      Item Class: Rings              <- header section: optional Item Class,
      Rarity: Rare                      then Rarity, then 1-2 name lines
      Gale Coil
      Two-Stone Ring
      --------                       <- section separator
      Requirements:                  <- requirements section
      Level: 40
      --------
      Item Level: 84                 <- item-level section
      --------
      +12% to Fire and Cold Resistances (implicit)
      --------
      +40 to maximum Life            <- explicit section (may hold (crafted) /
      +30% to Fire Resistance (crafted)   (fractured) lines too)
      --------
      Corrupted                      <- flag sections
      --------
      Note: ~price 5 chaos           <- note

  Section classification, in order:

    1. **Header**: the first section. Text is an item only if it is
       `Item Class: X` + `Rarity: Y` + at least one name line, or (old clients)
       `Rarity: Y` with a known rarity + a name line, or `Item Class: X` + a
       name line with no Rarity line at all (Covens "Viscera"; rarity `:none`,
       the name is also the base, the first plain property line is `subtype`).
    2. **Flags**: every line is a known flag (`Corrupted`, `Mirrored`,
       `Unidentified`, `Split`, `Fractured Item`, `Synthesised Item`,
       `Transfigured`) or an influence line (`Shaper Item`, ...,
       `Eater of Worlds Item`).
    3. **Note** (`Note:`), **requirements** (`Requirements:` / `Requires ...`),
       **sockets** (`Sockets:`), **item level** (any line `Item Level:`).
    4. **Properties**: sections before the item-level section; or, for items
       without one, the first section after the header; and, for items that
       can't have mods, any all-`Key: value` section (gem experience).
    5. **Mods** (normal/magic/rare/unique non-gem items only, after the
       properties): a section whose lines all carry a known `(kind)` tag is
       read as tagged mods (enchant, implicit, ...). The first section with
       untagged lines is the explicit section (magic/rare/unique, identified
       only). Later untagged sections (flavour text, usage hints) are not mods.
    6. Anything else is kept in `other_sections`.

  "Advanced" text (Ctrl+Alt+C) is tolerated: `{ ... Modifier ... }` header lines
  are dropped (prefix/suffix noted on the following mods) and `(min-max)` roll
  ranges are removed from `Mod.text`.

  Input handling: a UTF-8 BOM is dropped, CRLF / CR become LF, every line is
  trimmed, blank lines are ignored, and a separator is any line of 4+ dashes.
  Text over #{16 * 1024} bytes (PROTOCOL.md `price.request`), non-binaries and
  invalid UTF-8 are not items.

  Weapon damage / attacks per second and the displayed Armour / Evasion /
  Energy Shield are read into `:weapon` and `:defences`.

  Not recognised (left in `properties` / `other_sections` / `mods` as plain
  text): other weapon and armour numbers beyond the raw `Key: value` pair, magic item
  affix splitting, heist / sanctum / logbook specifics, non-English clients.
  """

  require Logger

  alias Quicksilver.Items.Item
  alias Quicksilver.Items.Item.Mod

  @max_bytes 16 * 1024

  @rarities %{
    "normal" => :normal,
    "magic" => :magic,
    "rare" => :rare,
    "unique" => :unique,
    "currency" => :currency,
    "gem" => :gem,
    "divination card" => :divination_card,
    "quest" => :quest
  }

  @flags %{
    "Corrupted" => :corrupted,
    "Mirrored" => :mirrored,
    "Unidentified" => :unidentified,
    "Split" => :split,
    "Fractured Item" => :fractured,
    "Synthesised Item" => :synthesised,
    "Transfigured" => :transfigured
  }

  @influences %{
    "Shaper Item" => :shaper,
    "Elder Item" => :elder,
    "Crusader Item" => :crusader,
    "Redeemer Item" => :redeemer,
    "Hunter Item" => :hunter,
    "Warlord Item" => :warlord,
    "Searing Exarch Item" => :searing_exarch,
    "Eater of Worlds Item" => :eater_of_worlds
  }

  @mod_tags %{
    "enchant" => :enchant,
    "implicit" => :implicit,
    "crafted" => :crafted,
    "fractured" => :fractured,
    "scourge" => :scourge,
    "crucible" => :crucible
  }

  # Kinds that live in the explicit section; seeing one there means the
  # explicit section has been read even if every line was tagged.
  @explicit_section_kinds [:explicit, :crafted, :fractured, :crucible]

  # :none (no Rarity line) can carry tagged / advanced-header implicits.
  @moddable [:normal, :magic, :rare, :unique, :none]

  # Usage hints that follow the mods; never an explicit section.
  @description_prefixes [
    "Travel to this Map",
    "Place into an",
    "Right click",
    "Shift click",
    "Can only be",
    "Can be used",
    "This is a Support Gem",
    "Use this",
    "Combine this",
    "Give this",
    "Add this",
    "Adds to the "
  ]

  @kv ~r/^([A-Za-z][^:]{0,60}):\s+(\S.*)$/
  @tag ~r/^(.*\S)\s+\((enchant|implicit|crafted|fractured|scourge|crucible)\)$/
  @range ~r/\((-?\d+(?:\.\d+)?)[-–](-?\d+(?:\.\d+)?)\)/u

  @doc "Maximum accepted input size in bytes (PROTOCOL.md: 16 KiB)."
  def max_bytes, do: @max_bytes

  @doc """
  Parses clipboard text. Never raises: any input gives `{:ok, item}` or
  `{:error, :not_an_item}`.
  """
  @spec parse(term()) :: {:ok, Item.t()} | {:error, :not_an_item}
  def parse(text) do
    parse_strict(text)
  rescue
    # Defence in depth for PC-7: clipboard text is untrusted, and a parser bug
    # must not take the caller down. The property test calls parse_strict/1 so
    # bugs aren't hidden here.
    e ->
      Logger.warning("item parser raised #{inspect(e.__struct__)}; treating as not an item")
      {:error, :not_an_item}
  end

  @doc false
  # parse/1 without the rescue; used by tests to surface parser bugs.
  def parse_strict(text) when is_binary(text) and byte_size(text) <= @max_bytes do
    if String.valid?(text) do
      text |> sections() |> build()
    else
      {:error, :not_an_item}
    end
  end

  def parse_strict(_), do: {:error, :not_an_item}

  # --- Text to sections ------------------------------------------------------

  defp sections(text) do
    text
    |> String.replace_prefix("﻿", "")
    |> String.replace("\r\n", "\n")
    |> String.replace("\r", "\n")
    |> String.split("\n")
    |> Enum.map(&String.trim/1)
    |> Enum.chunk_by(&separator?/1)
    |> Enum.reject(fn chunk -> separator?(hd(chunk)) end)
    |> Enum.map(fn chunk -> Enum.reject(chunk, &(&1 == "")) end)
    |> Enum.reject(&(&1 == []))
  end

  defp separator?(line), do: byte_size(line) >= 4 and String.trim(line, "-") == ""

  # --- Header ----------------------------------------------------------------

  defp build([header | rest]) do
    case header(header) do
      {:ok, item, name_lines} ->
        {:ok, item |> fill(rest) |> identity(name_lines) |> derive()}

      :error ->
        {:error, :not_an_item}
    end
  end

  defp build([]), do: {:error, :not_an_item}

  defp header(["Item Class: " <> class, "Rarity: " <> rarity | names])
       when names != [] and class != "" do
    {:ok, %Item{item_class: String.trim(class), rarity: rarity(rarity)}, names}
  end

  # Items the game prints without a Rarity line (seen: Covens "Viscera",
  # e.g. Poacher's Leg). Only with an Item Class line, so arbitrary text
  # still needs that exact prefix to count as an item (PC-7).
  defp header(["Item Class: " <> class, name | _]) when class != "" do
    if String.starts_with?(name, "Rarity:"),
      do: :error,
      else: {:ok, %Item{item_class: String.trim(class), rarity: :none}, [name]}
  end

  defp header(["Rarity: " <> rarity | names]) when names != [] do
    case rarity(rarity) do
      :unknown -> :error
      r -> {:ok, %Item{rarity: r}, names}
    end
  end

  defp header(_), do: :error

  defp rarity(text), do: Map.get(@rarities, text |> String.trim() |> String.downcase(), :unknown)

  # --- Section classification ------------------------------------------------

  defp fill(item, sections) do
    tagged = Enum.map(sections, &{fixed_kind(&1), &1})
    il_index = Enum.find_index(tagged, fn {k, _} -> k == :item_level end)

    # Flags first: whether the item is unidentified decides if it has an
    # explicit section.
    item =
      Enum.reduce(tagged, item, fn
        {:flags, lines}, acc -> Enum.reduce(lines, acc, &apply_flag/2)
        _, acc -> acc
      end)

    moddable? = item.rarity in @moddable and not gem_class?(item.item_class)

    {item, _explicit_done?} =
      tagged
      |> Enum.with_index()
      |> Enum.reduce({item, false}, fn {{kind, lines}, index}, {acc, done?} ->
        kind = resolve(kind, lines, index, il_index, moddable?)
        apply_section(kind, lines, acc, done?)
      end)

    %{
      item
      | mods: Enum.reverse(item.mods),
        properties: Enum.reverse(item.properties),
        other_sections: Enum.reverse(item.other_sections)
    }
  end

  defp fixed_kind(lines) do
    first = hd(lines)

    cond do
      Enum.all?(lines, &(Map.has_key?(@flags, &1) or Map.has_key?(@influences, &1))) ->
        :flags

      String.starts_with?(first, "Note:") ->
        :note

      first == "Requirements:" or String.starts_with?(first, "Requires ") or
          String.starts_with?(first, "Requires:") ->
        :requirements

      String.starts_with?(first, "Sockets:") ->
        :sockets

      Enum.any?(lines, &String.starts_with?(&1, "Item Level:")) ->
        :item_level

      true ->
        :unknown
    end
  end

  # index is 0-based over the sections after the header.
  defp resolve(:unknown, lines, index, il_index, moddable?) do
    cond do
      il_index != nil and index < il_index -> :properties
      # Without an item-level section the first section is the properties,
      # unless the item can have mods and the section reads as mods (tagged
      # lines, or lines that aren't all `Key: value`): text rewritten from
      # Path of Building has no Item Level when PoB didn't know it.
      il_index == nil and index == 0 and not (moddable? and mod_like?(lines)) -> :properties
      # Mod lines can contain colons, so moddable items never fall through to
      # the all-`Key: value` rule below.
      moddable? -> :mods
      Enum.all?(lines, &Regex.match?(@kv, &1)) -> :properties
      true -> :other
    end
  end

  defp resolve(kind, _lines, _index, _il_index, _moddable?), do: kind

  defp mod_like?(lines), do: all_tagged?(lines) or not Enum.all?(lines, &Regex.match?(@kv, &1))

  defp apply_section(:flags, _lines, item, done?), do: {item, done?}

  defp apply_section(:note, [line | _], item, done?), do: {%{item | note: note(line)}, done?}

  defp apply_section(:requirements, lines, item, done?),
    do: {%{item | requirements: requirements(lines)}, done?}

  defp apply_section(:sockets, ["Sockets:" <> value | _], item, done?),
    do: {%{item | sockets: sockets(String.trim(value))}, done?}

  defp apply_section(kind, lines, item, done?) when kind in [:properties, :item_level] do
    pairs =
      for line <- lines, [_, k, v] <- [Regex.run(@kv, line)], do: {String.trim(k), v}

    item = %{item | properties: Enum.reverse(pairs, item.properties)}

    # A gem's first property line is its tag list ("Attack, AoE, Melee").
    item =
      if item.rarity == :gem and item.gem == nil and not Regex.match?(@kv, hd(lines)) do
        %{item | gem: %{tags: hd(lines) |> String.split(",") |> Enum.map(&String.trim/1)}}
      else
        item
      end

    # An item without a rarity: its first plain line is its subtype
    # (Viscera: "Lower Limb").
    item =
      if item.rarity == :none and item.subtype == nil and not Regex.match?(@kv, hd(lines)),
        do: %{item | subtype: hd(lines)},
        else: item

    {item, done?}
  end

  # Advanced text can print an influence line ("Eater of Worlds Item") at the
  # end of the explicit section, without a separator (seen in a real sample):
  # trailing flag / influence lines are flags, not mods.
  defp apply_section(:mods, lines, item, done?) do
    {flags, rest} = lines |> Enum.reverse() |> Enum.split_while(&flag_line?/1)
    item = flags |> Enum.reverse() |> Enum.reduce(item, &apply_flag/2)

    case Enum.reverse(rest) do
      [] -> {item, done?}
      lines -> mods_section(lines, item, done?)
    end
  end

  defp apply_section(_other, lines, item, done?),
    do: {%{item | other_sections: [lines | item.other_sections]}, done?}

  defp flag_line?(line), do: Map.has_key?(@flags, line) or Map.has_key?(@influences, line)

  defp mods_section(lines, item, done?) do
    cond do
      # Advanced text prints implicits untagged under `{ Implicit Modifier }`
      # headers (seen in real samples), so the header decides.
      implicit_headers?(lines) ->
        {%{item | mods: Enum.reverse(mod_lines(lines, :implicit), item.mods)}, done?}

      all_tagged?(lines) ->
        mods = mod_lines(lines, :explicit)
        done? = done? or Enum.any?(mods, &(&1.kind in @explicit_section_kinds))
        {%{item | mods: Enum.reverse(mods, item.mods)}, done?}

      not done? and item.rarity in [:magic, :rare, :unique] and not item.unidentified and
          not description?(lines) ->
        mods = mod_lines(lines, :explicit)
        {%{item | mods: Enum.reverse(mods, item.mods)}, true}

      true ->
        apply_section(:other, lines, item, done?)
    end
  end

  defp apply_flag(line, item) do
    case @flags do
      %{^line => flag} -> Map.put(item, flag, true)
      _ -> %{item | influences: item.influences ++ [Map.fetch!(@influences, line)]}
    end
  end

  defp description?(lines),
    do: Enum.any?(@description_prefixes, &String.starts_with?(hd(lines), &1))

  defp gem_class?(class), do: class in ["Skill Gems", "Support Gems"]

  # --- Mods --------------------------------------------------------------------

  defp advanced_header?(line),
    do: String.starts_with?(line, "{") and String.ends_with?(line, "}")

  defp all_tagged?(lines) do
    real = Enum.reject(lines, &advanced_header?/1)
    real != [] and Enum.all?(real, &Regex.match?(@tag, &1))
  end

  defp implicit_headers?(lines) do
    headers = Enum.filter(lines, &advanced_header?/1)

    advanced_header?(hd(lines)) and
      Enum.all?(headers, &String.contains?(&1, "Implicit Modifier"))
  end

  # Reminder text: a whole line in parentheses, e.g. "(Each soul grants ...)"
  # under a unique mod or "(All Added Passive Skills are Small ...) (enchant)"
  # on cluster jewels. It explains a mod; it isn't one.
  defp reminder?(%Mod{text: text}),
    do: String.starts_with?(text, "(") and String.ends_with?(text, ")")

  defp mod_lines(lines, default_kind) do
    advanced? = Enum.any?(lines, &advanced_header?/1)

    {mods, _header} =
      Enum.reduce(lines, {[], header_info(nil, default_kind)}, fn line, {acc, header} ->
        if advanced_header?(line) do
          {acc, header_info(line, default_kind)}
        else
          {[mod(line, header, advanced?) | acc], header}
        end
      end)

    mods |> Enum.reverse() |> Enum.reject(&reminder?/1)
  end

  # What an advanced `{ ... }` header says about the mods under it.
  defp header_info(nil, default_kind),
    do: %{affix: nil, kind: default_kind, tier: nil, mutated: false}

  defp header_info(line, default_kind) do
    %{
      affix: header_affix(line),
      kind: header_kind(line, default_kind),
      tier: capture_int(~r/\(Tier: (\d+)\)/, line),
      mutated: String.contains?(line, "Foulborn")
    }
  end

  # Advanced headers name the mod kind where the line itself carries no tag
  # (real samples: implicits and master-crafted mods are untagged there).
  defp header_kind(line, default_kind) do
    cond do
      String.contains?(line, "Implicit Modifier") -> :implicit
      String.contains?(line, "Master Crafted") -> :crafted
      String.contains?(line, "Fractured") -> :fractured
      true -> default_kind
    end
  end

  defp header_affix(line) do
    cond do
      String.contains?(line, "Prefix Modifier") -> :prefix
      String.contains?(line, "Suffix Modifier") -> :suffix
      true -> nil
    end
  end

  defp mod(line, header, advanced?) do
    {kind, text} =
      case Regex.run(@tag, line) do
        [_, text, tag] -> {Map.fetch!(@mod_tags, tag), text}
        nil -> {header.kind, line}
      end

    text =
      if advanced? do
        text
        |> String.replace(@range, "")
        |> String.replace(~r/\s+—\s+Unscalable Value$/u, "")
      else
        text
      end

    %Mod{
      kind: kind,
      text: text,
      line: line,
      affix: header.affix,
      tier: header.tier,
      mutated: header.mutated
    }
  end

  # --- Name / base -----------------------------------------------------------

  defp identity(%Item{rarity: r} = item, [first | rest]) when r in [:rare, :unique] do
    case rest do
      [base | _] ->
        foulborn = r == :unique and String.starts_with?(first, "Foulborn ")
        %{item | name: first, base_type: strip_base(base), foulborn: foulborn}

      [] ->
        %{item | name: nil, base_type: strip_base(first)}
    end
  end

  defp identity(%Item{rarity: :magic} = item, [first | _]) do
    %{item | name: first, base_type: if(item.unidentified, do: strip_base(first))}
  end

  defp identity(%Item{rarity: :normal} = item, [first | _]) do
    # Either prefix order is accepted ("Superior Synthesised ...").
    base =
      first
      |> String.replace_prefix("Superior ", "")
      |> strip_base()
      |> String.replace_prefix("Superior ", "")

    %{item | name: first, base_type: base}
  end

  defp identity(item, [first | _]), do: %{item | name: first, base_type: first}

  # "Synthesised " and (3.30) "Fated " are name prefixes, not part of the base:
  # the trade site rejects "Fated Sorcerer Gloves" as an unknown base type
  # (seen in game 2026-11-28).
  defp strip_base(base) do
    base
    |> String.replace_prefix("Synthesised ", "")
    |> String.replace_prefix("Fated ", "")
    |> String.replace_prefix("Synthesised ", "")
  end

  # --- Derived fields ----------------------------------------------------------

  defp derive(item) do
    props = item.properties

    {quality, quality_type} = quality(props)
    {stack, max_stack} = stack(prop(props, "Stack Size"))

    %{
      item
      | item_level: int(prop(props, "Item Level")),
        quality: quality,
        quality_type: quality_type,
        stack_size: stack,
        max_stack_size: max_stack,
        defences: defences(props),
        weapon: weapon(props)
    }
    |> gem()
    |> map_info()
    |> cluster()
  end

  defp prop(props, key) do
    Enum.find_value(props, fn
      {^key, v} -> v
      _ -> nil
    end)
  end

  defp quality(props) do
    Enum.find_value(props, {nil, nil}, fn
      {"Quality", v} ->
        {int(v), nil}

      {"Quality (" <> rest, v} ->
        {int(v), String.trim_trailing(rest, ")")}

      _ ->
        nil
    end)
  end

  # Displayed (augmented) defences: what the trade site's armour filters use.
  defp defences(props) do
    d = %{
      armour: int(prop(props, "Armour")),
      evasion: int(prop(props, "Evasion Rating")),
      energy_shield: int(prop(props, "Energy Shield"))
    }

    if Enum.any?(Map.values(d), &is_integer/1), do: d
  end

  # Weapon damage as displayed, and the trade site's pDPS / eDPS (average of
  # each range × attacks per second).
  defp weapon(props) do
    case first_float(prop(props, "Attacks per Second")) do
      aps when is_number(aps) and aps > 0 ->
        physical = ranges(prop(props, "Physical Damage"))
        elemental = ranges(prop(props, "Elemental Damage"))

        %{
          physical: physical,
          elemental: elemental,
          chaos: ranges(prop(props, "Chaos Damage")),
          attacks_per_second: aps,
          physical_dps: dps(physical, aps),
          elemental_dps: dps(elemental, aps)
        }

      _ ->
        nil
    end
  end

  defp ranges(nil), do: []

  defp ranges(value) do
    for [_, lo, hi] <- Regex.scan(~r/(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)/, value) do
      {first_float(lo), first_float(hi)}
    end
  end

  # First decimal number in a value like "1.50 (augmented)", as a float.
  defp first_float(nil), do: nil

  defp first_float(value) do
    case Regex.run(~r/\d+(?:\.\d+)?/, value) do
      [n] -> n |> Float.parse() |> elem(0)
      nil -> nil
    end
  end

  defp dps(ranges, aps),
    do:
      Float.round(Enum.reduce(ranges, 0.0, fn {lo, hi}, acc -> acc + (lo + hi) / 2 end) * aps, 2)

  defp stack(nil), do: {nil, nil}

  defp stack(value) do
    case String.split(value, "/", parts: 2) do
      [a, b] -> {int(a), int(b)}
      [a] -> {int(a), nil}
    end
  end

  defp gem(%Item{rarity: :gem} = item) do
    level = prop(item.properties, "Level")
    name = item.name

    {alt, base} =
      Enum.find_value(
        [{"Anomalous ", :anomalous}, {"Divergent ", :divergent}, {"Phantasmal ", :phantasmal}],
        {nil, name},
        fn {prefix, alt} ->
          if String.starts_with?(name, prefix),
            do: {alt, String.replace_prefix(name, prefix, "")}
        end
      )

    gem =
      Map.merge(%{tags: []}, item.gem || %{})
      |> Map.merge(%{
        level: int(level),
        max_level: is_binary(level) and String.contains?(level, "(Max)"),
        quality: item.quality,
        alt_quality: alt,
        base_name: base,
        vaal: String.starts_with?(name, "Vaal "),
        support: item.item_class == "Support Gems" or String.ends_with?(name, " Support"),
        experience: prop(item.properties, "Experience")
      })

    %{item | gem: gem, base_type: base}
  end

  defp gem(item), do: %{item | gem: nil}

  defp map_info(item) do
    tier = int(prop(item.properties, "Map Tier"))

    if tier != nil or item.item_class == "Maps" do
      base = item.base_type

      {blighted, ravaged, base} =
        cond do
          is_nil(base) ->
            {false, false, base}

          String.starts_with?(base, "Blighted ") ->
            {true, false, String.slice(base, 9..-1//1)}

          String.starts_with?(base, "Blight-ravaged ") ->
            {false, true, String.slice(base, 15..-1//1)}

          true ->
            {false, false, base}
        end

      map = %{
        tier: tier,
        blighted: blighted,
        blight_ravaged: ravaged,
        quantity: int(prop(item.properties, "Item Quantity")),
        rarity: int(prop(item.properties, "Item Rarity")),
        pack_size: int(prop(item.properties, "Monster Pack Size"))
      }

      %{item | map: map, base_type: base}
    else
      item
    end
  end

  defp cluster(%Item{base_type: base} = item) when is_binary(base) do
    size =
      case base do
        "Small Cluster Jewel" -> :small
        "Medium Cluster Jewel" -> :medium
        "Large Cluster Jewel" -> :large
        _ -> nil
      end

    if size do
      enchants = item |> Item.mods(:enchant) |> Enum.map(& &1.text)

      %{
        item
        | cluster: %{
            size: size,
            passives:
              Enum.find_value(enchants, &capture_int(~r/^Adds (\d+) Passive Skills?$/, &1)),
            jewel_sockets:
              Enum.find_value(
                enchants,
                0,
                &capture_int(
                  ~r/^(\d+) Added Passive Skills? (?:is|are) (?:a )?Jewel Sockets?$/,
                  &1
                )
              ),
            small_passive_grants:
              for(
                "Added Small Passive Skills grant: " <> grant <- enchants,
                do: grant
              )
          }
      }
    else
      item
    end
  end

  defp cluster(item), do: item

  defp capture_int(regex, text) do
    case Regex.run(regex, text) do
      [_, n] -> int(n)
      nil -> nil
    end
  end

  # --- Small parsers -----------------------------------------------------------

  defp requirements(lines) do
    empty = %{level: nil, str: nil, dex: nil, int: nil}

    Enum.reduce(lines, empty, fn line, acc ->
      case Regex.run(@kv, line) do
        [_, key, value] ->
          put_requirement(acc, key, value)

        nil ->
          # "Requires Level 69, 154 Int" (older/compact form)
          line
          |> String.replace_prefix("Requires:", "")
          |> String.replace_prefix("Requires", "")
          |> String.split(",")
          |> Enum.reduce(acc, fn part, acc2 ->
            case Regex.run(~r/^\s*(?:Level\s+(\d+)|(\d+)\s+(Str|Dex|Int))/, part) do
              [_, level] -> %{acc2 | level: int(level)}
              [_, "", n, stat] -> put_requirement(acc2, stat, n)
              _ -> acc2
            end
          end)
      end
    end)
  end

  defp put_requirement(acc, key, value) do
    case key |> String.trim() |> String.downcase() do
      "level" -> %{acc | level: int(value)}
      "str" -> %{acc | str: int(value)}
      "dex" -> %{acc | dex: int(value)}
      "int" -> %{acc | int: int(value)}
      _ -> acc
    end
  end

  defp sockets(raw) do
    groups =
      raw
      |> String.split(" ", trim: true)
      |> Enum.map(&String.split(&1, "-", trim: true))
      |> Enum.reject(&(&1 == []))

    %{
      raw: raw,
      groups: groups,
      count: groups |> Enum.map(&length/1) |> Enum.sum(),
      links: groups |> Enum.map(&length/1) |> Enum.max(fn -> 0 end)
    }
  end

  defp note("Note:" <> rest) do
    raw = String.trim(rest)

    case Regex.run(~r/^(~\S+)\s+(\S+)\s+(.+)$/, raw) do
      [_, kind, amount, currency] ->
        %{raw: raw, kind: kind, amount: amount(amount), currency: String.trim(currency)}

      _ ->
        %{raw: raw, kind: nil, amount: nil, currency: nil}
    end
  end

  defp amount(text) do
    case String.split(text, "/", parts: 2) do
      [a, b] ->
        with x when is_number(x) <- number(a), y when is_number(y) and y != 0 <- number(b) do
          x / y
        else
          _ -> nil
        end

      [a] ->
        number(a)
    end
  end

  defp number(text) do
    case Float.parse(text) do
      {f, ""} -> if f == trunc(f) and not String.contains?(text, "."), do: trunc(f), else: f
      _ -> nil
    end
  end

  # First integer in a value like "+20% (augmented)", "1,234", "20 (Max)".
  defp int(nil), do: nil

  defp int(value) do
    case Regex.run(~r/-?\d[\d,]*/, value) do
      [digits] -> digits |> String.replace(",", "") |> String.to_integer()
      nil -> nil
    end
  end
end
