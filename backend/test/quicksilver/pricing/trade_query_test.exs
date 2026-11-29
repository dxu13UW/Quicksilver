defmodule Quicksilver.Pricing.TradeQueryTest do
  # PC-4: the trade search is built from the parsed mods (stat ids from the
  # recorded, trimmed /api/trade/data/stats); PC-9: name/type searches.
  use ExUnit.Case, async: true

  alias Quicksilver.Integrations.FixtureHTTP
  alias Quicksilver.Items.{Item, Parser}
  alias Quicksilver.Pricing.{Estimate, TradeQuery}

  @samples Path.expand("../../../../shared/samples", __DIR__)
  @fixtures Path.expand("../../fixtures/items", __DIR__)

  defp static(kind) do
    {_, _, body} = FixtureHTTP.load("trade_data_#{kind}")
    {:ok, groups} = Quicksilver.Integrations.Parser.trade_data(kind, body)
    groups
  end

  defp parse!(path) do
    {:ok, item} = path |> File.read!() |> Parser.parse()
    item
  end

  # Trimmed from the live /api/trade/data/stats and /items (2026-11-23, one
  # request each through the app's client): every pseudo_total_* stat, and
  # every explicit/implicit/crafted/fractured stat whose text is one of the
  # belt's mod templates. test/fixtures/pricing/README.md.
  defp pricing_static(file, kind) do
    path = Path.expand("../../fixtures/pricing/#{file}.json", __DIR__)
    body = path |> File.read!() |> Jason.decode!() |> Map.fetch!("body")
    {:ok, groups} = Quicksilver.Integrations.Parser.trade_data(kind, body)
    groups
  end

  test "PC-4 magic flask: item level is a minimum, base type and rarity searched" do
    item = parse!(Path.join(@fixtures, "synthetic_magic_flask.txt"))
    # The recorded /items fixture has no flasks: a minimal "Flasks" group.
    items = [
      %{
        entries: [
          %{type: "Divine Life Flask", text: nil, disc: nil, unique: false},
          %{type: "Life Flask", text: nil, disc: nil, unique: false}
        ]
      }
    ]

    {body, _info} = TradeQuery.build(item, nil, items)

    q = body["query"]
    assert q["type"] == "Divine Life Flask"
    assert q["filters"]["type_filters"]["filters"]["rarity"] == %{"option" => "magic"}
    assert q["filters"]["misc_filters"]["filters"]["ilvl"] == %{"min" => 81}
  end

  test "PC-4 a fixed-text stat (no number) is searched by id, without a crash" do
    # In game 2026-11-29: a magic Quicksilver Flask with a flask enchant
    # crashed with a CaseClauseError (the exact-text index entry is a bare id).
    text = """
    Item Class: Utility Flasks
    Rarity: Magic
    Constant Quicksilver Flask of the Hare
    --------
    Item Level: 84
    --------
    Used when you become Frozen (enchant)
    --------
    25% chance to gain a Flask Charge when you deal a Critical Strike
    """

    {:ok, item} = Parser.parse(text)

    stats = [
      %{
        entries: [
          %{
            id: "enchant.stat_3287581721",
            text: "Used when you become Frozen",
            type: "enchant",
            options: nil
          }
        ]
      }
    ]

    items = [%{entries: [%{type: "Quicksilver Flask", text: nil, disc: nil, unique: false}]}]

    {body, info} = TradeQuery.build(item, stats, items)

    [group | _] = body["query"]["stats"]
    assert %{"id" => "enchant.stat_3287581721"} in group["filters"]
    assert "enchant.stat_3287581721" in info.matched
  end

  test "PC-4 item level filter is only for flasks" do
    item = parse!(Path.join(@samples, "rare_belt.txt"))
    {body, _info} = TradeQuery.build(item, nil, nil)
    refute Map.has_key?(body["query"]["filters"]["misc_filters"]["filters"], "ilvl")
  end

  test "PC-4 (QA M1) rare belt against live stats, relaxed: pseudo totals, filler dropped, one 'and' group" do
    item = parse!(Path.join(@samples, "rare_belt.txt"))

    {body, info} =
      TradeQuery.build(item, pricing_static("trade_data_stats_belt", :stats), nil, :relaxed)

    q = body["query"]
    assert body["sort"] == %{"price" => "asc"}
    assert q["status"] == %{"option" => "online"}
    assert q["type"] == "Heavy Belt"
    assert q["filters"]["type_filters"]["filters"]["rarity"] == %{"option" => "rare"}
    assert q["filters"]["misc_filters"]["filters"]["corrupted"] == %{"option" => "false"}

    # Life 136 + Strength 35 (implicit) / 2 = 153 -> min 122; cold 46 +
    # lightning 47 = 93 -> min 74. Strength 35 alone is below 40: not searched.
    assert q["stats"] == [
             %{
               "type" => "and",
               "filters" => [
                 %{"id" => "pseudo.pseudo_total_life", "value" => %{"min" => 122}},
                 %{
                   "id" => "pseudo.pseudo_total_elemental_resistance",
                   "value" => %{"min" => 74}
                 }
               ]
             }
           ]

    assert info.dropped == [
             "+48 to Armour",
             "Regenerate 25 Life per second",
             "+43 to maximum Mana",
             "27% increased Stun Duration on Enemies"
           ]
  end

  test "QA M1: more than 3 filters -> a count group needing n - 1 of them" do
    mods =
      for text <- [
            "+90 to maximum Life",
            "+40% to Fire Resistance",
            "+30% to Chaos Resistance",
            "+45 to Strength",
            "+45 to Dexterity"
          ],
          do: %Item.Mod{kind: :explicit, text: text, line: text}

    item = %Item{rarity: :rare, item_class: "Belts", base_type: "Leather Belt", mods: mods}

    {body, _} =
      TradeQuery.build(item, pricing_static("trade_data_stats_belt", :stats), nil, :relaxed)

    assert [%{"type" => "count", "value" => %{"min" => 4}, "filters" => filters}] =
             body["query"]["stats"]

    assert Enum.map(filters, & &1["id"]) == [
             "pseudo.pseudo_total_life",
             "pseudo.pseudo_total_elemental_resistance",
             "pseudo.pseudo_total_chaos_resistance",
             "pseudo.pseudo_total_strength",
             "pseudo.pseudo_total_dexterity"
           ]

    # 90 + 45 / 2 = 112 life -> min 89
    assert hd(filters)["value"] == %{"min" => 89}
  end

  describe "PC-4 strict (rare gear, 2026-11-24)" do
    # The recorded stats have no fractured chaos resistance entry: a minimal
    # group with the trade site's id for "+#% to Chaos Resistance".
    @fractured_chaos %{
      id: "fractured",
      label: "Fractured",
      entries: [
        %{
          id: "fractured.stat_2923486259",
          text: "+#% to Chaos Resistance",
          type: "fractured",
          options: nil
        }
      ]
    }

    test "gloves sample: 90% mins, one 'and' group, armour, fractured chaos stat" do
      item = parse!(Path.join(@samples, "rare_gloves_fractured_eater.txt"))
      stats = pricing_static("trade_data_stats_belt", :stats) ++ [@fractured_chaos]
      assert TradeQuery.strict?(item)

      {body, info} = TradeQuery.build(item, stats, nil)
      assert info.mode == :strict
      q = body["query"]

      assert q["type"] == "Leviathan Gauntlets"
      assert q["filters"]["type_filters"]["filters"]["rarity"] == %{"option" => "rare"}
      assert q["filters"]["misc_filters"]["filters"]["corrupted"] == %{"option" => "false"}
      # 1110 displayed (augmented) Armour -> 999
      assert q["filters"]["armour_filters"]["filters"] == %{"ar" => %{"min" => 999}}
      refute Map.has_key?(q["filters"], "weapon_filters")
      refute Map.has_key?(q["filters"], "socket_filters")

      # Life 123 -> 110; cold 34 (crafted) -> 30; chaos 33 (fractured) -> 29,
      # in the total and as its fractured stat; Dexterity 58 -> 52.
      assert q["stats"] == [
               %{
                 "type" => "and",
                 "filters" => [
                   %{"id" => "pseudo.pseudo_total_life", "value" => %{"min" => 110}},
                   %{
                     "id" => "pseudo.pseudo_total_elemental_resistance",
                     "value" => %{"min" => 30}
                   },
                   %{"id" => "pseudo.pseudo_total_chaos_resistance", "value" => %{"min" => 29}},
                   %{"id" => "pseudo.pseudo_total_dexterity", "value" => %{"min" => 52}},
                   %{"id" => "fractured.stat_2923486259", "value" => %{"min" => 29}}
                 ]
               }
             ]
    end

    test "gloves sample, relaxed: the earlier query (80%, any 3 of 4, no armour)" do
      item = parse!(Path.join(@samples, "rare_gloves_fractured_eater.txt"))
      stats = pricing_static("trade_data_stats_belt", :stats) ++ [@fractured_chaos]
      {body, info} = TradeQuery.build(item, stats, nil, :relaxed)
      assert info.mode == :relaxed
      refute Map.has_key?(body["query"]["filters"], "armour_filters")

      assert [%{"type" => "count", "value" => %{"min" => 3}, "filters" => filters}] =
               body["query"]["stats"]

      assert Enum.map(filters, &{&1["id"], &1["value"]["min"]}) == [
               {"pseudo.pseudo_total_life", 98},
               {"pseudo.pseudo_total_elemental_resistance", 27},
               {"pseudo.pseudo_total_chaos_resistance", 26},
               {"pseudo.pseudo_total_dexterity", 46}
             ]
    end

    test "a fractured mod outside the searched totals gets no fractured stat" do
      mods = [
        %Item.Mod{kind: :explicit, text: "+90 to maximum Life", line: ""},
        %Item.Mod{kind: :fractured, text: "+10% to Chaos Resistance", line: ""}
      ]

      item = %Item{rarity: :rare, item_class: "Boots", base_type: "Two-Toned Boots", mods: mods}
      stats = pricing_static("trade_data_stats_belt", :stats) ++ [@fractured_chaos]
      {body, _} = TradeQuery.build(item, stats, nil)

      # Chaos 10 is below the 15 worth searching.
      assert [%{"type" => "and", "filters" => [%{"id" => "pseudo.pseudo_total_life"}]}] =
               body["query"]["stats"]
    end

    test "weapon: pDPS and eDPS at 90%, value mods at 90%, all in one 'and' group" do
      item = parse!(Path.join(@fixtures, "synthetic_rare_weapon.txt"))
      assert TradeQuery.strict?(item)
      # (312 + 520) / 2 x 1.37 = 569.92; ((41 + 76) / 2 + (9 + 158) / 2) x 1.37 = 194.54
      assert item.weapon.physical_dps == 569.92
      assert item.weapon.elemental_dps == 194.54

      # Synthetic stat ids: only the text-to-id mapping matters here.
      entries =
        for {id, text} <- [
              {"explicit.stat_a", "#% increased Physical Damage"},
              {"explicit.stat_b", "Adds # to # Physical Damage"},
              {"explicit.stat_c", "Adds # to # Cold Damage"},
              {"explicit.stat_d", "Adds # to # Lightning Damage"},
              {"explicit.stat_e", "#% increased Attack Speed"},
              {"explicit.stat_f", "+#% to Global Critical Strike Multiplier"}
            ],
            do: %{id: id, text: text, type: "explicit", options: nil}

      stats = [%{id: "explicit", label: "Explicit", entries: entries}]

      {body, info} = TradeQuery.build(item, stats, nil)
      q = body["query"]

      assert q["filters"]["weapon_filters"]["filters"] == %{
               "pdps" => %{"min" => 512},
               "edps" => %{"min" => 175}
             }

      refute Map.has_key?(q["filters"], "armour_filters")
      assert q["filters"]["socket_filters"]["filters"]["links"] == %{"min" => 5}

      # 170% -> 153; adds 30-60 (avg 45) -> 40; cold 41-76 (58.5) -> 52;
      # 22% -> 19; 29% -> 26. The tier-5 lightning mod is left out.
      assert [%{"type" => "and", "filters" => filters}] = q["stats"]

      assert Enum.map(filters, &{&1["id"], &1["value"]["min"]}) == [
               {"explicit.stat_a", 153},
               {"explicit.stat_b", 40},
               {"explicit.stat_c", 52},
               {"explicit.stat_e", 19},
               {"explicit.stat_f", 26}
             ]

      assert "Adds 9 to 158 Lightning Damage" in info.dropped

      # Relaxed: no DPS filters, 80%, any n - 1.
      {relaxed, _} = TradeQuery.build(item, stats, nil, :relaxed)
      refute Map.has_key?(relaxed["query"]["filters"], "weapon_filters")
      assert [%{"type" => "count", "value" => %{"min" => 4}}] = relaxed["query"]["stats"]
    end

    test "evasion / energy shield: only the defences the item shows" do
      item = %Item{
        rarity: :rare,
        item_class: "Body Armours",
        base_type: "Sadist Garb",
        defences: %{armour: nil, evasion: 1200, energy_shield: 250}
      }

      {body, _} = TradeQuery.build(item, nil, nil)

      assert body["query"]["filters"]["armour_filters"]["filters"] == %{
               "ev" => %{"min" => 1080},
               "es" => %{"min" => 225}
             }
    end

    test "only rare gear is strict: magic, uniques, cluster jewels, maps stay relaxed" do
      refute TradeQuery.strict?(%Item{rarity: :magic, item_class: "Gloves"})
      refute TradeQuery.strict?(%Item{rarity: :unique, item_class: "Gloves"})
      refute TradeQuery.strict?(%Item{rarity: :rare, item_class: "Maps"})
      refute TradeQuery.strict?(%Item{rarity: :rare, item_class: nil})

      cluster = parse!(Path.join(@fixtures, "synthetic_cluster_large.txt"))
      refute TradeQuery.strict?(cluster)
      assert {_, %{mode: :relaxed}} = TradeQuery.build(cluster, nil, nil, :strict)

      item = %Item{
        rarity: :magic,
        item_class: "Gloves",
        base_type: "Leviathan Gauntlets",
        defences: %{armour: 500, evasion: nil, energy_shield: nil}
      }

      {body, info} = TradeQuery.build(item, nil, nil)
      assert info.mode == :relaxed
      refute Map.has_key?(Map.get(body["query"], "filters", %{}), "armour_filters")
    end
  end

  describe "PC-4 core (2 key stats at 100%, 2026-11-25)" do
    alias Quicksilver.Pricing.CorePriorities

    @fractured_chaos_core %{
      id: "fractured",
      label: "Fractured",
      entries: [
        %{
          id: "fractured.stat_2923486259",
          text: "+#% to Chaos Resistance",
          type: "fractured",
          options: nil
        }
      ]
    }

    defp explicit_stats(pairs) do
      entries = for {id, text} <- pairs, do: %{id: id, text: text, type: "explicit", options: nil}
      [%{id: "explicit", label: "Explicit", entries: entries}]
    end

    test "gloves sample: chaos res and life at 100% plus the fractured chaos stat; no ar, no dex" do
      item = parse!(Path.join(@samples, "rare_gloves_fractured_eater.txt"))
      stats = pricing_static("trade_data_stats_belt", :stats) ++ [@fractured_chaos_core]

      {body, info} = TradeQuery.core(item, stats, nil, CorePriorities.defaults())
      assert info.keys == [:chaos_res, :life]

      assert body == %{
               "sort" => %{"price" => "asc"},
               "query" => %{
                 "status" => %{"option" => "online"},
                 "type" => "Leviathan Gauntlets",
                 "filters" => %{
                   "type_filters" => %{"filters" => %{"rarity" => %{"option" => "rare"}}},
                   "misc_filters" => %{"filters" => %{"corrupted" => %{"option" => "false"}}}
                 },
                 "stats" => [
                   %{
                     "type" => "and",
                     "filters" => [
                       %{
                         "id" => "pseudo.pseudo_total_chaos_resistance",
                         "value" => %{"min" => 33}
                       },
                       %{"id" => "pseudo.pseudo_total_life", "value" => %{"min" => 123}},
                       %{"id" => "fractured.stat_2923486259", "value" => %{"min" => 33}}
                     ]
                   }
                 ]
               }
             }
    end

    test "weapon: the larger DPS first, then crit multi; links kept; no other filters" do
      item = parse!(Path.join(@fixtures, "synthetic_rare_weapon.txt"))

      stats =
        explicit_stats([
          {"explicit.stat_a", "#% increased Physical Damage"},
          {"explicit.stat_f", "+#% to Global Critical Strike Multiplier"}
        ])

      {body, info} = TradeQuery.core(item, stats, nil, CorePriorities.defaults())
      assert info.keys == [:pdps, :crit_multi]
      q = body["query"]

      assert q["type"] == "Vaal Axe"
      # pDPS 569.92 > eDPS 194.54
      assert q["filters"]["weapon_filters"] == %{"filters" => %{"pdps" => %{"min" => 569}}}
      assert q["filters"]["socket_filters"]["filters"]["links"] == %{"min" => 5}
      refute Map.has_key?(q["filters"], "armour_filters")

      assert q["stats"] == [
               %{
                 "type" => "and",
                 "filters" => [%{"id" => "explicit.stat_f", "value" => %{"min" => 29}}]
               }
             ]

      # "Weapons" covers every weapon class without its own entry.
      assert CorePriorities.keys_for(%{"Weapons" => [:edps]}, "Wands") == [:edps]
    end

    test "boots: movement speed first; a tier > 3 mod is skipped; attributes = the largest" do
      mods = [
        %Item.Mod{kind: :explicit, text: "30% increased Movement Speed", line: "", tier: 4},
        %Item.Mod{kind: :explicit, text: "+45 to Strength", line: "", tier: 2},
        %Item.Mod{kind: :explicit, text: "+52 to Intelligence", line: "", tier: 1},
        %Item.Mod{kind: :explicit, text: "+20% to Fire Resistance", line: "", tier: 5}
      ]

      item = %Item{rarity: :rare, item_class: "Boots", base_type: "Two-Toned Boots", mods: mods}

      stats =
        pricing_static("trade_data_stats_belt", :stats) ++
          explicit_stats([{"explicit.ms", "#% increased Movement Speed"}])

      # Boots: movement speed (tier 4: skipped), life (45 Str -> 22: below 40),
      # chaos (none), ele res (20: below 30), attributes -> Intelligence 52.
      {body, info} = TradeQuery.core(item, stats, nil, CorePriorities.defaults())
      assert info.keys == [:int]

      assert body["query"]["stats"] == [
               %{
                 "type" => "and",
                 "filters" => [
                   %{"id" => "pseudo.pseudo_total_intelligence", "value" => %{"min" => 52}}
                 ]
               }
             ]

      # With a tier-1 movement speed mod it comes first.
      fast = %{item | mods: [%{hd(mods) | tier: 1} | tl(mods)]}
      {body, info} = TradeQuery.core(fast, stats, nil, CorePriorities.defaults())
      assert info.keys == [:movement_speed, :int]

      assert [%{"filters" => [%{"id" => "explicit.ms", "value" => %{"min" => 30}}, _]}] =
               body["query"]["stats"]
    end

    test "es: an armour piece's displayed Energy Shield; elsewhere the ES mod" do
      helmet = %Item{
        rarity: :rare,
        item_class: "Helmets",
        base_type: "Hubris Circlet",
        defences: %{armour: nil, evasion: nil, energy_shield: 300}
      }

      {body, info} = TradeQuery.core(helmet, nil, nil, %{"Helmets" => [:es]})
      assert info.keys == [:es]

      assert body["query"]["filters"]["armour_filters"] == %{
               "filters" => %{"es" => %{"min" => 300}}
             }

      refute Map.has_key?(body["query"], "stats")

      ring = %Item{
        rarity: :rare,
        item_class: "Rings",
        base_type: "Moonstone Ring",
        mods: [%Item.Mod{kind: :explicit, text: "+38 to maximum Energy Shield", line: ""}]
      }

      stats = explicit_stats([{"explicit.es", "+# to maximum Energy Shield"}])
      {body, _} = TradeQuery.core(ring, stats, nil, %{"Rings" => [:es]})

      assert body["query"]["stats"] == [
               %{
                 "type" => "and",
                 "filters" => [%{"id" => "explicit.es", "value" => %{"min" => 38}}]
               }
             ]
    end

    test "nothing to search → nil (the core step is skipped); not rare gear → nil" do
      item = parse!(Path.join(@samples, "rare_gloves_fractured_eater.txt"))
      stats = pricing_static("trade_data_stats_belt", :stats)
      assert TradeQuery.core(item, stats, nil, %{"Gloves" => []}) == nil
      assert TradeQuery.core(item, stats, nil, %{"Gloves" => [:movement_speed, :es]}) == nil

      assert TradeQuery.core(%{item | rarity: :magic}, stats, nil, CorePriorities.defaults()) ==
               nil
    end
  end

  test "QA m5: numbers keep their sign; negative values get no min" do
    assert TradeQuery.numbers("-10% to Chaos Resistance") == [-10.0]
    assert TradeQuery.numbers("Adds 10 to 20.5 Fire Damage") == [10.0, 20.5]
  end

  test "rare cluster jewel: enchant stats are searched" do
    item = parse!(Path.join(@fixtures, "synthetic_cluster_large.txt"))
    {body, _info} = TradeQuery.build(item, static(:stats), nil)
    [%{"filters" => filters}] = body["query"]["stats"]

    assert %{"id" => "enchant.stat_3086156145", "value" => %{"min" => _}} =
             Enum.find(filters, &(&1["id"] == "enchant.stat_3086156145"))
  end

  test "magic item: base type from the trade item list" do
    # "Ruby Ring" is only a unique's base in the trimmed fixture: not used.
    item = %Item{rarity: :magic, name: "Shining Seaglass Amulet of the Whelpling", mods: []}
    {body, _} = TradeQuery.build(item, static(:stats), static(:items))
    assert body["query"]["type"] == "Seaglass Amulet"
    assert body["query"]["filters"]["type_filters"]["filters"]["rarity"] == %{"option" => "magic"}
  end

  test "QA M2: Foulborn unique searched under its plain name (the trade item list has no Foulborn names)" do
    items = pricing_static("trade_data_items_gems", :items)
    entries = Enum.flat_map(items, & &1.entries)
    assert Enum.any?(entries, &(&1.name == "Headhunter" and &1.unique))
    refute Enum.any?(entries, &(is_binary(&1.name) and String.starts_with?(&1.name, "Foulborn")))

    item = parse!(Path.join(@samples, "foulborn_headhunter_ultra_rare.txt"))
    {body, _} = TradeQuery.build(item, pricing_static("trade_data_stats_belt", :stats), items)
    assert body["query"]["name"] == "Headhunter"
    assert body["query"]["type"] == "Leather Belt"
    # Its mutated mod ("... every 0.25 seconds") has no stat with that text.
    refute Map.has_key?(body["query"], "stats")
  end

  test "QA M2: transfigured gems use base + discriminator from the trade item list" do
    items = pricing_static("trade_data_items_gems", :items)
    gem = parse!(Path.join(@samples, "transfigured_gem.txt"))
    {body, _} = TradeQuery.build(gem, nil, items)

    assert body["query"]["type"] == %{
             "option" => "Lightning Tendrils",
             "discriminator" => "alt_x"
           }

    vaal = %{gem | name: "Vaal Ice Shot (Ice Shot of Penetration)"}
    {body, _} = TradeQuery.build(vaal, nil, items)
    assert body["query"]["type"] == %{"option" => "Vaal Ice Shot", "discriminator" => "alt_x"}

    # Without the item list (or for a normal gem): the name as type.
    {body, _} = TradeQuery.build(gem, nil, nil)
    assert body["query"]["type"] == "Lightning Tendrils of Eccentricity"
  end

  test "PC-9 gems: level and quality" do
    gem = parse!(Path.join(@samples, "transfigured_gem.txt"))
    {body, _} = TradeQuery.build(gem, nil, nil)
    misc = body["query"]["filters"]["misc_filters"]["filters"]
    assert misc["gem_level"] == %{"min" => 20}
    assert misc["quality"] == %{"min" => 19}
    assert misc["corrupted"] == %{"option" => "true"}
  end

  test "six-link and map filters" do
    body = parse!(Path.join(@fixtures, "synthetic_six_link_body.txt"))
    {q, _} = TradeQuery.build(body, nil, nil)
    assert q["query"]["filters"]["socket_filters"]["filters"]["links"] == %{"min" => 6}

    map = parse!(Path.join(@fixtures, "synthetic_map_blighted.txt"))
    {q, _} = TradeQuery.build(%{map | rarity: :normal}, nil, nil)
    assert q["query"]["type"] == "Strand Map"
    mf = q["query"]["filters"]["map_filters"]["filters"]
    assert mf["map_tier"] == %{"min" => 16, "max" => 16}
    assert mf["map_blighted"] == %{"option" => "true"}
  end

  describe "Estimate" do
    @rows [
      %{id: "divine", name: "Divine Orb", chaos: 200.0},
      %{id: "alch", name: "Orb of Alchemy", chaos: 0.5},
      %{id: "orb-of-fusing", name: "Orb of Fusing", chaos: 0.8}
    ]

    defp listing(amount, cur), do: %{price: %{amount: amount, currency: cur, type: "~price"}}

    test "converts by id, then by name via trade static; skips unconvertible and unpriced" do
      listings = [
        listing(2, "chaos"),
        listing(1, "divine"),
        listing(4, "alch"),
        # trade id "fusing" ≠ poe.ninja id; found by name "Orb of Fusing"
        listing(10, "fusing"),
        listing(3, "mirror-of-nothing"),
        %{price: nil}
      ]

      assert Estimate.unknown_currencies(listings, @rows) == ["fusing", "mirror-of-nothing"]
      assert Estimate.listings(listings, @rows) == [2.0, 200.0, 2.0]
      assert Estimate.listings(listings, @rows, static(:static)) == [2.0, 200.0, 2.0, 8.0]
    end

    test "spread, value, trade confidence" do
      assert Estimate.spread([5, 1, 3]) == {1.0, 3.0, 5.0}
      assert Estimate.spread([4, 1, 3, 2]) == {1.0, 2.5, 4.0}
      assert Estimate.value(300, 200.0) == %{chaos: 300.0, divine: 1.5}
      assert Estimate.trade_confidence(10) == "high"
      assert Estimate.trade_confidence(5) == "medium"
      assert Estimate.trade_confidence(3) == "low"
    end
  end
end
