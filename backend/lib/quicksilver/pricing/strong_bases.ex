defmodule Quicksilver.Pricing.StrongBases do
  @moduledoc """
  Strong crafting bases: PROTOCOL "Price check" `strong_base` (2026-11-26).
  The data lives in `priv/pricing/strong_bases.json`, which the owner edits
  by hand; its format is documented in `priv/pricing/README.md`.

    * `parse/1` (pure): JSON text → `{:ok, entries, warnings}` or
      `{:error, reason}`. Bad entries are dropped with a warning.
    * `load/1`: reads a file; a missing or invalid file gives an empty list
      and logs a warning. Never raises.
    * `get/0`: the app's list, loaded from priv on first use and kept in
      `:persistent_term` (no process: nothing to supervise; a backend restart
      re-reads the file).
    * `lookup/2` (pure): the `strong_base` value for a parsed item, or `nil`.

  Lookup is local and in memory: no data-source call, no HTTP request.

  ## Matching

    * Rarity Normal, Magic or Rare only (never uniques or anything else).
    * Base type: `item.base_type`. Identified magic items have none (their
      name line mixes affixes and base; `Quicksilver.Items.Item`), so for
      them the **longest list entry contained in the name** is used. This
      needs no trade item list: if the real base is on the list, the name
      contains it; the only live base type that contains a listed name is
      `"Archon Kite Shield Piece"`, which is never a magic item (checked
      against the full trade item list, 2026-11-26).
    * `item.item_level` ≥ the entry's `min_item_level` (an item without an
      item level never matches, unless the minimum is 0).
    * `requires: "influenced_or_fractured"`: the item must have an influence
      (`item.influences`) or be fractured (`item.fractured`).
  """

  require Logger

  alias Quicksilver.Items.Item

  @type entry :: %{
          base_type: String.t(),
          min_item_level: non_neg_integer(),
          note: String.t() | nil,
          requires: :influenced_or_fractured | nil
        }

  @requires %{"influenced_or_fractured" => :influenced_or_fractured}

  @doc "The app's strong bases: `priv/pricing/strong_bases.json`, read once."
  @spec get() :: [entry()]
  def get do
    case :persistent_term.get({__MODULE__, :bases}, nil) do
      nil ->
        bases = load(path())
        :persistent_term.put({__MODULE__, :bases}, bases)
        bases

      bases ->
        bases
    end
  end

  @doc "Path of the shipped file."
  @spec path() :: Path.t()
  def path, do: Application.app_dir(:quicksilver, "priv/pricing/strong_bases.json")

  @doc "Reads `path`; an empty list (and a warning) if it's missing or invalid."
  @spec load(Path.t()) :: [entry()]
  def load(path) do
    with {:ok, text} <- File.read(path),
         {:ok, bases, warnings} <- parse(text) do
      Enum.each(warnings, &Logger.warning("pricing: #{Path.basename(path)}: #{&1}"))
      bases
    else
      {:error, reason} ->
        Logger.warning(
          "pricing: can't use #{path} (#{inspect(reason)}); no strong bases will be flagged"
        )

        []
    end
  rescue
    e ->
      Logger.warning(
        "pricing: reading #{inspect(path)} raised #{inspect(e)}; no strong bases will be flagged"
      )

      []
  end

  @doc """
  Parses the file's JSON text: `{"version": 1, "bases": [...]}`. Entries
  that aren't valid are dropped with a warning; a repeated base type keeps
  its first entry.
  """
  @spec parse(String.t()) :: {:ok, [entry()], [String.t()]} | {:error, term()}
  def parse(text) when is_binary(text) do
    case Jason.decode(text) do
      {:ok, %{"version" => 1, "bases" => bases}} when is_list(bases) ->
        {entries, warnings, _seen} =
          bases
          |> Enum.with_index()
          |> Enum.reduce({[], [], MapSet.new()}, fn {raw, i}, {acc, warnings, seen} ->
            case parse_entry(raw) do
              {:ok, %{base_type: base} = entry} ->
                if MapSet.member?(seen, base) do
                  {acc, ["bases[#{i}]: #{inspect(base)} repeated (ignored)" | warnings], seen}
                else
                  {[entry | acc], warnings, MapSet.put(seen, base)}
                end

              {:error, why} ->
                {acc, ["bases[#{i}]: #{why} (ignored)" | warnings], seen}
            end
          end)

        {:ok, Enum.reverse(entries), Enum.reverse(warnings)}

      {:ok, %{"version" => v}} when v != 1 ->
        {:error, {:unsupported_version, v}}

      {:ok, _} ->
        {:error, :no_bases_list}

      {:error, %Jason.DecodeError{} = e} ->
        {:error, {:invalid_json, Exception.message(e)}}
    end
  end

  defp parse_entry(%{"base_type" => base, "min_item_level" => ilvl} = raw)
       when is_binary(base) and base != "" and is_integer(ilvl) and ilvl >= 0 do
    note = Map.get(raw, "note")

    requires =
      case Map.fetch(raw, "requires") do
        :error -> {:ok, nil}
        {:ok, nil} -> {:ok, nil}
        {:ok, r} -> Map.fetch(@requires, r) |> ok_or({:unknown_requires, r})
      end

    cond do
      not (is_nil(note) or is_binary(note)) ->
        {:error, "#{inspect(base)}: note must be a string or null"}

      # An unknown condition can't be checked; flagging the base anyway
      # would be wrong, so the entry is dropped.
      match?({:error, _}, requires) ->
        {:error, "#{inspect(base)}: unknown requires #{inspect(raw["requires"])}"}

      true ->
        {:ok, r} = requires
        {:ok, %{base_type: base, min_item_level: ilvl, note: note, requires: r}}
    end
  end

  defp parse_entry(raw),
    do:
      {:error,
       "expected {base_type: non-empty string, min_item_level: integer >= 0}, got #{inspect(raw)}"}

  defp ok_or({:ok, v}, _), do: {:ok, v}
  defp ok_or(:error, reason), do: {:error, reason}

  @doc """
  The PROTOCOL `strong_base` value for `item`
  (`%{base_type, min_item_level, note}`), or `nil`. See "Matching".
  """
  @spec lookup(Item.t(), [entry()]) :: %{atom() => term()} | nil
  def lookup(item, bases \\ get())

  def lookup(%Item{rarity: rarity} = item, bases)
      when rarity in [:normal, :magic, :rare] and is_list(bases) do
    with %{} = entry <- find(item, bases),
         true <- ilvl_ok?(item.item_level, entry.min_item_level),
         true <- requires_ok?(entry.requires, item) do
      Map.take(entry, [:base_type, :min_item_level, :note])
    else
      _ -> nil
    end
  end

  def lookup(_item, _bases), do: nil

  defp find(%Item{base_type: base}, bases) when is_binary(base),
    do: Enum.find(bases, &(&1.base_type == base))

  defp find(%Item{rarity: :magic, name: name}, bases) when is_binary(name) do
    bases
    |> Enum.filter(&String.contains?(name, &1.base_type))
    |> Enum.max_by(&String.length(&1.base_type), fn -> nil end)
  end

  defp find(_item, _bases), do: nil

  defp ilvl_ok?(_ilvl, 0), do: true
  defp ilvl_ok?(ilvl, min) when is_integer(ilvl), do: ilvl >= min
  defp ilvl_ok?(_ilvl, _min), do: false

  defp requires_ok?(nil, _item), do: true

  defp requires_ok?(:influenced_or_fractured, item),
    do: item.influences != [] or item.fractured == true
end
