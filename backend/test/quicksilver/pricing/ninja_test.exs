defmodule Quicksilver.Pricing.NinjaTest do
  # PC-3 (poe.ninja matching per kind), PC-9 (confidence thresholds).
  # Unique lines are the recorded UniqueAccessory overview (trimmed), parsed by
  # the integrations parser; other kinds use hand-made lines in that shape.
  use ExUnit.Case, async: true

  alias Quicksilver.Integrations.FixtureHTTP
  alias Quicksilver.Items.Item
  alias Quicksilver.Items.Parser, as: ItemParser
  alias Quicksilver.Pricing.Ninja

  @samples Path.expand("../../../../shared/samples", __DIR__)
  @fixtures Path.expand("../../fixtures/items", __DIR__)

  defp accessory_lines do
    {_, _, body} = FixtureHTTP.load("ninja_stash_uniqueaccessory_covens")
    {:ok, lines} = Quicksilver.Integrations.Parser.stash_items(body, "UniqueAccessory")
    lines
  end

  defp parse!(path) do
    {:ok, item} = path |> File.read!() |> ItemParser.parse()
    item
  end

  defp line(fields) do
    Map.merge(
      %{
        name: nil,
        base_type: nil,
        variant: nil,
        links: nil,
        gem_level: nil,
        gem_quality: nil,
        corrupted: false,
        map_tier: nil,
        ilvl: nil,
        influences: nil,
        cluster_passives: nil,
        chaos: 1.0,
        divine: nil,
        listing_count: 50
      },
      Map.new(fields)
    )
  end

  describe "PC-3 uniques" do
    test "Headhunter: exact name, the non-Foulborn line" do
      item = parse!(Path.join(@fixtures, "synthetic_unique_belt.txt"))
      assert {:ok, line, :exact} = Ninja.match(:unique_accessory, item, accessory_lines())
      assert line.name == "Headhunter"
      assert line.chaos == 52_586.0
      assert Ninja.confidence(line, :exact) == "high"
    end

    test "Foulborn Headhunter: resolved exactly to its variant by the mutated mod (Soul Eater)" do
      item = parse!(Path.join(@samples, "foulborn_headhunter_ultra_rare.txt"))
      assert item.foulborn
      assert {:ok, line, :exact} = Ninja.match(:unique_accessory, item, accessory_lines())
      assert line.name == "Foulborn Headhunter"
      assert line.variant == "Soul Eater"
      assert line.chaos == 32_003.0
    end

    test "Foulborn: the line requiring the most mods wins; an unlisted variant is no match" do
      both = %Item{
        rarity: :unique,
        foulborn: true,
        name: "Foulborn Headhunter",
        base_type: "Leather Belt",
        mods: [
          %Item.Mod{kind: :explicit, text: "Culling Strike", line: "Culling Strike"},
          %Item.Mod{
            kind: :explicit,
            text: "Rare and Unique Enemies within 120 metres have Minimap Icons",
            line: "Rare and Unique Enemies within 120 metres have Minimap Icons"
          }
        ]
      }

      assert {:ok, %{variant: "Culling Strike, Minimap Icons", chaos: 263_040.0}, :exact} =
               Ninja.match(:unique_accessory, both, accessory_lines())

      none = %{
        both
        | mods: [%Item.Mod{kind: :explicit, text: "+50 to Strength", line: "+50 to Strength"}]
      }

      assert Ninja.match(:unique_accessory, none, accessory_lines()) == :no_match
    end

    test "Foulborn variants without mutated mods on the lines stay ambiguous (most listed, low)" do
      item = parse!(Path.join(@samples, "foulborn_headhunter_ultra_rare.txt"))

      lines =
        for l <- accessory_lines(),
            l.name == "Foulborn Headhunter",
            do: %{l | mutated_modifiers: [], mutated_optional: []}

      assert {:ok, line, :ambiguous} = Ninja.match(:unique_accessory, item, lines)
      assert line.listing_count == 4
      assert Ninja.confidence(line, :ambiguous) == "low"
    end

    test "Foulborn Anathema: either/or optional mutated mods match as range templates" do
      lines = accessory_lines()
      [anathema] = for l <- lines, l.name == "Foulborn Anathema", do: l
      assert anathema.mutated_optional != []

      item = fn text ->
        %Item{
          rarity: :unique,
          foulborn: true,
          name: "Foulborn Anathema",
          base_type: "Moonstone Ring",
          mods: [%Item.Mod{kind: :explicit, text: text, line: text}]
        }
      end

      for text <- [
            "Curse Skills have 20% increased Skill Effect Duration",
            "Curse Skills have 7% reduced Skill Effect Duration"
          ] do
        assert {:ok, %{name: "Foulborn Anathema", chaos: 35.0}, :exact} =
                 Ninja.match(:unique_accessory, item.(text), lines)
      end

      assert Ninja.match(:unique_accessory, item.("+20 to maximum Mana"), lines) == :no_match
    end

    test "unidentified unique matches by base only when one unique has that base" do
      item = %Item{rarity: :unique, name: nil, base_type: "Leather Belt", unidentified: true}
      one = [line(name: "Headhunter", base_type: "Leather Belt")]
      two = one ++ [line(name: "Other Belt", base_type: "Leather Belt")]
      assert {:ok, %{name: "Headhunter"}, :exact} = Ninja.match(:unique_accessory, item, one)
      assert Ninja.match(:unique_accessory, item, two) == :no_match
    end

    test "links: 6-link takes the 6L line, others the unlinked line" do
      lines = [
        line(name: "Kaom's Heart", base_type: "Glorious Plate", chaos: 100.0),
        line(name: "Kaom's Heart", base_type: "Glorious Plate", links: 6, chaos: 300.0)
      ]

      six = %Item{
        rarity: :unique,
        name: "Kaom's Heart",
        base_type: "Glorious Plate",
        sockets: %{links: 6}
      }

      four = %{six | sockets: %{links: 4}}

      assert {:ok, %{chaos: 300.0}, :exact} = Ninja.match(:unique_armour, six, lines)
      assert {:ok, %{chaos: 100.0}, :exact} = Ninja.match(:unique_armour, four, lines)
    end

    test "no entry → :no_match" do
      item = %Item{rarity: :unique, name: "Not A Real Unique", base_type: "Leather Belt"}
      assert Ninja.match(:unique_accessory, item, accessory_lines()) == :no_match
    end
  end

  describe "PC-3 gems" do
    setup do
      lines = [
        line(
          name: "Lightning Tendrils of Eccentricity",
          gem_level: 20,
          gem_quality: 20,
          chaos: 10.0
        ),
        line(
          name: "Lightning Tendrils of Eccentricity",
          gem_level: 20,
          gem_quality: 0,
          corrupted: true,
          chaos: 4.0
        ),
        line(
          name: "Lightning Tendrils of Eccentricity",
          gem_level: 21,
          gem_quality: 20,
          corrupted: true,
          chaos: 40.0
        ),
        line(name: "Lightning Tendrils of Eccentricity", gem_level: 1, gem_quality: 0, chaos: 1.0)
      ]

      %{lines: lines, gem: parse!(Path.join(@samples, "transfigured_gem.txt"))}
    end

    test "level, corruption, and the best quality bucket not above the item's", %{
      lines: l,
      gem: g
    } do
      # level 20, quality 19, corrupted → the 20/0 corrupted line
      assert {:ok, %{chaos: 4.0}, :exact} = Ninja.match(:gem, g, l)
    end

    test "a level with no line → the nearest level below, approximate (low confidence)",
         %{lines: l, gem: g} do
      g = %{g | corrupted: false, gem: %{g.gem | level: 15, quality: 0}}
      assert {:ok, %{chaos: 1.0} = line, :approx} = Ninja.match(:gem, g, l)
      assert Ninja.confidence(line, :approx) == "low"
    end
  end

  test "PC-3 exchange kinds match by name" do
    rows = [%{id: "sacred-orb", name: "Sacred Orb", chaos: 3.5, volume_chaos: 700.0}]
    item = parse!(Path.join(@samples, "sacred_orb.txt"))
    assert {:ok, %{chaos: 3.5} = row, :exact} = Ninja.match(:currency, item, rows)
    # no listing count: traded units (700 / 3.5 = 200) give the confidence
    assert Ninja.confidence(row, :exact) == "high"
    assert Ninja.match(:fragment, item, [%{name: "Other", chaos: 1.0}]) == :no_match
  end

  test "PC-3 maps: generic \"Blighted Map (Tier N)\" lines by tier; a named line wins" do
    item = parse!(Path.join(@fixtures, "synthetic_map_blighted.txt"))

    lines = [
      line(name: "Blighted Map (Tier 16)", map_tier: 16, chaos: 7.0),
      line(name: "Blighted Map (Tier 15)", map_tier: 15, chaos: 5.0)
    ]

    assert {:ok, %{chaos: 7.0}, :exact} = Ninja.match(:blighted_map, item, lines)

    named = [line(name: "Blighted Strand Map", map_tier: nil, chaos: 9.0) | lines]
    assert {:ok, %{chaos: 9.0}, :exact} = Ninja.match(:blighted_map, item, named)

    plain = %{item | map: %{item.map | blighted: false}}

    assert {:ok, %{chaos: 2.0}, :exact} =
             Ninja.match(:map, plain, [line(name: "Map (Tier 16)", map_tier: 16, chaos: 2.0)])

    assert Ninja.match(:map, plain, [line(name: "Map (Tier 15)", map_tier: 15)]) == :no_match
  end

  test "PC-3 unique maps: the generic \"Map (Tier N)\" base doesn't block the match" do
    item = %Item{
      rarity: :unique,
      name: "Maelström of Chaos",
      base_type: "Atoll Map",
      item_class: "Maps"
    }

    lines = [line(name: "Maelström of Chaos", base_type: "Map (Tier 5)", chaos: 3.0)]
    assert {:ok, %{chaos: 3.0}, :exact} = Ninja.match(:unique_map, item, lines)
  end

  test "PC-3 cluster jewels: size, passives, enchant name, ilvl bucket" do
    item = parse!(Path.join(@samples, "large_cluster.txt"))

    lines = [
      line(
        name: "10% increased Elemental Damage",
        base_type: "Large Cluster Jewel",
        cluster_passives: 12,
        ilvl: 75,
        chaos: 2.0
      ),
      line(
        name: "10% increased Elemental Damage",
        base_type: "Large Cluster Jewel",
        cluster_passives: 12,
        ilvl: 84,
        chaos: 9.0
      ),
      line(
        name: "10% increased Elemental Damage",
        base_type: "Large Cluster Jewel",
        cluster_passives: 8,
        ilvl: 75,
        chaos: 3.0
      )
    ]

    # ilvl 81 → the 75 bucket, 12 passives
    assert {:ok, %{chaos: 2.0}, :exact} = Ninja.match(:cluster_jewel, item, lines)
  end

  test "PC-3 bases: influences as a set, ilvl bucket, none below 82" do
    item = %Item{
      rarity: :normal,
      base_type: "Hubris Circlet",
      item_level: 85,
      influences: [:hunter, :shaper]
    }

    lines = [
      line(
        name: "Hubris Circlet",
        base_type: "Hubris Circlet",
        ilvl: 84,
        influences: ["Shaper", "Hunter"],
        chaos: 30.0
      ),
      line(
        name: "Hubris Circlet",
        base_type: "Hubris Circlet",
        ilvl: 86,
        influences: ["Shaper", "Hunter"],
        chaos: 90.0
      ),
      line(
        name: "Hubris Circlet",
        base_type: "Hubris Circlet",
        ilvl: 84,
        influences: [],
        chaos: 1.0
      )
    ]

    assert {:ok, %{chaos: 30.0}, :exact} = Ninja.match(:base, item, lines)
    assert Ninja.match(:base, %{item | item_level: 70}, lines) == :no_match
  end

  test "PC-9 confidence thresholds: <5 low, 5-19 medium, >=20 high" do
    assert {5, 20} = Ninja.thresholds()
    assert Ninja.confidence(%{listing_count: 4}, :exact) == "low"
    assert Ninja.confidence(%{listing_count: 5}, :exact) == "medium"
    assert Ninja.confidence(%{listing_count: 19}, :exact) == "medium"
    assert Ninja.confidence(%{listing_count: 20}, :exact) == "high"
    assert Ninja.confidence(%{listing_count: 500}, :ambiguous) == "low"
    assert Ninja.confidence(%{chaos: 1.0}, :exact) == "medium"
  end
end
