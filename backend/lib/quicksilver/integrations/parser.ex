defmodule Quicksilver.Integrations.Parser do
  @moduledoc """
  Pure functions that turn decoded JSON from external sources into our own
  shapes. Shapes are documented in DATA_SOURCES.md "Endpoints"; anything
  unexpected returns `{:error, :bad_shape}` rather than raising.
  """

  @type league :: %{id: String.t(), text: String.t()}
  @type rate_row :: %{
          id: String.t(),
          name: String.t(),
          chaos: float(),
          divine: float(),
          change_7d: float() | nil,
          volume_chaos: float() | nil,
          category: String.t() | nil,
          details_id: String.t() | nil,
          listing_count: nil
        }

  @typedoc """
  One poe.ninja stash item overview line (DATA_SOURCES.md "poe.ninja").
  Fields that don't apply to the type are nil.
  """
  @type stash_line :: %{
          id: integer() | nil,
          name: String.t(),
          base_type: String.t() | nil,
          variant: String.t() | nil,
          links: integer() | nil,
          item_type: String.t() | nil,
          frame_type: integer() | nil,
          gem_level: integer() | nil,
          gem_quality: integer() | nil,
          gem_kind: String.t() | nil,
          corrupted: boolean(),
          foulborn: boolean(),
          mutated_modifiers: [String.t()],
          mutated_optional: [String.t()],
          map_tier: integer() | nil,
          level_required: integer() | nil,
          ilvl: integer() | nil,
          influences: [String.t()] | nil,
          cluster_passives: integer() | nil,
          chaos: float(),
          divine: float() | nil,
          listing_count: integer() | nil,
          details_id: String.t() | nil
        }

  @doc """
  Trade league list → PC leagues in source order. An empty PC list is an error
  (it would leave the selector empty).
  """
  @spec trade_leagues(term()) :: {:ok, [league()]} | {:error, :bad_shape}
  def trade_leagues(%{"result" => result}) when is_list(result) do
    leagues =
      for %{"id" => id, "realm" => "pc"} = l <- result, is_binary(id) do
        %{id: id, text: if(is_binary(l["text"]), do: l["text"], else: id)}
      end

    if leagues == [], do: {:error, :bad_shape}, else: {:ok, leagues}
  end

  def trade_leagues(_), do: {:error, :bad_shape}

  @doc "poe.ninja index-state → names of leagues with economy data."
  @spec ninja_economy_leagues(term()) :: {:ok, [String.t()]} | {:error, :bad_shape}
  def ninja_economy_leagues(%{"economyLeagues" => leagues}) when is_list(leagues),
    do: {:ok, for(%{"name" => n} <- leagues, is_binary(n), do: n)}

  def ninja_economy_leagues(_), do: {:error, :bad_shape}

  @doc """
  poe.ninja exchange overview → `%{divine_chaos: float, rows: [rate_row]}`,
  rows sorted by chaos value, descending.

  * `divine_chaos` is the `divine` line's `primaryValue` when present (so the
    Divine Orb row shows exactly 1.0 divine), else `1 / core.rates.divine`.
  * Names come from `items`, joined on `id` (as do `category`, e.g.
    `"Catalysts"` inside `Currency`, and `details_id`).
  * The exchange has no listing count: `listing_count` is always nil;
    `volume_chaos` is the traded volume in chaos.
  * Empty `lines` means poe.ninja doesn't support the type (verified: unknown
    types return 200 with empty lines): `{:error, :unsupported_type}`.
  """
  @spec exchange_rates(term()) ::
          {:ok, %{divine_chaos: float(), rows: [rate_row()]}}
          | {:error, :unsupported_type | :no_divine_rate | :bad_shape}
  def exchange_rates(%{"lines" => []}), do: {:error, :unsupported_type}

  def exchange_rates(%{"lines" => lines} = body) when is_list(lines) do
    items = for %{"id" => id} = i <- List.wrap(body["items"]), into: %{}, do: {id, i}

    with {:ok, divine_chaos} <- divine_chaos(body, lines) do
      rows =
        for %{"id" => id, "primaryValue" => chaos} = line <- lines,
            is_binary(id),
            is_number(chaos) do
          chaos = chaos * 1.0
          item = Map.get(items, id, %{})

          %{
            id: id,
            name: string(item["name"]) || id,
            chaos: chaos,
            divine: chaos / divine_chaos,
            change_7d: number(get_in(line, ["sparkline", "totalChange"])),
            volume_chaos: number(line["volumePrimaryValue"]),
            category: string(item["category"]),
            details_id: string(item["detailsId"]),
            listing_count: nil
          }
        end

      {:ok, %{divine_chaos: divine_chaos, rows: Enum.sort_by(rows, & &1.chaos, :desc)}}
    end
  end

  def exchange_rates(_), do: {:error, :bad_shape}

  defp divine_chaos(body, lines) do
    line = Enum.find(lines, &match?(%{"id" => "divine"}, &1))

    cond do
      is_map(line) and is_number(line["primaryValue"]) and line["primaryValue"] > 0 ->
        {:ok, line["primaryValue"] * 1.0}

      is_number(get_in(body, ["core", "rates", "divine"])) and
          get_in(body, ["core", "rates", "divine"]) > 0 ->
        {:ok, 1.0 / body["core"]["rates"]["divine"]}

      true ->
        {:error, :no_divine_rate}
    end
  end

  @typedoc "Where an exchange item's icon can be downloaded (`exchange_images/1`)."
  @type image_source :: %{id: String.t(), name: String.t(), url: String.t()}

  @doc """
  poe.ninja exchange overview → icon sources `[%{id, name, url}]` (verified
  2026-12-05 on the `Currency` overview):

    * `core.items` first: the chaos and divine entries (`id` `"chaos"` /
      `"divine"`), so **Chaos Orb is included** even though it has no rates
      row; then `items` (one per line, joined to `lines` on `id`).
    * `image` is a path relative to `web.poecdn.com`
      (`/gen/image/.../CurrencyRerollRare.png`), resolved with
      `Quicksilver.Integrations.Urls.poe_cdn_image/1`. Entries without an
      image (divination cards have none), without a string id, or with an
      image URL on another host are skipped.
    * The first entry per `id` wins; the name falls back to the id.
  """
  @spec exchange_images(term()) :: [image_source()]
  def exchange_images(body) when is_map(body) do
    core = get_in(body, ["core", "items"])

    entries =
      List.wrap(if is_list(core), do: core) ++
        List.wrap(if is_list(body["items"]), do: body["items"])

    entries
    |> Enum.flat_map(fn
      %{"id" => id} = item when is_binary(id) and id != "" ->
        case Quicksilver.Integrations.Urls.poe_cdn_image(item["image"]) do
          nil -> []
          url -> [%{id: id, name: string(item["name"]) || id, url: url}]
        end

      _ ->
        []
    end)
    |> Enum.uniq_by(& &1.id)
  end

  def exchange_images(_), do: []

  @doc """
  poe.ninja stash item overview → item price lines (`t:stash_line/0`), in
  response order. `type` is the overview type the response belongs to; it
  decides what `levelRequired` and `variant` mean (verified 2026-11-23):

    * `"BaseType"`: `levelRequired` is the item level bucket (82..86, 86 = 86+)
      → `ilvl`; `variant` is the influences (`"Shaper/Hunter"`) → `influences`
      (`[]` when there is no variant).
    * `"ClusterJewel"`: `levelRequired` is the item level (50, 68, 75, 84) →
      `ilvl`; `variant` is `"<n> passives"` → `cluster_passives`; `name` is
      the enchant text, `base_type` the jewel size.
    * Everything else: `ilvl` nil; `level_required` is the raw value.

  For every type: `corrupted` is a boolean (poe.ninja omits the key when
  false); `gem_quality` is 0 for a gem line without `gemQuality`; `map_tier`
  comes from `"(Tier N)"` in `name` or `baseType`; `foulborn` is true for
  mutated uniques (`mutatedModifiers` present; the name starts with
  "Foulborn "); `mutated_modifiers` is the texts of `mutatedModifiers` (`[]`
  when absent) and `mutated_optional` the subset poe.ninja flags
  `optional: true` (either/or alternatives with ranges in the text, e.g.
  Foulborn Anathema's "(1-34)% increased" / "reduced" Curse duration: the
  item has one of them); `frame_type` is poe.ninja's numeric `itemClass` (3 unique,
  4 gem, 0..2 by rarity for maps and bases).

  Empty `lines` means the type isn't served here (verified for `Fragment`):
  `{:error, :unsupported_type}`.
  """
  @spec stash_items(term(), String.t() | nil) ::
          {:ok, [stash_line()]} | {:error, :unsupported_type | :bad_shape}
  def stash_items(json, type \\ nil)

  def stash_items(%{"lines" => []}, _type), do: {:error, :unsupported_type}

  def stash_items(%{"lines" => lines}, type) when is_list(lines) do
    items =
      for %{"name" => name, "chaosValue" => chaos} = l <- lines,
          is_binary(name),
          is_number(chaos),
          do: stash_line(l, name, chaos, type)

    {:ok, items}
  end

  def stash_items(_, _type), do: {:error, :bad_shape}

  defp stash_line(l, name, chaos, type) do
    gem_level = integer(l["gemLevel"])
    level = integer(l["levelRequired"])
    variant = string(l["variant"])
    mutated = l["mutatedModifiers"]

    %{
      id: integer(l["id"]),
      name: name,
      base_type: string(l["baseType"]),
      variant: variant,
      links: integer(l["links"]),
      item_type: string(l["itemType"]),
      frame_type: integer(l["itemClass"]),
      gem_level: gem_level,
      gem_quality: integer(l["gemQuality"]) || if(gem_level, do: 0),
      gem_kind: string(get_in(l, ["metadata", "gemKind"])),
      corrupted: l["corrupted"] == true,
      foulborn: (is_list(mutated) and mutated != []) or String.starts_with?(name, "Foulborn "),
      mutated_modifiers: mutated_texts(mutated, fn _ -> true end),
      mutated_optional: mutated_texts(mutated, &(&1["optional"] == true)),
      map_tier: tier(name) || tier(l["baseType"]),
      level_required: level,
      ilvl: if(type in ["BaseType", "ClusterJewel"], do: level),
      influences: if(type == "BaseType", do: influences(variant)),
      cluster_passives: if(type == "ClusterJewel", do: passives(variant)),
      chaos: chaos * 1.0,
      divine: number(l["divineValue"]),
      listing_count: integer(l["listingCount"]),
      details_id: string(l["detailsId"])
    }
  end

  defp mutated_texts(mods, keep?) when is_list(mods),
    do: for(%{"text" => t} = m <- mods, is_binary(t), keep?.(m), do: t)

  defp mutated_texts(_, _keep?), do: []

  defp tier(s) when is_binary(s) do
    case Regex.run(~r/\(Tier (\d+)\)/, s) do
      [_, n] -> String.to_integer(n)
      nil -> nil
    end
  end

  defp tier(_), do: nil

  defp influences(nil), do: []
  defp influences(variant), do: String.split(variant, "/", trim: true)

  defp passives(variant) when is_binary(variant) do
    case Regex.run(~r/^(\d+) passives?$/, variant) do
      [_, n] -> String.to_integer(n)
      nil -> nil
    end
  end

  defp passives(_), do: nil

  # --- Official trade API -------------------------------------------------------

  @type trade_search :: %{
          id: String.t(),
          total: non_neg_integer(),
          result_ids: [String.t()],
          complexity: integer() | nil,
          inexact: boolean()
        }

  @type trade_listing :: %{
          id: String.t(),
          price: %{amount: number(), currency: String.t(), type: String.t() | nil} | nil,
          indexed_at: DateTime.t() | nil,
          item: %{
            name: String.t() | nil,
            type_line: String.t() | nil,
            base_type: String.t() | nil,
            rarity: String.t() | nil,
            ilvl: integer() | nil,
            identified: boolean(),
            corrupted: boolean()
          }
        }

  @doc "Trade search response → id, total and listing ids (DATA_SOURCES.md)."
  @spec trade_search(term()) :: {:ok, trade_search()} | {:error, :bad_shape}
  def trade_search(%{"id" => id, "result" => ids} = json) when is_binary(id) and is_list(ids) do
    {:ok,
     %{
       id: id,
       total: if(is_integer(json["total"]), do: json["total"], else: length(ids)),
       result_ids: Enum.filter(ids, &is_binary/1),
       complexity: if(is_integer(json["complexity"]), do: json["complexity"]),
       inexact: json["inexact"] == true
     }}
  end

  def trade_search(_), do: {:error, :bad_shape}

  @doc """
  Trade fetch response → listings, in response order. Gone listings (`null`
  entries) are skipped.

  **Only what pricing needs is kept.** Seller data (`account` name and
  character, `whisper`, stash tab name and position, the item `note`) is
  dropped here: it is other players' personal data and Quicksilver doesn't
  use it for pricing. `rarity` is lowercased (`"rare"`); `corrupted` is
  `false` when the key is absent (the API omits it then).
  """
  @spec trade_listings(term()) :: {:ok, [trade_listing()]} | {:error, :bad_shape}
  def trade_listings(%{"result" => result}) when is_list(result) do
    {:ok,
     for %{"id" => id, "listing" => listing, "item" => item} <- result,
         is_binary(id),
         is_map(listing),
         is_map(item) do
       %{
         id: id,
         price: trade_price(listing["price"]),
         indexed_at: datetime(listing["indexed"]),
         item: %{
           name: blank_to_nil(item["name"]),
           type_line: blank_to_nil(item["typeLine"]),
           base_type: blank_to_nil(item["baseType"]),
           rarity: if(is_binary(item["rarity"]), do: String.downcase(item["rarity"])),
           ilvl: if(is_integer(item["ilvl"]), do: item["ilvl"]),
           identified: item["identified"] != false,
           corrupted: item["corrupted"] == true
         }
       }
     end}
  end

  def trade_listings(_), do: {:error, :bad_shape}

  @doc """
  Trade static data (`/api/trade/data/stats|items|static`) → groups with
  atom-keyed entries:

    * `:stats` entries: `%{id, text, type, options}` (`options`: `[%{id, text}]` or nil)
    * `:items` entries: `%{type, text, name, unique, disc}` (`text`/`name` nil for bases)
    * `:static` entries: `%{id, text, image}`

  Each group is `%{id, label, entries}`.
  """
  @spec trade_data(:stats | :items | :static, term()) :: {:ok, [map()]} | {:error, :bad_shape}
  def trade_data(kind, %{"result" => groups}) when is_list(groups) do
    parsed =
      for %{"entries" => entries} = g <- groups, is_list(entries) do
        %{
          id: g["id"],
          label: g["label"],
          entries:
            entries
            |> Enum.map(&data_entry(kind, &1))
            |> Enum.reject(&is_nil/1)
        }
      end

    if parsed == [], do: {:error, :bad_shape}, else: {:ok, parsed}
  end

  def trade_data(_kind, _), do: {:error, :bad_shape}

  defp data_entry(:stats, %{"id" => id, "text" => text} = e) when is_binary(id) do
    options =
      case e["option"] do
        %{"options" => opts} when is_list(opts) ->
          for %{"id" => oid, "text" => otext} <- opts, do: %{id: oid, text: otext}

        _ ->
          nil
      end

    %{id: id, text: text, type: e["type"], options: options}
  end

  defp data_entry(:items, %{"type" => type} = e) when is_binary(type) do
    %{
      type: type,
      text: e["text"],
      name: e["name"],
      unique: match?(%{"unique" => true}, e["flags"]),
      disc: e["disc"]
    }
  end

  defp data_entry(:static, %{"id" => id} = e) when is_binary(id),
    do: %{id: id, text: e["text"], image: e["image"]}

  defp data_entry(_, _), do: nil

  defp trade_price(%{"amount" => amount, "currency" => currency} = p)
       when is_number(amount) and is_binary(currency),
       do: %{amount: amount, currency: currency, type: p["type"]}

  defp trade_price(_), do: nil

  defp datetime(s) when is_binary(s) do
    case DateTime.from_iso8601(s) do
      {:ok, dt, _} -> dt
      _ -> nil
    end
  end

  defp datetime(_), do: nil

  defp blank_to_nil(s) when is_binary(s) and s != "", do: s
  defp blank_to_nil(_), do: nil

  defp number(n) when is_number(n), do: n * 1.0
  defp number(_), do: nil

  defp integer(n) when is_integer(n), do: n
  defp integer(_), do: nil

  defp string(s) when is_binary(s), do: s
  defp string(_), do: nil
end
