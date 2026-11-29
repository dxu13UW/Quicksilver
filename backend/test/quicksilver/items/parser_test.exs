defmodule Quicksilver.Items.ParserTest do
  # PC-2: item class, rarity, name, base, item level, sockets/links, corruption,
  # influences and implicit/explicit/crafted/fractured mods.
  # PC-7: anything that isn't an item is {:error, :not_an_item}, never a crash.
  #
  # All inputs here are SYNTHETIC (hand-written from the format rules, see
  # test/fixtures/items/README.md). Real samples are tested in samples_test.exs.
  use ExUnit.Case, async: true

  alias Quicksilver.Items.{Item, Parser}
  alias Quicksilver.Items.Item.Mod

  @fixtures Path.expand("../../fixtures/items", __DIR__)

  defp fixture(name), do: File.read!(Path.join(@fixtures, "synthetic_#{name}.txt"))

  defp parse!(name) do
    assert {:ok, %Item{} = item} = Parser.parse(fixture(name))
    item
  end

  defp texts(item, kind), do: item |> Item.mods(kind) |> Enum.map(& &1.text)

  describe "PC-2: equipment" do
    test "rare ring: names, implicit, explicit, crafted, fractured, flags, influences, note" do
      item = parse!("rare_ring")

      assert item.item_class == "Rings"
      assert item.rarity == :rare
      assert item.name == "Gale Coil"
      assert item.base_type == "Two-Stone Ring"
      assert item.item_level == 84
      assert item.requirements == %{level: 40, str: nil, dex: nil, int: nil}
      assert item.sockets == nil
      assert item.fractured
      refute item.corrupted
      assert item.influences == [:hunter, :searing_exarch]

      assert texts(item, :implicit) == ["+14% to Fire and Cold Resistances"]
      assert texts(item, :explicit) == ["+52 to maximum Life", "+38% to Lightning Resistance"]
      assert texts(item, :fractured) == ["+21% to Fire Resistance"]
      assert texts(item, :crafted) == ["+25% to Cold Resistance"]

      assert %Mod{line: "+25% to Cold Resistance (crafted)"} =
               Enum.find(item.mods, &(&1.kind == :crafted))

      assert item.note == %{
               raw: "~price 1.5 divine",
               kind: "~price",
               amount: 1.5,
               currency: "divine"
             }
    end

    test "unique: flavour text is not a mod; corrupted" do
      item = parse!("unique_belt")

      assert {item.name, item.base_type, item.rarity} == {"Headhunter", "Leather Belt", :unique}
      assert item.corrupted
      assert length(Item.mods(item, :explicit)) == 5
      assert texts(item, :implicit) == ["+31 to maximum Life"]
      assert [["A man's soul rules from a cavern of bone, learns and" | _]] = item.other_sections
    end

    test "sockets, links, quality, properties, mirrored, shaper" do
      item = parse!("six_link_body")

      assert item.sockets == %{
               raw: "R-R-G-G-B-B W",
               groups: [~w(R R G G B B), ~w(W)],
               count: 7,
               links: 6
             }

      assert item.quality == 20
      assert item.quality_type == nil
      assert {"Armour", "1102 (augmented)"} in item.properties
      assert item.requirements.str == 180
      assert item.mirrored
      assert item.influences == [:shaper]
    end

    test "unidentified unique: base only, no explicit section" do
      item = parse!("unidentified_unique")

      assert item.unidentified
      assert item.name == nil
      assert item.base_type == "Simple Robe"
      assert item.sockets.links == 6
      assert item.mods == []
    end

    test "magic flask: name kept, base left to the pricer, usage hint not a mod" do
      item = parse!("magic_flask")

      assert item.rarity == :magic
      assert item.name == "Bubbling Divine Life Flask of Staunching"
      assert item.base_type == nil
      assert length(Item.mods(item, :explicit)) == 2
      assert [["Right click to drink." <> _]] = item.other_sections
    end

    test "normal item: Superior / Synthesised stripped from the base; split, synthesised" do
      item = parse!("normal_superior")

      assert item.base_type == "Onyx Amulet"
      assert item.name == "Synthesised Superior Onyx Amulet"
      assert item.synthesised and item.split
      assert item.quality == 8
      assert texts(item, :implicit) == ["+16 to all Attributes"]
    end

    test "Fated (3.30) is stripped from the base of rare and normal items" do
      rare = """
      Item Class: Gloves
      Rarity: Rare
      Golem Grip
      Fated Sorcerer Gloves
      --------
      Item Level: 84
      --------
      +40 to maximum Life
      """

      normal = """
      Item Class: Gloves
      Rarity: Normal
      Superior Fated Paladin Gloves
      --------
      Item Level: 86
      """

      assert {:ok, %{base_type: "Sorcerer Gloves", name: "Golem Grip"}} = Parser.parse(rare)
      assert {:ok, %{base_type: "Paladin Gloves"}} = Parser.parse(normal)
    end

    test "advanced (Ctrl+Alt+C) text: headers dropped, ranges removed, affix noted" do
      item = parse!("advanced_rare")

      assert texts(item, :implicit) == ["+30 to maximum Life"]

      assert [
               %Mod{text: "+48 to maximum Energy Shield", affix: :prefix},
               %Mod{text: "+14% to all Elemental Resistances", affix: :suffix}
             ] = Item.mods(item, :explicit)

      assert item.influences == [:eater_of_worlds]
    end
  end

  describe "PC-2: kinds priced from poe.ninja (ADR-004)" do
    test "currency: stack size, name = base" do
      item = parse!("currency_divine")

      assert {item.rarity, item.name, item.base_type} == {:currency, "Divine Orb", "Divine Orb"}
      assert {item.stack_size, item.max_stack_size} == {7, 10}
      assert item.mods == []
      assert length(item.other_sections) == 2
    end

    test "divination card" do
      item = parse!("divination_card")

      assert {item.rarity, item.name, item.stack_size} == {:divination_card, "The Doctor", 3}
      assert item.mods == []
    end

    test "vaal gem: level, max, quality, tags, corrupted" do
      item = parse!("gem_vaal")

      assert item.rarity == :gem
      assert item.corrupted

      assert %{
               level: 21,
               max_level: true,
               quality: 23,
               vaal: true,
               support: false,
               alt_quality: nil,
               base_name: "Vaal Grace",
               experience: "1/1",
               tags: ["Aura", "Spell", "AoE", "Duration", "Vaal"]
             } = item.gem

      # The requirements' "Level: 72" is not the gem level.
      assert item.requirements.level == 72
    end

    test "legacy alt-quality gem: prefix stripped into base_type" do
      item = parse!("gem_anomalous")

      assert item.name == "Anomalous Added Fire Damage Support"
      assert item.base_type == "Added Fire Damage Support"
      assert %{alt_quality: :anomalous, support: true, level: 1, max_level: false} = item.gem
    end

    test "transfigured gem: name kept verbatim" do
      item = parse!("gem_transfigured")

      assert {item.name, item.base_type} == {"Cleave of Rage", "Cleave of Rage"}
      assert %{level: 20, quality: 20, alt_quality: nil} = item.gem
    end

    test "map: tier, blighted stripped from base, description not a mod" do
      item = parse!("map_blighted")

      assert item.base_type == "Strand Map"
      assert item.name == "Grim Halls"

      assert item.map == %{
               tier: 16,
               blighted: true,
               blight_ravaged: false,
               quantity: 72,
               rarity: 38,
               pack_size: 24
             }

      assert length(Item.mods(item, :explicit)) == 2
      assert [["Travel to this Map" <> _]] = item.other_sections
    end

    test "cluster jewel: size, passives, sockets, small passive grant" do
      item = parse!("cluster_large")

      assert item.cluster == %{
               size: :large,
               passives: 8,
               jewel_sockets: 2,
               small_passive_grants: ["12% increased Fire Damage"]
             }

      assert length(Item.mods(item, :explicit)) == 3
    end
  end

  describe "summary/1 (PROTOCOL price.result item)" do
    test "has exactly the protocol keys" do
      summary = Item.summary(parse!("unique_belt"))

      assert summary == %{
               name: "Headhunter",
               base_type: "Leather Belt",
               rarity: "unique",
               item_class: "Belts",
               item_level: 84,
               corrupted: true,
               links: nil,
               stack_size: nil,
               gem_level: nil,
               gem_quality: nil,
               map_tier: nil,
               variant: nil
             }

      assert Jason.encode!(summary)
    end

    test "kind-specific fields" do
      assert %{rarity: "gem", gem_level: 21, gem_quality: 23} = Item.summary(parse!("gem_vaal"))
      assert %{map_tier: 16} = Item.summary(parse!("map_blighted"))
      assert %{links: 6} = Item.summary(parse!("six_link_body"))
      assert %{variant: "8 passives"} = Item.summary(parse!("cluster_large"))
      assert %{rarity: "currency", stack_size: 7} = Item.summary(parse!("currency_divine"))
      assert %{rarity: "divination_card"} = Item.summary(parse!("divination_card"))
      # Unidentified unique: no name line, the summary falls back to the base.
      assert %{name: "Simple Robe"} = Item.summary(parse!("unidentified_unique"))
    end

    test "unknown rarity is other" do
      {:ok, item} = Parser.parse("Item Class: Quest Items\nRarity: Quest\nSome Key")
      assert Item.summary(item).rarity == "other"
    end
  end

  describe "PC-7: input handling" do
    test "CRLF, CR, trailing whitespace, BOM and blank lines give the same result" do
      lf = fixture("rare_ring")
      {:ok, expected} = Parser.parse(lf)

      variants = [
        String.replace(lf, "\n", "\r\n"),
        String.replace(lf, "\n", "\r"),
        lf |> String.split("\n") |> Enum.map_join("\n", &(&1 <> "  \t")),
        "﻿" <> lf,
        "\n\n" <> String.replace(lf, "--------\n", "--------\n\n") <> "\n\n"
      ]

      for text <- variants, do: assert(Parser.parse(text) == {:ok, expected})
    end

    test "old clients without the Item Class line" do
      assert {:ok, %Item{item_class: nil, rarity: :currency, name: "Chaos Orb"}} =
               Parser.parse("Rarity: Currency\nChaos Orb\n--------\nStack Size: 1/20")
    end

    test "text over 16 KiB is not an item" do
      text = fixture("rare_ring")
      pad = String.duplicate("x", Parser.max_bytes() - byte_size(text) + 1)
      assert Parser.parse(text <> "\n--------\n" <> pad) == {:error, :not_an_item}
      assert {:ok, _} = Parser.parse(text <> String.duplicate(" ", 100))
    end

    test "ordinary text and malformed headers are not items" do
      for text <- [
            "",
            "   \n\r\n",
            "hello world",
            "https://www.pathofexile.com/trade",
            "Rarity: Rare",
            "Rarity: Purple\nSomething",
            "Item Class: Rings\nRarity: Rare",
            "Item Class: Rings\n--------\nRarity: Rare\nGale Coil",
            "Item Class: \nRarity: Rare\nGale Coil",
            "--------\n--------",
            "Rarity:\nfoo",
            # No Rarity line is accepted only with Item Class + a name line.
            "Item Class: Viscera",
            "Item Class: Viscera\n--------\nPoacher's Leg",
            "Item Class:\nPoacher's Leg"
          ] do
        assert Parser.parse(text) == {:error, :not_an_item}, inspect(text)
      end
    end

    test "an item printed without a Rarity line (Covens Viscera) parses as rarity :none" do
      text = "Item Class: Viscera\nPoacher's Leg\n--------\nLower Limb\n--------\nItem Level: 83"

      assert {:ok, item} = Parser.parse(text)
      assert {item.rarity, item.name, item.base_type} == {:none, "Poacher's Leg", "Poacher's Leg"}
      assert item.subtype == "Lower Limb"
      assert Quicksilver.Items.Item.summary(item).rarity == "other"
    end

    test "non-binaries and invalid UTF-8 are not items" do
      for input <- [
            nil,
            42,
            ~c"Rarity: Rare",
            %{},
            <<0xFF, 0xFE, 0x00>>,
            "Rarity: Rare\n" <> <<0xC3>>
          ] do
        assert Parser.parse(input) == {:error, :not_an_item}
      end
    end

    test "a note without a price, and odd amounts" do
      base = "Item Class: Rings\nRarity: Normal\nIron Ring\n--------\n"

      assert {:ok, %{note: %{kind: nil, raw: "for my friend"}}} =
               Parser.parse(base <> "Note: for my friend")

      assert {:ok, %{note: %{kind: "~b/o", amount: 0.5, currency: "divine"}}} =
               Parser.parse(base <> "Note: ~b/o 1/2 divine")

      assert {:ok, %{note: %{amount: 3, currency: "chaos"}}} =
               Parser.parse(base <> "Note: ~price 3 chaos")

      for amount <- ["1/0", "abc", "1e999", "--1", "1/"] do
        assert {:ok, %{note: %{amount: nil}}} =
                 Parser.parse(base <> "Note: ~price #{amount} chaos")
      end
    end
  end
end
