defmodule Quicksilver.Builds.PobItemTest do
  # PoB item text → the game's Ctrl+C text, checked by running the result
  # through the real item parser. All items are synthetic.
  use ExUnit.Case, async: true

  alias Quicksilver.Builds.PobItem
  alias Quicksilver.Items.Parser

  defp convert!(raw, opts \\ []) do
    assert {:ok, text} = PobItem.to_game_text(raw, opts)
    assert {:ok, item} = Parser.parse(text)
    {text, item}
  end

  defp mods(item, kind), do: for(%{kind: ^kind, text: t} <- item.mods, do: t)

  test "rare gloves: implicit, ranges, fractured, crafted, influence, corrupted" do
    raw = """
    \t\t\tRarity: RARE
    Doom Grip
    Sorcerer Gloves
    Unique ID: 0123
    Shaper Item
    Item Level: 84
    Quality: 20
    Sockets: B-B-G
    LevelReq: 72
    Implicits: 1
    {tags:attack}Attacks have 20% chance to Maim on Hit
    {range:1}+(80-89) to maximum Life
    {fractured}{range:0.5}+(36-41)% to Cold Resistance
    {crafted}+20% to Fire Resistance
    {range:0}(60-79)% increased Energy Shield
    Corrupted
    """

    {text, item} = convert!(raw, slot: "Gloves")

    assert String.starts_with?(text, "Item Class: Gloves\r\nRarity: Rare\r\nDoom Grip\r\n")
    assert text =~ "\r\n--------\r\n"
    refute text =~ "{"
    assert item.item_class == "Gloves"
    assert item.rarity == :rare
    assert item.name == "Doom Grip"
    assert item.base_type == "Sorcerer Gloves"
    assert item.item_level == 84
    assert item.quality == 20
    assert item.sockets.raw == "B-B-G"
    assert item.requirements.level == 72
    assert item.corrupted
    assert item.fractured
    assert item.influences == [:shaper]
    assert mods(item, :implicit) == ["Attacks have 20% chance to Maim on Hit"]
    assert mods(item, :explicit) == ["+89 to maximum Life", "60% increased Energy Shield"]
    assert mods(item, :fractured) == ["+39% to Cold Resistance"]
    assert mods(item, :crafted) == ["+20% to Fire Resistance"]
  end

  test "unique with variants: only the selected variant's lines, ranges rolled" do
    raw = """
    Rarity: UNIQUE
    Ventor's Gamble
    Gold Ring
    Variant: Pre 3.0.0
    Variant: Current
    Selected Variant: 1
    LevelReq: 65
    Implicits: 1
    {tags:drop}{range:0.5}(6-15)% increased Rarity of Items found
    {range:1}+(0-60) to maximum Life
    {variant:1}{range:0.5}(-10-10)% increased Quantity of Items found
    {variant:2}{range:0.5}(-10-10)% increased Rarity of Items found
    {range:0.2}+(-25-50)% to Fire Resistance
    """

    {text, item} = convert!(raw, slot: "Ring 1")
    refute text =~ "Variant"
    assert item.item_class == "Rings"
    assert item.rarity == :unique
    assert item.name == "Ventor's Gamble"
    assert item.base_type == "Gold Ring"
    assert mods(item, :implicit) == ["11% increased Rarity of Items found"]

    assert mods(item, :explicit) == [
             "+60 to maximum Life",
             "0% increased Quantity of Items found",
             "-10% to Fire Resistance"
           ]

    # No "Selected Variant:" line: the <Item variant> attribute, else the last variant.
    no_sel = String.replace(raw, "Selected Variant: 1\n", "")
    {_, item} = convert!(no_sel, variant: "1")
    assert "0% increased Quantity of Items found" in mods(item, :explicit)
    {_, item} = convert!(no_sel)
    assert "0% increased Rarity of Items found" in mods(item, :explicit)
    refute "0% increased Quantity of Items found" in mods(item, :explicit)
  end

  test "relics show as Unique; decimal ranges keep their precision" do
    raw = """
    Rarity: RELIC
    Some Relic
    Leather Belt
    Implicits: 0
    {range:0.5}Regenerate (1.0-2.0)% of Life per second
    """

    {text, item} = convert!(raw, slot: "Belt")
    assert text =~ "Rarity: Unique"
    assert item.item_class == "Belts"
    assert mods(item, :explicit) == ["Regenerate 1.5% of Life per second"]
  end

  test "rare jewel" do
    raw = """
    Rarity: RARE
    Behemoth Spark
    Cobalt Jewel
    Item Level: 83
    Implicits: 0
    +7% to all Elemental Resistances
    {range:0.5}(5-7)% increased maximum Life
    """

    {_text, item} = convert!(raw, slot: "Jewel 61834")
    assert item.item_class == "Jewels"
    assert item.base_type == "Cobalt Jewel"

    assert mods(item, :explicit) == [
             "+7% to all Elemental Resistances",
             "6% increased maximum Life"
           ]
  end

  test "abyss jewel and timeless jewel classes" do
    assert PobItem.item_class("Belt Abyssal Socket 1", "Murderous Eye Jewel") == "Abyss Jewels"
    assert PobItem.item_class("Jewel 1", "Timeless Jewel") == "Jewels"
  end

  test "magic flask: one name line, quality, flask class" do
    raw = """
    Rarity: MAGIC
    Seething Divine Life Flask of Staunching
    Quality: 20
    LevelReq: 60
    Implicits: 0
    {range:0.5}66% of Recovery applied Instantly
    {range:0.5}Grants Immunity to Bleeding for (4-6) seconds if used while Bleeding
    """

    {_text, item} = convert!(raw, slot: "Flask 1")
    assert item.item_class == "Life Flasks"
    assert item.rarity == :magic
    assert item.name == "Seething Divine Life Flask of Staunching"
    assert item.quality == 20

    assert mods(item, :explicit) == [
             "66% of Recovery applied Instantly",
             "Grants Immunity to Bleeding for 5 seconds if used while Bleeding"
           ]
  end

  test "weapon without gems: class from the base name; quality 0 left out" do
    raw = """
    Rarity: RARE
    Storm Spell
    Omen Wand
    Item Level: 81
    Quality: 0
    Sockets: R-R-G
    Implicits: 1
    {range:0.5}(15-18)% increased Spell Damage
    +1 to Level of all Spell Skill Gems
    {crafted}+25% to Global Critical Strike Multiplier
    """

    {text, item} = convert!(raw, slot: "Weapon 1")
    refute text =~ "Quality"
    assert item.item_class == "Wands"
    assert item.base_type == "Omen Wand"
    assert item.sockets.links == 3
    assert mods(item, :implicit) == ["17% increased Spell Damage"]
    assert mods(item, :crafted) == ["+25% to Global Critical Strike Multiplier"]

    # Unclear weapon bases get no Item Class line; the parser accepts that.
    {text, item} = convert!(String.replace(raw, "Omen Wand", "Ambusher"), slot: "Weapon 1")
    refute text =~ "Item Class"
    assert item.item_class == nil
    assert item.base_type == "Ambusher"
  end

  test "cluster jewel: enchants become the parser's cluster info" do
    raw = """
    Rarity: NORMAL
    Large Cluster Jewel
    Item Level: 81
    Cluster Jewel Skill: affliction_elemental_damage
    Cluster Jewel Node Count: 12
    Implicits: 3
    {enchant}Adds 12 Passive Skills
    {enchant}2 Added Passive Skills are Jewel Sockets
    {enchant}Added Small Passive Skills grant: 10% increased Elemental Damage
    """

    {_text, item} = convert!(raw, slot: "Jewel 2")
    assert item.rarity == :normal
    assert item.base_type == "Large Cluster Jewel"
    assert item.cluster.size == :large
    assert item.cluster.passives == 12
    assert item.cluster.jewel_sockets == 2
  end

  test "text without a Rarity line or name is refused" do
    assert :error = PobItem.to_game_text("")
    assert :error = PobItem.to_game_text("Doom Grip\nSorcerer Gloves")
    assert :error = PobItem.to_game_text("Rarity: RARE")
    assert :error = PobItem.to_game_text("Rarity: WHATEVER\nX")
  end
end
