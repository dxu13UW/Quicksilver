defmodule Quicksilver.Pricing.RouteTest do
  # ADR-004 routing table; PC-3 (poe.ninja kinds), PC-4 (rares/magic → trade),
  # PC-9 (mode "trade"), PC-2 (unsupported kinds).
  use ExUnit.Case, async: true

  alias Quicksilver.Items.{Item, Parser}
  alias Quicksilver.Pricing.Route

  @fixtures Path.expand("../../fixtures/items", __DIR__)
  @samples Path.expand("../../../../shared/samples", __DIR__)

  defp fixture(name), do: parse!(Path.join(@fixtures, name))
  defp sample(name), do: parse!(Path.join(@samples, name))

  defp parse!(path) do
    {:ok, item} = path |> File.read!() |> Parser.parse()
    item
  end

  defp first({:ninja, [kind | _]}), do: kind
  defp first(other), do: other

  describe "PC-3: poe.ninja kinds, item class first" do
    test "currency, cards, gems" do
      assert first(Route.route(sample("sacred_orb.txt"), "auto")) == :currency
      assert first(Route.route(fixture("synthetic_currency_divine.txt"), "auto")) == :currency
      assert Route.route(sample("div_card.txt"), "auto") == {:ninja, [:divination_card]}
      assert Route.route(sample("transfigured_gem.txt"), "auto") == {:ninja, [:gem]}
      assert Route.route(fixture("synthetic_gem_vaal.txt"), "auto") == {:ninja, [:gem]}
    end

    test "fragments copy as Normal rarity but route by class; no scarab kind (removed in 3.30)" do
      assert first(Route.route(sample("fragment_tier_1.txt"), "auto")) == :fragment

      scarab = %Item{
        item_class: "Map Fragments",
        rarity: :normal,
        name: "Ambush Scarab of Containment"
      }

      assert {:ninja, [:fragment | rest]} = Route.route(scarab, "auto")
      refute :scarab in rest
    end

    test "stackable currency by name, with exchange fallbacks" do
      for {name, kind} <- [
            {"Deafening Essence of Wrath", :essence},
            {"Pristine Fossil", :fossil},
            {"Golden Oil", :oil},
            {"Powerful Chaotic Resonator", :resonator},
            {"Omen of Amelioration", :omen},
            {"Fine Delirium Orb", :delirium_orb},
            {"Exotic Coinage", :artifact},
            {"Chaos Orb", :currency}
          ] do
        item = %Item{item_class: "Stackable Currency", rarity: :currency, name: name}
        assert {:ninja, [^kind | rest]} = Route.route(item, "auto")
        assert :currency in [kind | rest]
      end
    end

    test "uniques by class, other unique types as fallbacks" do
      assert {:ninja, [:unique_accessory | rest]} =
               Route.route(sample("foulborn_headhunter_ultra_rare.txt"), "auto")

      assert :unique_armour in rest

      assert first(Route.route(fixture("synthetic_unidentified_unique.txt"), "auto")) ==
               :unique_armour
    end

    test "maps of any non-unique rarity, blighted separately; clusters; bases" do
      assert Route.route(fixture("synthetic_map_blighted.txt"), "auto") ==
               {:ninja, [:blighted_map]}

      assert Route.route(sample("large_cluster.txt"), "auto") == {:ninja, [:cluster_jewel]}
      assert Route.route(fixture("synthetic_normal_superior.txt"), "auto") == {:ninja, [:base]}
    end

    test "every kind has a poe.ninja type" do
      for {kind, type} <- Route.ninja_types() do
        assert is_atom(kind) and is_binary(type)
        assert Route.ninja_type(kind) == type
      end
    end
  end

  describe "PC-4: trade kinds" do
    test "rares (incl. rare cluster jewels) and magic items" do
      assert Route.route(sample("rare_belt.txt"), "auto") == :trade
      assert Route.route(fixture("synthetic_rare_ring.txt"), "auto") == :trade
      assert Route.route(fixture("synthetic_cluster_large.txt"), "auto") == :trade
      assert Route.route(fixture("synthetic_magic_flask.txt"), "auto") == :trade
    end

    test "PC-9: mode trade sends poe.ninja kinds to the trade API" do
      assert Route.route(sample("sacred_orb.txt"), "trade") == :trade
      assert Route.route(sample("foulborn_headhunter_ultra_rare.txt"), "trade") == :trade
    end
  end

  test "Viscera (no Rarity line, not on poe.ninja) -> trade by type; other rarity-less items unsupported" do
    assert Route.route(sample("viscera_poachers_leg.txt"), "auto") == :trade
    assert Route.route(sample("viscera_poachers_leg.txt"), "trade") == :trade

    other = %Item{rarity: :none, item_class: "Something New", name: "Thing"}
    assert {:unsupported, _} = Route.route(other, "auto")
  end

  test "PC-2: quest and unknown items are unsupported in any mode" do
    quest = %Item{rarity: :quest, name: "Book of Skill"}
    assert {:unsupported, msg} = Route.route(quest, "auto")
    assert is_binary(msg)
    assert {:unsupported, _} = Route.route(quest, "trade")
  end
end
