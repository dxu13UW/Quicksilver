defmodule Quicksilver.Pricing.CorePriorities do
  @moduledoc """
  Per-item-class stat priorities for the **core** trade search of rare gear
  (PC-4; `Quicksilver.Pricing.TradeQuery.core/4`). The data lives in
  `priv/pricing/core_priorities.json`, which the owner edits by hand; its
  format and the stat keys are documented in `priv/pricing/README.md`.

    * `parse/1` (pure): JSON text → `{:ok, priorities, warnings}` or
      `{:error, reason}`. Unknown stat keys and bad entries are dropped with
      a warning; classes the file doesn't list keep the built-in default.
    * `load/1`: reads a file; a missing or invalid file gives the built-in
      defaults and logs a warning. Never raises.
    * `get/0`: the app's priorities, loaded from priv on first use and kept
      in `:persistent_term` (no process: there is nothing to supervise, and
      a restart of the backend re-reads the file).
    * `keys_for/2`: the ordered stat keys for an item class (`"Weapons"`
      covers the weapon classes without their own entry).

  Priorities are `%{item class => [stat key atom]}`. Only the `"default"`
  profile is read; other top-level profiles are left for build-specific
  lists later.
  """

  require Logger

  @type t :: %{String.t() => [atom()]}

  @stat_keys ~w(life ele_res chaos_res str dex int attributes es life_pct movement_speed
                gem_levels spell_damage damage added_damage crit_multi crit_chance
                attack_speed cast_speed pdps edps best_dps)a

  @weapon_classes ~w(Bows Claws Daggers Sceptres Staves Warstaves Wands) ++
                    [
                      "Rune Daggers",
                      "One Hand Axes",
                      "One Hand Maces",
                      "One Hand Swords",
                      "Thrusting One Hand Swords",
                      "Two Hand Axes",
                      "Two Hand Maces",
                      "Two Hand Swords"
                    ]

  # Same as priv/pricing/core_priorities.json as shipped (2026-11-25).
  @defaults %{
    "Gloves" => [:chaos_res, :life, :attributes, :ele_res, :es, :attack_speed],
    "Boots" => [:movement_speed, :life, :chaos_res, :ele_res, :attributes, :es],
    "Helmets" => [:life, :es, :chaos_res, :ele_res, :attributes],
    "Body Armours" => [:life, :es, :chaos_res, :ele_res, :attributes],
    "Shields" => [:life, :es, :spell_damage, :chaos_res, :ele_res],
    "Belts" => [:life, :ele_res, :chaos_res, :str, :es],
    "Rings" => [:life, :ele_res, :chaos_res, :attributes, :added_damage],
    "Amulets" => [:gem_levels, :crit_multi, :life, :es, :ele_res, :chaos_res, :attributes],
    "Quivers" => [:life, :crit_multi, :added_damage, :attack_speed, :ele_res],
    "Jewels" => [
      :life_pct,
      :crit_multi,
      :es,
      :damage,
      :attack_speed,
      :cast_speed,
      :chaos_res,
      :ele_res
    ],
    "Abyss Jewels" => [
      :life_pct,
      :crit_multi,
      :es,
      :damage,
      :attack_speed,
      :cast_speed,
      :chaos_res,
      :ele_res
    ],
    "Weapons" => [
      :best_dps,
      :crit_multi,
      :crit_chance,
      :gem_levels,
      :spell_damage,
      :attack_speed,
      :cast_speed
    ]
  }

  @doc "The built-in priorities (used when the file is missing or invalid)."
  @spec defaults() :: t()
  def defaults, do: @defaults

  @doc "Every stat key the priorities may use."
  @spec stat_keys() :: [atom()]
  def stat_keys, do: @stat_keys

  @doc "The app's priorities: `priv/pricing/core_priorities.json`, read once."
  @spec get() :: t()
  def get do
    case :persistent_term.get({__MODULE__, :priorities}, nil) do
      nil ->
        priorities = load(path())
        :persistent_term.put({__MODULE__, :priorities}, priorities)
        priorities

      priorities ->
        priorities
    end
  end

  @doc "Path of the shipped priorities file."
  @spec path() :: Path.t()
  def path, do: Application.app_dir(:quicksilver, "priv/pricing/core_priorities.json")

  @doc "Reads `path`; built-in defaults (and a warning) if it's missing or invalid."
  @spec load(Path.t()) :: t()
  def load(path) do
    with {:ok, text} <- File.read(path),
         {:ok, priorities, warnings} <- parse(text) do
      Enum.each(warnings, &Logger.warning("pricing: #{Path.basename(path)}: #{&1}"))
      priorities
    else
      {:error, reason} ->
        Logger.warning(
          "pricing: can't use #{path} (#{inspect(reason)}); using the built-in core priorities"
        )

        @defaults
    end
  rescue
    e ->
      Logger.warning(
        "pricing: reading #{inspect(path)} raised #{inspect(e)}; using the built-in core priorities"
      )

      @defaults
  end

  @doc """
  Parses the file's JSON text. Returns the `"default"` profile merged over
  the built-in defaults, plus warnings for what was dropped.
  """
  @spec parse(String.t()) :: {:ok, t(), [String.t()]} | {:error, term()}
  def parse(text) when is_binary(text) do
    case Jason.decode(text) do
      {:ok, %{"default" => profile}} when is_map(profile) ->
        {parsed, warnings} =
          profile
          |> Enum.reject(fn {class, _} -> String.starts_with?(class, "_") end)
          |> Enum.sort()
          |> Enum.reduce({%{}, []}, fn {class, keys}, {acc, warnings} ->
            case parse_keys(class, keys) do
              {:ok, list, w} -> {Map.put(acc, class, list), warnings ++ w}
              {:error, w} -> {acc, warnings ++ [w]}
            end
          end)

        {:ok, Map.merge(@defaults, parsed), warnings}

      {:ok, _} ->
        {:error, :no_default_profile}

      {:error, %Jason.DecodeError{} = e} ->
        {:error, {:invalid_json, Exception.message(e)}}
    end
  end

  defp parse_keys(class, keys) when is_list(keys) do
    known = Map.new(@stat_keys, &{Atom.to_string(&1), &1})

    {list, unknown} =
      Enum.reduce(keys, {[], []}, fn key, {list, unknown} ->
        case is_binary(key) and Map.get(known, key) do
          atom when is_atom(atom) and atom not in [nil, false] -> {[atom | list], unknown}
          _ -> {list, [key | unknown]}
        end
      end)

    warnings =
      for key <- Enum.reverse(unknown),
          do: "#{class}: unknown stat key #{inspect(key)} (ignored)"

    {:ok, list |> Enum.reverse() |> Enum.uniq(), warnings}
  end

  defp parse_keys(class, other),
    do:
      {:error, "#{class}: expected a list of stat keys, got #{inspect(other)}; using the default"}

  @doc "Ordered stat keys for `item_class` (weapon classes fall back to `\"Weapons\"`)."
  @spec keys_for(t(), String.t() | nil) :: [atom()]
  def keys_for(priorities, item_class) do
    cond do
      is_map_key(priorities, item_class) -> Map.fetch!(priorities, item_class)
      item_class in @weapon_classes -> Map.get(priorities, "Weapons", [])
      true -> []
    end
  end
end
