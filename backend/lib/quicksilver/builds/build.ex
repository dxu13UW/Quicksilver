defmodule Quicksilver.Builds.Build do
  @moduledoc """
  The `build.result` payload (PROTOCOL "Builds: Path of Building") from a
  parsed PoB document (`Quicksilver.Builds.Xml`). Pure: the passive tree
  data comes in as an argument.

  What is read from the XML:

    * `<Build className ascendClassName level mainSocketGroup>`;
    * the main skill: in `<Skills>` (the `activeSkillSet`'s `<SkillSet>`, or
      `<Skill>`s directly under `<Skills>` in older files) the
      `mainSocketGroup`-th `<Skill>` (1-based), then its
      `mainActiveSkill`-th enabled active gem (supports skipped). Best effort:
      `nil` when any step is unclear;
    * `<Tree activeSpec>` / `<Spec title treeVersion nodes>` → stages, plus the
      active spec's `<Sockets><Socket nodeId itemId>` (tree jewels);
    * `<Items>`: `<Item id>` texts and `<ItemSet id title>` with
      `<Slot name itemId>` → item sets (`Quicksilver.Builds.PobItem`);
    * `<Notes>` text, colour codes removed, at most 20,000 characters.

  Points: allocated nodes, not counting class start, ascendancy start or any
  ascendancy node. With no tree data every allocated node is counted, which
  includes the class start (PROTOCOL: only `points` are set then). Node ids
  missing from the tree data (a newer tree) count as points but have no name.
  """

  alias Quicksilver.Builds.{PobItem, Xml}
  alias Quicksilver.Items.{Item, Parser}

  @max_notes 20_000

  # Display order of PoB's slot names; anything else follows in file order.
  @slot_order [
                "Weapon 1",
                "Weapon 2",
                "Helmet",
                "Body Armour",
                "Gloves",
                "Boots",
                "Amulet",
                "Ring 1",
                "Ring 2",
                "Ring 3",
                "Belt",
                "Flask 1",
                "Flask 2",
                "Flask 3",
                "Flask 4",
                "Flask 5",
                "Weapon 1 Swap",
                "Weapon 2 Swap"
              ]
              |> Enum.with_index()
              |> Map.new()

  @type tree :: {:ok, %{integer() => map()}} | {:error, term()}

  @doc """
  Builds the payload. `root` is the parsed document; `tree` is
  `Quicksilver.Integrations.tree_nodes/0`'s result. `name` and `export_code`
  are filled in by the caller. Returns `{:error, :bad_build}` when the root
  isn't `<PathOfBuilding>` with a `<Build>`.
  """
  @spec from_xml(Xml.element(), tree()) :: {:ok, map()} | {:error, :bad_build}
  def from_xml({"PathOfBuilding", _attrs, _kids} = root, tree) do
    case Xml.child(root, "Build") do
      nil -> {:error, :bad_build}
      build -> {:ok, payload(root, build, tree)}
    end
  end

  def from_xml(_root, _tree), do: {:error, :bad_build}

  defp payload(root, build, tree) do
    tree_el = Xml.child(root, "Tree")
    specs = if tree_el, do: Xml.children(tree_el, "Spec"), else: []
    active_spec = active(specs, Xml.attr(tree_el, "activeSpec"))
    nodes = with({:ok, %{} = n} <- tree, do: n, else: (_ -> nil))

    %{
      name: nil,
      class: blank_nil(Xml.attr(build, "className")),
      ascendancy: ascendancy(Xml.attr(build, "ascendClassName")),
      level: int(Xml.attr(build, "level")),
      tree_version: Xml.attr(active_spec, "treeVersion"),
      tree_data: if(nodes, do: "ok", else: "missing"),
      main_skill: main_skill(Xml.child(root, "Skills"), Xml.attr(build, "mainSocketGroup")),
      stages: stages(specs, nodes),
      item_sets: item_sets(Xml.child(root, "Items"), active_spec),
      notes: notes(Xml.child(root, "Notes")),
      export_code: nil
    }
  end

  @doc "Strips PoB colour codes (`^0`-`^9`, `^xRRGGBB`) and caps the length."
  @spec clean_notes(String.t()) :: String.t()
  def clean_notes(text) do
    text
    |> String.replace(~r/\^x[0-9A-Fa-f]{6}|\^[0-9]/, "")
    |> String.replace("\r\n", "\n")
    |> String.trim()
    |> String.slice(0, @max_notes)
  end

  defp notes(nil), do: ""
  defp notes(el), do: el |> Xml.text() |> clean_notes()

  defp ascendancy(a) when a in [nil, "", "None"], do: nil
  defp ascendancy(a), do: a

  defp blank_nil(""), do: nil
  defp blank_nil(v), do: v

  defp int(nil), do: nil

  defp int(v) do
    case Integer.parse(String.trim(v)) do
      {n, ""} -> n
      _ -> nil
    end
  end

  # The 1-based `index`-th element, else the first.
  defp active([], _index), do: nil

  defp active(list, index) do
    case int(index) do
      n when is_integer(n) and n >= 1 and n <= length(list) -> Enum.at(list, n - 1)
      _ -> hd(list)
    end
  end

  # --- Main skill -------------------------------------------------------------------

  defp main_skill(nil, _group), do: nil

  defp main_skill(skills, group) do
    sets = Xml.children(skills, "SkillSet")

    groups =
      case sets do
        [] ->
          Xml.children(skills, "Skill")

        _ ->
          set =
            Enum.find(sets, &(Xml.attr(&1, "id") == Xml.attr(skills, "activeSkillSet"))) ||
              hd(sets)

          Xml.children(set, "Skill")
      end

    with n when is_integer(n) and n >= 1 <- int(group),
         skill when not is_nil(skill) <- Enum.at(groups, n - 1) do
      gem_name(skill)
    else
      _ -> nil
    end
  end

  defp gem_name(skill) do
    actives =
      skill
      |> Xml.children("Gem")
      |> Enum.filter(&(Xml.attr(&1, "enabled") != "false"))
      |> Enum.reject(&support?/1)
      |> Enum.map(&blank_nil(Xml.attr(&1, "nameSpec") || ""))
      |> Enum.reject(&is_nil/1)

    index =
      case int(Xml.attr(skill, "mainActiveSkill")) do
        n when is_integer(n) and n >= 1 and n <= length(actives) -> n - 1
        _ -> 0
      end

    Enum.at(actives, index) || blank_nil(Xml.attr(skill, "label") || "")
  end

  defp support?(gem) do
    id = Xml.attr(gem, "gemId") || ""
    skill = Xml.attr(gem, "skillId") || ""

    String.contains?(id, "/SupportGem") or String.contains?(id, "Support") or
      String.starts_with?(skill, "Support")
  end

  # --- Stages -----------------------------------------------------------------------

  @doc false
  def stages(specs, nodes) do
    specs
    |> Enum.with_index(1)
    |> Enum.map(fn {spec, i} -> stage(spec, i, nodes) end)
    |> Enum.sort_by(& &1.points)
    |> Enum.map_reduce(nil, fn stage, prev ->
      {Map.put(Map.delete(stage, :ids), :added, added(stage, prev)), stage}
    end)
    |> elem(0)
  end

  defp stage(spec, index, nodes) do
    ids =
      (Xml.attr(spec, "nodes") || "")
      |> String.split(",", trim: true)
      |> Enum.map(&int/1)
      |> Enum.reject(&is_nil/1)
      |> Enum.uniq()

    counted = Enum.filter(ids, &point?(&1, nodes))
    named = fn kind -> names(ids, nodes, kind) end

    %{
      title: blank_nil(String.trim(Xml.attr(spec, "title") || "")) || "Tree #{index}",
      points: length(counted),
      keystones: named.(:keystone),
      notables: named.(:notable),
      ascendancy: named.(:ascendancy_notable),
      ids: MapSet.new(counted)
    }
  end

  defp point?(_id, nil), do: true

  defp point?(id, nodes) do
    case Map.get(nodes, id) do
      nil -> true
      %{kind: kind} when kind in [:class_start, :ascendancy_start] -> false
      %{ascendancy: a} when is_binary(a) and a != "" -> false
      _ -> true
    end
  end

  defp names(_ids, nil, _kind), do: []

  defp names(ids, nodes, kind) do
    ids
    |> Enum.flat_map(fn id ->
      case Map.get(nodes, id) do
        %{kind: ^kind, name: name} when is_binary(name) -> [name]
        _ -> []
      end
    end)
    |> Enum.uniq()
    |> Enum.sort()
  end

  defp added(stage, nil),
    do: %{points: stage.points, keystones: stage.keystones, notables: stage.notables}

  defp added(stage, prev) do
    %{
      points: MapSet.size(MapSet.difference(stage.ids, prev.ids)),
      keystones: stage.keystones -- prev.keystones,
      notables: stage.notables -- prev.notables
    }
  end

  # --- Items ------------------------------------------------------------------------

  defp item_sets(nil, _spec), do: []

  defp item_sets(items_el, spec) do
    items =
      for item <- Xml.children(items_el, "Item"), id = Xml.attr(item, "id"), into: %{} do
        {id, item}
      end

    tree_jewels =
      case spec && Xml.child(spec, "Sockets") do
        nil ->
          []

        sockets ->
          for s <- Xml.children(sockets, "Socket"),
              do: {"Jewel " <> (Xml.attr(s, "nodeId") || "?"), Xml.attr(s, "itemId")}
      end

    items_el
    |> Xml.children("ItemSet")
    |> Enum.with_index(1)
    |> Enum.map(fn {set, i} ->
      slots = for s <- Xml.children(set, "Slot"), do: {Xml.attr(s, "name"), Xml.attr(s, "itemId")}
      slot_names = MapSet.new(slots, &elem(&1, 0))
      jewels = Enum.reject(tree_jewels, fn {name, _} -> MapSet.member?(slot_names, name) end)

      %{
        title: blank_nil(String.trim(Xml.attr(set, "title") || "")) || "Item set #{i}",
        items:
          (slots ++ jewels)
          |> Enum.with_index()
          |> Enum.filter(fn {{name, id}, _} -> is_binary(name) and id not in [nil, "", "0"] end)
          |> Enum.sort_by(fn {{name, _}, pos} -> {Map.get(@slot_order, name, 100), pos} end)
          |> Enum.flat_map(fn {{name, id}, _} -> item(name, Map.get(items, id)) end)
      }
    end)
  end

  defp item(_slot, nil), do: []

  defp item(slot, el) do
    opts = [slot: slot, variant: Xml.attr(el, "variant"), variant_alt: Xml.attr(el, "variantAlt")]

    case PobItem.to_game_text(Xml.text(el), opts) do
      {:ok, text} ->
        summary =
          case Parser.parse(text) do
            {:ok, parsed} -> Item.summary(parsed)
            {:error, _} -> %{name: nil, base_type: nil, rarity: "other", item_level: nil}
          end

        [
          %{
            slot: slot,
            name: summary.name,
            base_type: summary.base_type,
            rarity: summary.rarity,
            item_level: summary.item_level,
            text: text
          }
        ]

      :error ->
        []
    end
  end
end
