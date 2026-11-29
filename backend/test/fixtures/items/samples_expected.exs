# Expected parse results for the REAL item texts in shared/samples/*.txt
# (copied from the game with Ctrl+C). Used by
# test/quicksilver/items/samples_test.exs (PC-2).
#
# Every sample must parse to {:ok, item} even without an entry here. To check
# more, add an entry keyed by file name. The value is a map of
# Quicksilver.Items.Item fields; only the fields listed are compared:
#   * maps are compared as subsets (list only the keys you care about),
#   * everything else (strings, numbers, atoms, lists) must be equal,
#   * the special key :mods_include lists {kind, text} pairs that must be
#     among the item's mods.
# Use the value :not_an_item for a sample that must be rejected.
#
# Example:
#   "rare_helmet_01.txt" => %{
#     rarity: :rare,
#     base_type: "Hubris Circlet",
#     item_level: 86,
#     sockets: %{links: 4},
#     corrupted: false,
#     influences: [:shaper],
#     mods_include: [{:implicit, "+30 to maximum Life"}]
#   },
%{
  "div_card.txt" => %{
    item_class: "Divination Cards",
    rarity: :divination_card,
    name: "The One With All",
    base_type: "The One With All",
    stack_size: 6,
    max_stack_size: 6,
    # "Corrupted" here is part of the card's reward text, not a flag.
    corrupted: false,
    mods: []
  },
  "foulborn_headhunter_ultra_rare.txt" => %{
    item_class: "Belts",
    rarity: :unique,
    name: "Foulborn Headhunter",
    base_type: "Leather Belt",
    foulborn: true,
    item_level: 83,
    requirements: %{level: 40},
    corrupted: false,
    note: %{kind: "~b/o", amount: 170, currency: "divine"},
    # Advanced (Ctrl+Alt+C) text: the implicit has no "(implicit)" tag.
    mods_include: [
      {:implicit, "+29 to maximum Life"},
      {:explicit, "24% increased Damage with Hits against Rare monsters"},
      {:explicit, "+59 to maximum Life"},
      {:explicit, "+49 to Strength"},
      {:explicit, "+44 to Dexterity"},
      {:explicit,
       "Eat a Soul when you Hit a Rare or Unique Enemy, no more than once every 0.25 seconds"}
    ]
  },
  "fragment_tier_1.txt" => %{
    item_class: "Map Fragments",
    rarity: :normal,
    name: "Traumatic Fragment",
    base_type: "Traumatic Fragment",
    mods: []
  },
  "fragment_tier_2.txt" => %{
    item_class: "Map Fragments",
    rarity: :normal,
    name: "Reverent Fragment",
    base_type: "Reverent Fragment",
    mods: []
  },
  "large_cluster.txt" => %{
    item_class: "Jewels",
    rarity: :normal,
    base_type: "Large Cluster Jewel",
    item_level: 81,
    cluster: %{
      size: :large,
      passives: 12,
      jewel_sockets: 2,
      small_passive_grants: ["10% increased Elemental Damage"]
    },
    note: %{kind: "~b/o", amount: 1, currency: "chaos"},
    # The three parenthesised reminder enchants are not mods.
    mods: [
      %Quicksilver.Items.Item.Mod{
        kind: :enchant,
        text: "Adds 12 Passive Skills",
        line: "Adds 12 Passive Skills (enchant)"
      },
      %Quicksilver.Items.Item.Mod{
        kind: :enchant,
        text: "2 Added Passive Skills are Jewel Sockets",
        line: "2 Added Passive Skills are Jewel Sockets (enchant)"
      },
      %Quicksilver.Items.Item.Mod{
        kind: :enchant,
        text: "Added Small Passive Skills grant: 10% increased Elemental Damage",
        line: "Added Small Passive Skills grant: 10% increased Elemental Damage (enchant)"
      }
    ]
  },
  # Not an item: the owner's strong-base list (source of
  # priv/pricing/strong_bases.json). PC-7: rejected, never parsed as gear.
  "price_overwrite.txt" => :not_an_item,
  "rare_belt.txt" => %{
    item_class: "Belts",
    rarity: :rare,
    name: "Blood Cord",
    base_type: "Heavy Belt",
    item_level: 84,
    requirements: %{level: 67},
    other_sections: [],
    # Advanced text: implicit untagged, master-crafted mods untagged under a
    # "Master Crafted" header.
    mods_include: [
      {:implicit, "+35 to Strength"},
      {:explicit, "+48 to Armour"},
      {:explicit, "+136 to maximum Life"},
      {:crafted, "Regenerate 25 Life per second"},
      {:crafted, "+43 to maximum Mana"},
      {:explicit, "+46% to Cold Resistance"},
      {:explicit, "27% increased Stun Duration on Enemies"},
      {:explicit, "+47% to Lightning Resistance"}
    ]
  },
  "rare_gloves_fractured_eater.txt" => %{
    item_class: "Gloves",
    rarity: :rare,
    name: "Onslaught Touch",
    base_type: "Leviathan Gauntlets",
    item_level: 86,
    quality: 20,
    fractured: true,
    # Advanced text: "Eater of Worlds Item" ends the explicit section with no
    # separator; it is an influence, not a mod.
    influences: [:eater_of_worlds],
    defences: %{armour: 1110, evasion: nil, energy_shield: nil},
    weapon: nil,
    mods_include: [
      {:implicit, "Attacks have 20% chance to Maim on Hit"},
      {:explicit, "+123 to maximum Life"},
      {:fractured, "+33% to Chaos Resistance"},
      {:explicit, "+58 to Dexterity"},
      {:crafted, "+34% to Cold Resistance"}
    ]
  },
  "sacred_orb.txt" => %{
    item_class: "Stackable Currency",
    rarity: :currency,
    name: "Sacred Orb",
    base_type: "Sacred Orb",
    stack_size: 2,
    max_stack_size: 10
  },
  # Covens "Viscera": the game prints no Rarity line at all.
  "viscera_poachers_leg.txt" => %{
    item_class: "Viscera",
    rarity: :none,
    name: "Poacher's Leg",
    base_type: "Poacher's Leg",
    subtype: "Lower Limb",
    item_level: 83,
    requirements: %{level: 54},
    # Advanced text, negative roll and range "(-50--40)".
    mods_include: [{:implicit, "-48 Physical Damage taken from Hits by Animals"}],
    other_sections: [["Take this to the Wickerman in a town or hideout to attach it."]]
  },
  "transfigured_gem.txt" => %{
    item_class: "Skill Gems",
    rarity: :gem,
    name: "Lightning Tendrils of Eccentricity",
    base_type: "Lightning Tendrils of Eccentricity",
    transfigured: true,
    corrupted: true,
    quality: 19,
    requirements: %{level: 70, int: 155},
    gem: %{
      level: 20,
      max_level: true,
      quality: 19,
      alt_quality: nil,
      support: false,
      vaal: false,
      tags: ["Critical", "Spell", "AoE", "Lightning", "Channelling"]
    },
    mods: []
  }
}
