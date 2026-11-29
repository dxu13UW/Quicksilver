defmodule Quicksilver.Pricing.StrongBasesTest do
  # PROTOCOL "Price check" `strong_base` (2026-11-26): priv/pricing/strong_bases.json
  # is data the owner edits; a missing or invalid file gives an empty list with
  # a warning and never crashes. Lookup by base type + item level + rarity.
  use ExUnit.Case, async: true

  import ExUnit.CaptureLog

  alias Quicksilver.Items.Parser
  alias Quicksilver.Pricing.StrongBases

  @shipped Path.expand("../../../priv/pricing/strong_bases.json", __DIR__)
  @samples Path.expand("../../../../shared/samples", __DIR__)

  defp write!(dir, name, text) do
    path = Path.join(dir, name)
    File.write!(path, text)
    path
  end

  defp item!(text) do
    {:ok, item} = Parser.parse(text)
    item
  end

  defp bases, do: StrongBases.load(@shipped)

  defp gear(rarity, name_lines, ilvl, extra \\ "") do
    """
    Item Class: Gloves
    Rarity: #{rarity}
    #{name_lines}
    --------
    Armour: 300
    --------
    Item Level: #{ilvl}
    --------
    +40 to maximum Life
    #{extra}
    """
  end

  # --- File ------------------------------------------------------------------------

  test "the shipped file loads without warnings; sections 1-3 of the owner's list" do
    log = capture_log(fn -> assert length(bases()) == 110 end)
    refute log =~ "pricing:"
    list = bases()

    assert %{base_type: "Leviathan Gauntlets", min_item_level: 85, note: "Highest pure Armour"} =
             Enum.find(list, &(&1.base_type == "Leviathan Gauntlets"))

    # "Any ilvl" → 0; slash entries split; boots use the first ilvl stated.
    assert Enum.find(list, &(&1.base_type == "Simplex Amulet")).min_item_level == 0

    for b <- ~w(Turquoise Agate Citrine Onyx),
        do: assert(Enum.any?(list, &(&1.base_type == "#{b} Amulet")))

    assert Enum.find(list, &(&1.base_type == "Leviathan Greaves")).min_item_level == 86

    assert Enum.find(list, &(&1.base_type == "Two-Stone Ring")).requires ==
             :influenced_or_fractured
  end

  test "the app path points at the shipped file and get/0 returns its entries" do
    assert File.exists?(StrongBases.path())
    assert Enum.any?(StrongBases.get(), &(&1.base_type == "Twilight Regalia"))
  end

  test "parse: bad entries, repeats and unknown requires are dropped with a warning" do
    json = ~s({"version": 1, "_c": "x", "bases": [
      {"base_type": "Vaal Axe", "min_item_level": 83},
      {"base_type": "Vaal Axe", "min_item_level": 1},
      {"base_type": "", "min_item_level": 83},
      {"base_type": "Siege Axe", "min_item_level": "83"},
      {"base_type": "Reaver Axe", "min_item_level": 83, "note": 5},
      {"base_type": "Opal Ring", "min_item_level": 84, "requires": "corrupted"},
      7
    ]})

    assert {:ok, [entry], warnings} = StrongBases.parse(json)
    assert entry == %{base_type: "Vaal Axe", min_item_level: 83, note: nil, requires: nil}
    assert length(warnings) == 6
    assert Enum.any?(warnings, &(&1 =~ "repeated"))
    assert Enum.any?(warnings, &(&1 =~ "unknown requires"))
  end

  @tag :tmp_dir
  test "load: missing file, invalid JSON, wrong shape or version → [] and a warning", ctx do
    cases = [
      Path.join(ctx.tmp_dir, "missing.json"),
      write!(ctx.tmp_dir, "broken.json", "{\"bases\": [}"),
      write!(ctx.tmp_dir, "shape.json", ~s({"version": 1, "bases": {}})),
      write!(ctx.tmp_dir, "version.json", ~s({"version": 2, "bases": []})),
      write!(ctx.tmp_dir, "list.json", "[1, 2]")
    ]

    for path <- cases do
      log = capture_log(fn -> assert StrongBases.load(path) == [] end)
      assert log =~ "no strong bases will be flagged", path
    end
  end

  @tag :tmp_dir
  test "a missing file means no strong_base, not a crash", ctx do
    missing = Path.join(ctx.tmp_dir, "x.json")
    log = capture_log(fn -> assert StrongBases.load(missing) == [] end)
    assert log =~ "pricing:"
    item = item!(gear("Rare", "Doom Grip\nLeviathan Gauntlets", 86))
    assert StrongBases.lookup(item, []) == nil
  end

  # --- Lookup ----------------------------------------------------------------------

  test "match: the owner's fractured Eater rare Leviathan Gauntlets, ilvl 86" do
    item = item!(File.read!(Path.join(@samples, "rare_gloves_fractured_eater.txt")))

    assert StrongBases.lookup(item, bases()) == %{
             base_type: "Leviathan Gauntlets",
             min_item_level: 85,
             note: "Highest pure Armour"
           }
  end

  test "normal and rare at exactly the minimum match; one below doesn't" do
    assert %{base_type: "Velour Gloves"} =
             StrongBases.lookup(item!(gear("Normal", "Velour Gloves", 85)), bases())

    assert %{} = StrongBases.lookup(item!(gear("Rare", "Grim Hold\nVelour Gloves", 85)), bases())
    assert StrongBases.lookup(item!(gear("Rare", "Grim Hold\nVelour Gloves", 84)), bases()) == nil
  end

  test "base not on the list → nil" do
    assert StrongBases.lookup(item!(gear("Rare", "Grim Hold\nIron Gauntlets", 86)), bases()) ==
             nil
  end

  test "uniques are excluded even on a listed base at a high ilvl" do
    item = item!(gear("Unique", "Some Unique\nLeviathan Gauntlets", 86))
    assert item.rarity == :unique
    assert StrongBases.lookup(item, bases()) == nil
  end

  test "magic items: the base is found inside the affixed name" do
    item = item!(gear("Magic", "Hale Leviathan Gauntlets of the Lynx", 86))
    assert item.base_type == nil

    assert %{base_type: "Leviathan Gauntlets", min_item_level: 85} =
             StrongBases.lookup(item, bases())

    # The longest listed name wins: a short entry must not shadow a longer one.
    list = [
      %{base_type: "Silk Gloves", min_item_level: 0, note: nil, requires: nil},
      %{base_type: "Fingerless Silk Gloves", min_item_level: 85, note: "x", requires: nil}
    ]

    item = item!(gear("Magic", "Hale Fingerless Silk Gloves of the Lynx", 85))
    assert %{base_type: "Fingerless Silk Gloves"} = StrongBases.lookup(item, list)

    low = item!(gear("Magic", "Hale Leviathan Gauntlets", 80))
    assert StrongBases.lookup(low, bases()) == nil
  end

  test "Any ilvl (0) matches without an item level check" do
    ring = """
    Item Class: Rings
    Rarity: Rare
    Storm Loop
    Helical Ring
    --------
    Item Level: 40
    --------
    +20 to Strength
    """

    assert %{base_type: "Helical Ring", min_item_level: 0, note: _} =
             StrongBases.lookup(item!(ring), bases())
  end

  test "requires influenced_or_fractured: plain no; influenced or fractured yes" do
    ring = fn extra ->
      """
      Item Class: Rings
      Rarity: Rare
      Storm Loop
      Two-Stone Ring
      --------
      Item Level: 86
      --------
      +12% to Fire and Cold Resistances (implicit)
      --------
      +20 to Strength
      #{extra}
      """
    end

    assert StrongBases.lookup(item!(ring.("")), bases()) == nil

    assert %{base_type: "Two-Stone Ring"} =
             StrongBases.lookup(item!(ring.("--------\nHunter Item")), bases())

    assert %{base_type: "Two-Stone Ring"} =
             StrongBases.lookup(item!(ring.("--------\nFractured Item")), bases())

    # The PROTOCOL shape only: `requires` stays internal.
    assert StrongBases.lookup(item!(ring.("--------\nHunter Item")), bases())
           |> Map.keys()
           |> Enum.sort() == [:base_type, :min_item_level, :note]
  end

  test "non-gear rarities → nil" do
    assert StrongBases.lookup(
             item!(
               "Item Class: Stackable Currency\nRarity: Currency\nDivine Orb\n--------\nStack Size: 1/10\n"
             ),
             bases()
           ) == nil
  end
end
