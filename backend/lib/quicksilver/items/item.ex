defmodule Quicksilver.Items.Item do
  @moduledoc """
  A Path of Exile 1 item, as parsed from its Ctrl+C clipboard text by
  `Quicksilver.Items.Parser` (REQUIREMENTS PC-2).

  Every field is filled only from what the text says; nothing is looked up.
  Fields that don't apply are `nil` (or `false` / `[]`).

  ## Identity

    * `:item_class`: the `Item Class:` line verbatim (`"Rings"`, `"Stackable Currency"`,
      `"Skill Gems"`, ...), or `nil` for old clients that didn't print it.
    * `:rarity`: `:normal | :magic | :rare | :unique | :currency | :gem |
      :divination_card | :quest | :unknown` from the `Rarity:` line, or
      `:none` for items printed without one (Covens "Viscera"; summary
      rarity `"other"`).
    * `:subtype`: for `:none` items, the plain line under the name
      (Viscera: `"Lower Limb"`), else `nil`.
    * `:name`: the item's own name. Rare/unique: the first name line (`"Gale Coil"`).
      Normal: the whole line (`"Superior Iron Ring"`). Magic: the whole line,
      affixes included. Currency, cards, gems: the name (`"Divine Orb"`).
      `nil` for unidentified rares and uniques, which only show their base.
    * `:base_type`: the base (`"Two-Stone Ring"`), with `Superior ` / `Synthesised `
      and (for maps) `Blighted ` / `Blight-ravaged ` stripped. For currency and
      cards it equals `:name`; for gems it's the gem without an alt-quality prefix.
      **`nil` for identified magic items**: their single line mixes affixes and
      base, and splitting it needs a base-type list (B4 can match against one).

  ## Properties

    * `:item_level`, `:quality` (integer percent), `:quality_type` (the alt
      quality in `Quality (Attack Modifiers): +20%`, else `nil`),
      `:stack_size` / `:max_stack_size` (`Stack Size: 3/10`).
    * `:sockets`: `nil` or `%{raw: "R-G-B B", groups: [["R","G","B"],["B"]],
      count: 4, links: 3}`; `links` is the largest linked group.
    * `:requirements`: `%{level:, str:, dex:, int:}` (integers or `nil`).
    * `:properties`: every `Key: value` line of the property and item-level
      sections, in order, as `{key, value}` strings (`{"Armour", "500 (augmented)"}`).
    * `:defences`: `nil`, or `%{armour:, evasion:, energy_shield:}` (integers or
      `nil`) from the displayed `Armour`, `Evasion Rating` and `Energy Shield`
      properties, i.e. after quality and local mods (the "(augmented)" values
      the trade site filters on). Set when the item shows at least one.
    * `:weapon`: `nil`, or, for items showing `Attacks per Second`,
      `%{physical:, elemental:, chaos:, attacks_per_second:, physical_dps:,
      elemental_dps:}`. The damage keys are lists of displayed `{min, max}`
      ranges (`Elemental Damage` can list several); the DPS values are what
      the trade site computes: the sum of each range's average × attacks per
      second (floats, 2 decimals; `0.0` without that damage).

  ## Flags and influences

    * `:corrupted`, `:mirrored`, `:unidentified`, `:split`, `:fractured`
      (`Fractured Item`), `:synthesised` (`Synthesised Item`), `:transfigured`
      (a gem's `Transfigured` line): booleans.
    * `:foulborn`: a unique whose name starts with `Foulborn ` (it has a mutated
      mod). `:name` keeps the prefix, as the game prints it.
    * `:influences`: atoms in text order, from `:shaper, :elder, :crusader,
      :redeemer, :hunter, :warlord, :searing_exarch, :eater_of_worlds`.

  ## Mods

  `:mods` is a list of `Quicksilver.Items.Item.Mod` in text order. Each keeps the
  original `line`, the `text` without its `(kind)` tag, and a `kind`.

  ## Kind-specific

    * `:gem`: `nil` or `%{level, max_level, quality, alt_quality, base_name, vaal,
      support, experience, tags}`. `alt_quality` is `:anomalous | :divergent |
      :phantasmal | nil` (legacy alt-quality name prefixes). Transfigured gems
      (`"Cleave of Rage"`) need no special handling: their name is kept verbatim
      in `:name` and `:base_type`, which is how poe.ninja lists them.
    * `:map`: `nil` or `%{tier, blighted, blight_ravaged, quantity, rarity, pack_size}`.
    * `:cluster`: `nil` or `%{size, passives, jewel_sockets, small_passive_grants}`,
      `size` being `:small | :medium | :large`, from the enchant lines.
    * `:note`: `nil` or `%{raw, kind, amount, currency}` from `Note: ~price 5 chaos`;
      `kind` is `"~price"` / `"~b/o"` (or `nil` for a free-text note), `amount` a
      number or `nil`.

  ## Everything else

  `:other_sections` keeps the sections the parser didn't use (flavour text,
  usage hints, unknown blocks), each as a list of lines. Nothing is dropped
  silently except blank lines and the separators.
  """

  defmodule Mod do
    @moduledoc """
    One mod line.

      * `kind`: `:enchant | :implicit | :explicit | :crafted | :fractured | :scourge
        | :crucible`, from the trailing ` (kind)` tag; untagged lines in the
        explicit section are `:explicit`.
      * `text`: the line without the tag (and, for "advanced" Ctrl+Alt+C text,
        without the `(min-max)` roll ranges), e.g. `"+40 to maximum Life"`.
        In advanced text the `{ ... }` header decides the kind of untagged
        lines (`Implicit Modifier` → implicit, `Master Crafted` → crafted).
        Reminder lines (wholly in parentheses) are not mods and are dropped.
      * `line`: the original line, untouched.
      * `affix`: `:prefix | :suffix | nil`, known only from advanced-mode
        `{ Prefix Modifier ... }` headers.
      * `tier`: the `(Tier: N)` of the advanced header, else `nil` (1 = best).
      * `mutated`: under a `{ Foulborn Unique Modifier }` header (advanced text only).
    """
    @enforce_keys [:kind, :text, :line]
    defstruct [:kind, :text, :line, affix: nil, tier: nil, mutated: false]

    @type kind ::
            :enchant | :implicit | :explicit | :crafted | :fractured | :scourge | :crucible
    @type t :: %__MODULE__{
            kind: kind(),
            text: String.t(),
            line: String.t(),
            affix: :prefix | :suffix | nil,
            tier: pos_integer() | nil,
            mutated: boolean()
          }
  end

  @type rarity ::
          :normal
          | :magic
          | :rare
          | :unique
          | :currency
          | :gem
          | :divination_card
          | :quest
          | :unknown
          | :none

  @type influence ::
          :shaper
          | :elder
          | :crusader
          | :redeemer
          | :hunter
          | :warlord
          | :searing_exarch
          | :eater_of_worlds

  @type t :: %__MODULE__{
          item_class: String.t() | nil,
          rarity: rarity(),
          subtype: String.t() | nil,
          name: String.t() | nil,
          base_type: String.t() | nil,
          item_level: non_neg_integer() | nil,
          quality: integer() | nil,
          quality_type: String.t() | nil,
          stack_size: non_neg_integer() | nil,
          max_stack_size: non_neg_integer() | nil,
          sockets:
            nil
            | %{
                raw: String.t(),
                groups: [[String.t()]],
                count: non_neg_integer(),
                links: non_neg_integer()
              },
          requirements: %{
            level: integer() | nil,
            str: integer() | nil,
            dex: integer() | nil,
            int: integer() | nil
          },
          properties: [{String.t(), String.t()}],
          defences:
            nil
            | %{
                armour: non_neg_integer() | nil,
                evasion: non_neg_integer() | nil,
                energy_shield: non_neg_integer() | nil
              },
          weapon:
            nil
            | %{
                physical: [{number(), number()}],
                elemental: [{number(), number()}],
                chaos: [{number(), number()}],
                attacks_per_second: float(),
                physical_dps: float(),
                elemental_dps: float()
              },
          corrupted: boolean(),
          mirrored: boolean(),
          unidentified: boolean(),
          split: boolean(),
          fractured: boolean(),
          synthesised: boolean(),
          transfigured: boolean(),
          foulborn: boolean(),
          influences: [influence()],
          mods: [Mod.t()],
          gem: nil | map(),
          map: nil | map(),
          cluster: nil | map(),
          note: nil | map(),
          other_sections: [[String.t()]]
        }

  defstruct item_class: nil,
            rarity: :unknown,
            subtype: nil,
            name: nil,
            base_type: nil,
            item_level: nil,
            quality: nil,
            quality_type: nil,
            stack_size: nil,
            max_stack_size: nil,
            sockets: nil,
            requirements: %{level: nil, str: nil, dex: nil, int: nil},
            properties: [],
            defences: nil,
            weapon: nil,
            corrupted: false,
            mirrored: false,
            unidentified: false,
            split: false,
            fractured: false,
            synthesised: false,
            transfigured: false,
            foulborn: false,
            influences: [],
            mods: [],
            gem: nil,
            map: nil,
            cluster: nil,
            note: nil,
            other_sections: []

  @doc "The mods of one kind, in text order."
  @spec mods(t(), Mod.kind()) :: [Mod.t()]
  def mods(%__MODULE__{mods: mods}, kind), do: Enum.filter(mods, &(&1.kind == kind))

  @doc """
  The item summary used by PROTOCOL.md `price.result` / `price.pending` (`item`).

  Keys are atoms; values are JSON-ready (strings, integers, booleans, `nil`).
  `rarity` is one of `"normal" | "magic" | "rare" | "unique" | "currency" |
  "gem" | "divination_card" | "other"`, from the Rarity line with the Item Class
  as a fallback; items without a Rarity line (`:none`) are `"other"`, since
  the game states no rarity (calling them "normal" would suggest a white base). `variant` is set only where the text alone determines it:
  cluster jewels (`"8 passives"`, poe.ninja's ClusterJewel variant format,
  unverified against a live line). Gem and map variants are left to the pricer.
  """
  @spec summary(t()) :: %{atom() => term()}
  def summary(%__MODULE__{} = item) do
    %{
      name: item.name || item.base_type,
      base_type: item.base_type,
      rarity: summary_rarity(item),
      item_class: item.item_class,
      item_level: item.item_level,
      corrupted: item.corrupted,
      links: item.sockets && item.sockets.links,
      stack_size: item.stack_size,
      gem_level: item.gem && item.gem.level,
      gem_quality: item.gem && item.gem.quality,
      map_tier: item.map && item.map.tier,
      variant: variant(item)
    }
  end

  defp summary_rarity(%{rarity: r}) when r in [:normal, :magic, :rare, :unique],
    do: Atom.to_string(r)

  defp summary_rarity(%{rarity: r}) when r in [:currency, :gem, :divination_card],
    do: Atom.to_string(r)

  defp summary_rarity(%{item_class: "Stackable Currency"}), do: "currency"
  defp summary_rarity(%{item_class: "Divination Cards"}), do: "divination_card"
  defp summary_rarity(%{item_class: c}) when c in ["Skill Gems", "Support Gems"], do: "gem"
  defp summary_rarity(_), do: "other"

  defp variant(%{cluster: %{passives: n}}) when is_integer(n), do: "#{n} passives"
  defp variant(_), do: nil
end
