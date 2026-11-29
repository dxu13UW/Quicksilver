defmodule Quicksilver.Pricing.Route do
  @moduledoc """
  Pure routing of a parsed item to a price source (ADR-004, REQUIREMENTS PC-3,
  PC-4): **item class first, then rarity**.

  `route/2` returns:

    * `{:ninja, kinds}`: price from poe.ninja. `kinds` are tried in order and
      the first match wins (the first is the expected one; the rest are
      fallbacks, so a guess wrong by name costs a cache read, never a trade
      request).
    * `:trade`: one trade search + one fetch (rares, magic items, and
      `mode: "trade"`). poe.ninja misses also end up there (`Quicksilver.Pricing`).
    * `{:unsupported, message}`: an item Quicksilver can't price (PC-2).

  ## Kinds → poe.ninja overview types

  `@ninja_types` below is **the one place** that names poe.ninja types. Names
  follow DATA_SOURCES.md (verified: Currency, Fragment, DivinationCard,
  Essence, Fossil, Oil, UniqueWeapon, UniqueArmour, UniqueAccessory,
  UniqueFlask, UniqueJewel, UniqueMap, SkillGem, Map, BaseType, ClusterJewel)
  and the integrations lane's `poe_ninja_types` (2026-11-23: Resonator,
  DeliriumOrb, Omen, Tattoo, Artifact, Runegraft, AllflameEmber, UniqueRelic, UniqueTincture, BlightedMap, BlightRavagedMap,
  Invitation). A type the integrations side doesn't track answers
  `:not_tracked`, which pricing treats as "no entry here".

  ## Routing (class first, then rarity)

  | item | kinds |
  |---|---|
  | rarity Quest / unknown | unsupported |
  | `Divination Cards` | divination_card |
  | gems (`Skill Gems`, `Support Gems`, rarity Gem) | gem |
  | `Map Fragments` (fragments copy as Normal rarity) | fragment, then the other exchange kinds (scarabs were removed in 3.30; a legacy one finds no entry and is unpriced) |
  | `Misc Map Items` (invitations) | invitation, then the exchange kinds |
  | maps (`Maps`, or a `Map Tier`) | unique_map (unique), blighted_map / blight_ravaged_map, else map; any other rarity |
  | stackable currency (rarity Currency, or a currency class) | by name (essence, fossil, oil, resonator, omen, tattoo, artifact, ...), then currency, then the other exchange kinds |
  | unique | the class's unique type first, then the other unique types |
  | cluster jewel, normal or magic | cluster_jewel |
  | other normal items with a base | base |
  | magic, rare (incl. rare cluster jewels) | trade |
  | `Viscera` (no Rarity line; not on poe.ninja) | trade, by type |
  | any other item without a Rarity line | unsupported |

  `mode: "trade"` sends every supported item to the trade API (PC-9).
  """

  alias Quicksilver.Items.Item

  @ninja_types %{
    # exchange overview
    currency: "Currency",
    fragment: "Fragment",
    divination_card: "DivinationCard",
    essence: "Essence",
    fossil: "Fossil",
    oil: "Oil",
    resonator: "Resonator",
    delirium_orb: "DeliriumOrb",
    omen: "Omen",
    tattoo: "Tattoo",
    artifact: "Artifact",
    runegraft: "Runegraft",
    allflame_ember: "AllflameEmber",
    # stash item overview
    unique_weapon: "UniqueWeapon",
    unique_armour: "UniqueArmour",
    unique_accessory: "UniqueAccessory",
    unique_flask: "UniqueFlask",
    unique_jewel: "UniqueJewel",
    unique_map: "UniqueMap",
    unique_relic: "UniqueRelic",
    unique_tincture: "UniqueTincture",
    invitation: "Invitation",
    gem: "SkillGem",
    map: "Map",
    blighted_map: "BlightedMap",
    blight_ravaged_map: "BlightRavagedMap",
    cluster_jewel: "ClusterJewel",
    base: "BaseType"
  }

  # Kinds whose lines are matched by name only (exchange overview rows).
  @exchange_kinds [
    :currency,
    :fragment,
    :essence,
    :fossil,
    :oil,
    :resonator,
    :delirium_orb,
    :omen,
    :tattoo,
    :artifact,
    :runegraft,
    :allflame_ember,
    :divination_card
  ]

  @unique_kinds [
    :unique_accessory,
    :unique_armour,
    :unique_weapon,
    :unique_flask,
    :unique_jewel,
    :unique_map,
    :unique_relic,
    :unique_tincture
  ]

  @weapon_classes ~w(Bows Claws Daggers Wands Sceptres Staves Warstaves) ++
                    [
                      "Rune Daggers",
                      "One Hand Axes",
                      "One Hand Maces",
                      "One Hand Swords",
                      "Thrusting One Hand Swords",
                      "Two Hand Axes",
                      "Two Hand Maces",
                      "Two Hand Swords",
                      "Fishing Rods"
                    ]
  @armour_classes ["Body Armours", "Boots", "Gloves", "Helmets", "Shields", "Quivers"]
  @accessory_classes ~w(Amulets Rings Belts Trinkets)
  @flask_classes ["Life Flasks", "Mana Flasks", "Hybrid Flasks", "Utility Flasks"]
  @jewel_classes ["Jewels", "Abyss Jewels"]
  @currency_classes [
    "Stackable Currency",
    "Delve Stackable Socketable Currency",
    "Omen",
    "Omens",
    "Tattoos"
  ]

  @type kind :: atom()

  @doc "The kind → poe.ninja type table."
  @spec ninja_types() :: %{kind() => String.t()}
  def ninja_types, do: @ninja_types

  @doc "The poe.ninja overview type for `kind`."
  @spec ninja_type(kind()) :: String.t()
  def ninja_type(kind), do: Map.fetch!(@ninja_types, kind)

  @doc "True for kinds priced from the exchange overview (matched by name)."
  @spec exchange_kind?(kind()) :: boolean()
  def exchange_kind?(kind), do: kind in @exchange_kinds

  @doc "True for the unique item kinds."
  @spec unique_kind?(kind()) :: boolean()
  def unique_kind?(kind), do: kind in @unique_kinds

  @doc "Routes `item` for `mode` (`\"auto\"` or `\"trade\"`). See the moduledoc."
  @spec route(Item.t(), String.t()) :: {:ninja, [kind()]} | :trade | {:unsupported, String.t()}
  def route(%Item{} = item, mode) do
    case kinds(item) do
      {:unsupported, _} = unsupported -> unsupported
      _ when mode == "trade" -> :trade
      other -> other
    end
  end

  defp kinds(%Item{rarity: r}) when r in [:quest, :unknown],
    do: {:unsupported, "Quicksilver can't price this kind of item yet."}

  # Covens "Viscera" (no Rarity line): poe.ninja has no overview for them; the
  # trade item list has a `viscera` group of plain types (verified
  # 2026-11-23), so one search by type.
  defp kinds(%Item{rarity: :none, item_class: "Viscera"}), do: :trade

  defp kinds(%Item{rarity: :none}),
    do: {:unsupported, "Quicksilver can't price this kind of item yet."}

  defp kinds(%Item{item_class: "Divination Cards"}), do: {:ninja, [:divination_card]}
  defp kinds(%Item{rarity: :divination_card}), do: {:ninja, [:divination_card]}

  defp kinds(%Item{item_class: c}) when c in ["Skill Gems", "Support Gems"], do: {:ninja, [:gem]}
  defp kinds(%Item{rarity: :gem}), do: {:ninja, [:gem]}

  defp kinds(%Item{item_class: "Map Fragments"}),
    do: {:ninja, [:fragment | @exchange_kinds -- [:fragment]]}

  defp kinds(%Item{item_class: "Misc Map Items"}),
    do: {:ninja, [:invitation | @exchange_kinds -- [:divination_card]]}

  defp kinds(%Item{item_class: "Maps"} = item), do: map_kinds(item)
  defp kinds(%Item{map: %{tier: t}} = item) when is_integer(t), do: map_kinds(item)

  defp kinds(%Item{item_class: c} = item) when c in @currency_classes,
    do: {:ninja, exchange_chain(currency_kind(item.name))}

  defp kinds(%Item{rarity: :currency} = item),
    do: {:ninja, exchange_chain(currency_kind(item.name))}

  defp kinds(%Item{rarity: :unique} = item) do
    first = unique_kind(item.item_class)
    {:ninja, if(first, do: [first | @unique_kinds -- [first]], else: @unique_kinds)}
  end

  defp kinds(%Item{cluster: %{}, rarity: r}) when r in [:normal, :magic],
    do: {:ninja, [:cluster_jewel]}

  defp kinds(%Item{rarity: :normal, base_type: base}) when is_binary(base), do: {:ninja, [:base]}

  defp kinds(%Item{rarity: r}) when r in [:magic, :rare, :normal], do: :trade

  defp map_kinds(%Item{rarity: :unique}), do: {:ninja, [:unique_map]}
  defp map_kinds(%Item{map: %{blighted: true}}), do: {:ninja, [:blighted_map]}
  defp map_kinds(%Item{map: %{blight_ravaged: true}}), do: {:ninja, [:blight_ravaged_map]}
  defp map_kinds(_), do: {:ninja, [:map]}

  # Expedition artifacts ("Exotic Coinage", "Astragali", "Burial Medallion", "Scrap Metal").
  defp artifact?(name),
    do: name in ["Exotic Coinage", "Astragali", "Burial Medallion", "Scrap Metal"]

  defp exchange_chain(first), do: [first | List.delete(@exchange_kinds, first)]

  defp currency_kind(name) do
    cond do
      ends?(name, " Fossil") -> :fossil
      ends?(name, " Oil") -> :oil
      ends?(name, " Resonator") -> :resonator
      starts?(name, "Allflame Ember") -> :allflame_ember
      ends?(name, " Runegraft") or starts?(name, "Runegraft of ") -> :runegraft
      artifact?(name) -> :artifact
      ends?(name, " Tattoo") or contains?(name, "Tattoo of ") -> :tattoo
      starts?(name, "Omen of ") -> :omen
      ends?(name, "Delirium Orb") -> :delirium_orb
      contains?(name, "Essence of ") or name == "Remnant of Corruption" -> :essence
      true -> :currency
    end
  end

  defp unique_kind(c) when c in @weapon_classes, do: :unique_weapon
  defp unique_kind(c) when c in @armour_classes, do: :unique_armour
  defp unique_kind(c) when c in @accessory_classes, do: :unique_accessory
  defp unique_kind(c) when c in @flask_classes, do: :unique_flask
  defp unique_kind(c) when c in @jewel_classes, do: :unique_jewel
  defp unique_kind("Maps"), do: :unique_map
  defp unique_kind("Relics"), do: :unique_relic
  defp unique_kind("Tinctures"), do: :unique_tincture
  defp unique_kind(_), do: nil

  defp ends?(s, suffix), do: is_binary(s) and String.ends_with?(s, suffix)
  defp starts?(s, prefix), do: is_binary(s) and String.starts_with?(s, prefix)
  defp contains?(s, part), do: is_binary(s) and String.contains?(s, part)
end
