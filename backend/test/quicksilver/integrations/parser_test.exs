defmodule Quicksilver.Integrations.ParserTest do
  # DASH-1 (currency rates in chaos and divine), NFR-MNT-1 (recorded responses).
  # Shapes from recorded responses (DATA_SOURCES.md "Endpoints").
  use ExUnit.Case, async: true

  alias Quicksilver.Integrations.{FixtureHTTP, Parser}

  defp body(name), do: name |> FixtureHTTP.load() |> elem(2)

  test "trade leagues: PC only, source order, id + text" do
    assert {:ok, leagues} = Parser.trade_leagues(body("trade_leagues"))
    assert length(leagues) == 8
    assert hd(leagues) == %{id: "Covens", text: "Covens"}
    assert Enum.map(leagues, & &1.id) |> Enum.take(-1) == ["Hardcore Ruthless"]

    assert {:error, :bad_shape} =
             Parser.trade_leagues(%{"result" => [%{"id" => "X", "realm" => "xbox"}]})

    assert {:error, :bad_shape} = Parser.trade_leagues([])
  end

  test "poe.ninja index-state: economy league names" do
    assert {:ok, ["Covens", "Hardcore Covens", "Standard", "Hardcore"]} =
             Parser.ninja_economy_leagues(body("ninja_index_state"))
  end

  test "exchange overview → rate rows" do
    assert {:ok, %{divine_chaos: dc, rows: rows}} =
             Parser.exchange_rates(body("ninja_exchange_currency_covens"))

    assert dc == 216.2
    assert length(rows) == 106
    assert rows == Enum.sort_by(rows, & &1.chaos, :desc)

    divine = Enum.find(rows, &(&1.id == "divine"))
    assert %{name: "Divine Orb", chaos: 216.2, divine: 1.0, change_7d: 245.4} = divine
    assert divine.volume_chaos == 12_321_486.0

    chaos = Enum.find(rows, &(&1.id == "chaos"))
    assert chaos.chaos == 1.0
    assert_in_delta chaos.divine, 1 / 216.2, 1.0e-9
  end

  test "exchange: divine rate falls back to core.rates when there is no divine line" do
    b = body("ninja_exchange_currency_covens")
    b = %{b | "lines" => Enum.reject(b["lines"], &(&1["id"] == "divine"))}
    assert {:ok, %{divine_chaos: dc}} = Parser.exchange_rates(b)
    assert_in_delta dc, 1 / 0.004626, 1.0e-6
  end

  # TP-RATES-013
  test "change_7d and volume_chaos are nil when the line has no sparkline or volume" do
    b = body("ninja_exchange_currency_covens")

    strip = fn
      %{"id" => "chaos"} = l -> Map.drop(l, ["sparkline", "volumePrimaryValue"])
      %{"id" => "mirror"} = l -> %{l | "sparkline" => nil, "volumePrimaryValue" => nil}
      %{"id" => "mirror-shard"} = l -> put_in(l, ["sparkline", "totalChange"], nil)
      l -> l
    end

    assert {:ok, %{rows: rows}} =
             Parser.exchange_rates(%{b | "lines" => Enum.map(b["lines"], strip)})

    row = fn id -> Enum.find(rows, &(&1.id == id)) end

    assert %{chaos: 1.0, change_7d: nil, volume_chaos: nil} = row.("chaos")
    assert %{chaos: 95_564.0, change_7d: nil, volume_chaos: nil} = row.("mirror")
    assert %{change_7d: nil, volume_chaos: v} = row.("mirror-shard")
    assert is_float(v)
    # Untouched rows keep their values.
    assert %{change_7d: 245.4, volume_chaos: 12_321_486.0} = row.("divine")
    # A null row is still JSON-encodable for rates.update.
    assert Jason.encode!(row.("chaos")) =~ ~s("change_7d":null)
  end

  test "empty lines mean an unsupported type, not 'no prices'" do
    assert {:error, :unsupported_type} =
             Parser.exchange_rates(%{"core" => %{}, "lines" => [], "items" => []})

    assert {:error, :unsupported_type} = Parser.stash_items(%{"lines" => []})
    assert {:error, :bad_shape} = Parser.exchange_rates(%{"nope" => 1})
  end

  test "stash item overview → item lines" do
    assert {:ok, [first | _] = items} =
             Parser.stash_items(body("ninja_stash_uniqueaccessory_covens"))

    assert length(items) == 16

    assert %{
             name: "Foulborn Headhunter",
             base_type: "Leather Belt",
             chaos: 263_040.0,
             divine: 1200.0,
             listing_count: 1,
             variant: "Culling Strike, Minimap Icons"
           } = first
  end

  # PC-3: the fields B4 matches on, per stash type (recorded 2026-11-23).
  test "stash lines: gems (level, quality default 0, corrupted, kind)" do
    assert {:ok, [corrupted, plain, transfigured, vaal]} =
             Parser.stash_items(body("ninja_stash_skillgem_covens"), "SkillGem")

    assert %{
             name: "Infused Channelling Support",
             variant: "21/23c",
             gem_level: 21,
             gem_quality: 23,
             corrupted: true,
             gem_kind: nil,
             frame_type: 4,
             ilvl: nil,
             influences: nil
           } = corrupted

    assert %{gem_level: 1, gem_quality: 0, corrupted: false, gem_kind: "exceptional"} = plain
    assert %{name: "Arc of Oscillating", gem_kind: "transfigured", gem_quality: 20} = transfigured

    assert %{
             name: "Vaal Ice Shot (Ice Shot of Penetration)",
             base_type: "Vaal Ice Shot",
             corrupted: true
           } = vaal
  end

  test "stash lines: bases (ilvl bucket, influences)" do
    assert {:ok, [influenced, plain]} =
             Parser.stash_items(body("ninja_stash_basetype_covens"), "BaseType")

    assert %{
             name: "Unset Ring",
             item_type: "Ring",
             ilvl: 85,
             level_required: 85,
             influences: ["Shaper", "Hunter"],
             chaos: 133_855.0,
             listing_count: 1
           } = influenced

    assert %{name: "Focused Amulet", ilvl: 86, influences: [], variant: nil} = plain
  end

  test "stash lines: cluster jewels (enchant name, passives, ilvl)" do
    assert {:ok, [large | _]} =
             Parser.stash_items(body("ninja_stash_clusterjewel_covens"), "ClusterJewel")

    assert %{
             name: "Minions deal 10% increased Damage",
             base_type: "Large Cluster Jewel",
             cluster_passives: 12,
             ilvl: 84,
             chaos: 4835.0,
             divine: 25.0
           } = large
  end

  test "stash lines: map tiers from name or base type" do
    assert {:ok, [t16, vaal_temple]} = Parser.stash_items(body("ninja_stash_map_covens"), "Map")
    assert %{name: "Map (Tier 16)", map_tier: 16, variant: "Gen-24", listing_count: 181_826} = t16
    assert %{base_type: "Vaal Temple Map", map_tier: nil} = vaal_temple

    assert {:ok, [%{name: "Replica Cortex", map_tier: 14} | _]} =
             Parser.stash_items(body("ninja_stash_uniquemap_covens"), "UniqueMap")

    assert {:ok, [%{map_tier: 5} | _]} =
             Parser.stash_items(body("ninja_stash_blightedmap_covens"), "BlightedMap")
  end

  test "stash lines: uniques (links, variant, foulborn, item type)" do
    assert {:ok, [plain, six_link]} =
             Parser.stash_items(body("ninja_stash_uniqueweapon_covens"), "UniqueWeapon")

    assert %{
             name: "The Covetous Dark",
             base_type: "Eye Gouger",
             item_type: "Claw",
             links: nil,
             foulborn: false,
             corrupted: false,
             frame_type: 3
           } = plain

    assert %{name: "Foulborn Tremor Rod", links: 6, variant: "Mine Auras", foulborn: true} =
             six_link
  end

  # B4: Foulborn variants differ only by their mutated modifiers (a Soul Eater
  # Headhunter must not resolve to the Culling Strike line).
  test "stash lines: Foulborn uniques carry their mutated modifier texts" do
    assert {:ok, items} =
             Parser.stash_items(body("ninja_stash_uniqueaccessory_covens"), "UniqueAccessory")

    hh = for %{name: "Foulborn Headhunter"} = l <- items, into: %{}, do: {l.variant, l}

    assert %{
             mutated_modifiers: [
               "Eat a Soul when you Hit a Rare or Unique Enemy, no more than once every 0.25 seconds"
             ],
             mutated_optional: [],
             chaos: 32_003.0,
             foulborn: true
           } = hh["Soul Eater"]

    assert %{mutated_modifiers: ["Culling Strike"], chaos: 113_524.0} = hh["Culling Strike"]

    assert hh["Culling Strike, Minimap Icons"].mutated_modifiers == [
             "Culling Strike",
             "Rare and Unique Enemies within 120 metres have Minimap Icons"
           ]

    # Plain uniques: empty lists, not nil.
    assert %{mutated_modifiers: [], mutated_optional: [], foulborn: false} =
             Enum.find(items, &(&1.name == "Headhunter"))

    # Either/or alternatives (`optional: true`), ranges kept in the text.
    anathema = Enum.find(items, &(&1.name == "Foulborn Anathema"))

    assert anathema.mutated_optional == [
             "Curse Skills have (1-34)% increased Skill Effect Duration",
             "Curse Skills have (1-34)% reduced Skill Effect Duration"
           ]

    assert anathema.mutated_modifiers == anathema.mutated_optional
  end

  test "exchange rows carry category and details id" do
    assert {:ok, %{rows: rows}} = Parser.exchange_rates(body("ninja_exchange_fragment_covens"))

    assert %{
             name: "An Audience With The King",
             category: "Fragments",
             details_id: "an-audience-with-the-king",
             listing_count: nil
           } = Enum.find(rows, &(&1.id == "an-audience-with-the-king"))

    # Non-currency overviews have no divine line: core.rates.divine is used.
    assert {:ok, %{divine_chaos: d}} = Parser.exchange_rates(body("ninja_exchange_oil_covens"))
    assert_in_delta d, 1 / 0.005147, 0.01
  end

  # PC-4 (trade fetch normalised for pricing), seller data never kept.
  test "trade search: id, total, ids" do
    assert {:ok, s} = Parser.trade_search(body("trade_search_covens"))
    assert s.total == 10_000
    assert length(s.result_ids) == 100
    assert s.complexity == 6
    refute s.inexact
    assert {:error, :bad_shape} = Parser.trade_search(%{"result" => []})
  end

  test "trade fetch: gone listings skipped, missing price is nil, corrupted read" do
    %{"result" => [l1, l2 | _]} = body("trade_fetch_covens")

    l2 =
      l2
      |> put_in(["item", "corrupted"], true)
      |> put_in(["listing", "price"], nil)
      |> put_in(["item", "name"], "")

    assert {:ok, [a, b]} = Parser.trade_listings(%{"result" => [l1, nil, l2]})
    assert a.item.corrupted == false
    assert b.item.corrupted == true
    assert b.price == nil
    assert b.item.name == nil
    assert {:error, :bad_shape} = Parser.trade_listings(%{})
  end
end
