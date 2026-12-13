defmodule Quicksilver.Builds.BuildTest do
  use ExUnit.Case, async: true

  alias Quicksilver.Builds.{Build, Xml}
  alias Quicksilver.Items.Parser
  alias Quicksilver.Test.BuildFixtures

  setup do
    {:ok, root} = Xml.parse(BuildFixtures.xml())
    %{root: root}
  end

  test "build attributes and main skill", %{root: root} do
    assert {:ok, b} = Build.from_xml(root, {:ok, BuildFixtures.tree()})
    assert b.class == "Witch"
    assert b.ascendancy == "Elementalist"
    assert b.level == 90
    assert b.tree_version == "3_25"
    assert b.tree_data == "ok"
    # mainSocketGroup 2, mainActiveSkill 2 of the enabled non-support gems
    # (Spell Echo is a support, Frostbolt is disabled) → Arc.
    assert b.main_skill == "Arc"
  end

  test "stages: points without class start / ascendancy, sorted, added", %{root: root} do
    {:ok, b} = Build.from_xml(root, {:ok, BuildFixtures.tree()})

    assert [first, second] = b.stages
    # 1 = class start (not counted); 999 isn't in the tree data: counted, unnamed.
    assert first == %{
             title: "Levelling & early maps",
             points: 4,
             keystones: ["Elemental Overload"],
             notables: ["Arcane Focus"],
             ascendancy: [],
             added: %{points: 4, keystones: ["Elemental Overload"], notables: ["Arcane Focus"]}
           }

    # 60 (ascendancy start), 61, 62 (ascendancy) not counted; empty title → "Tree 1".
    assert second == %{
             title: "Tree 1",
             points: 5,
             keystones: ["Elemental Overload"],
             notables: ["Arcane Focus", "Heart of Thunder"],
             ascendancy: ["Shaper of Flames"],
             added: %{points: 2, keystones: [], notables: ["Heart of Thunder"]}
           }
  end

  test "tree data missing: names empty, points only", %{root: root} do
    {:ok, b} = Build.from_xml(root, {:error, :offline})
    assert b.tree_data == "missing"
    assert Enum.map(b.stages, & &1.points) == [5, 9]

    for s <- b.stages do
      assert s.keystones == [] and s.notables == [] and s.ascendancy == []
      assert s.added.keystones == [] and s.added.notables == []
    end
  end

  test "item sets: slots in display order, tree jewels, game text that parses", %{root: root} do
    {:ok, b} = Build.from_xml(root, {:ok, BuildFixtures.tree()})
    assert [endgame, second] = b.item_sets
    assert endgame.title == "Endgame"
    assert second.title == "Item set 2"

    # Helmet / abyssal socket with item 0 and the Amulet with a missing item
    # are left out; tree jewel 50 (item 5) is added, 51 (item 0) isn't.
    assert Enum.map(endgame.items, & &1.slot) ==
             ["Weapon 1", "Gloves", "Ring 1", "Flask 1", "Jewel 52", "Jewel 50"]

    assert Enum.map(second.items, & &1.slot) == ["Gloves", "Jewel 50"]

    gloves = Enum.find(endgame.items, &(&1.slot == "Gloves"))

    assert %{name: "Doom Grip", base_type: "Sorcerer Gloves", rarity: "rare", item_level: 84} =
             gloves

    assert gloves.text =~ "\r\n"

    ring = Enum.find(endgame.items, &(&1.slot == "Ring 1"))
    assert %{name: "Ventor's Gamble", rarity: "unique", item_level: nil} = ring
    assert ring.text =~ "0% increased Rarity of Items found"
    refute ring.text =~ "Quantity"

    flask = Enum.find(endgame.items, &(&1.slot == "Flask 1"))
    assert %{rarity: "magic", base_type: nil} = flask

    for set <- b.item_sets, item <- set.items do
      assert {:ok, _} = Parser.parse(item.text), "#{item.slot} doesn't parse"
    end
  end

  test "notes: colour codes removed, entities decoded, trimmed", %{root: root} do
    {:ok, b} = Build.from_xml(root, {:ok, %{}})
    assert b.notes == "Leveling: use Fireball & Arc.\nSwap to <Elemental> gear at 70."
  end

  test "notes are capped at 20,000 characters" do
    long = String.duplicate("^1ab", 15_000)
    assert String.length(Build.clean_notes(long)) == 20_000
  end

  test "not a PoB document" do
    assert {:error, :bad_build} = Build.from_xml({"html", %{}, []}, {:ok, %{}})
    assert {:error, :bad_build} = Build.from_xml({"PathOfBuilding", %{}, []}, {:ok, %{}})
  end

  test "minimal document: no skills, tree or items" do
    {:ok, root} =
      Xml.parse(
        ~s(<PathOfBuilding><Build level="x" className="" ascendClassName="None"/></PathOfBuilding>)
      )

    assert {:ok,
            %{
              class: nil,
              ascendancy: nil,
              level: nil,
              main_skill: nil,
              stages: [],
              item_sets: [],
              notes: "",
              tree_version: nil
            }} = Build.from_xml(root, {:ok, %{}})
  end
end
