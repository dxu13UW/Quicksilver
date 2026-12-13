defmodule Quicksilver.Test.BuildFixtures do
  @moduledoc """
  Synthetic Path of Building data for the build tests (no real builds are
  committed): the fixture document, a fake passive tree, and fake
  `Quicksilver.Builds.Source`s.
  """

  @fixture Path.expand("../fixtures/builds/synthetic_build.xml", __DIR__)

  def xml, do: File.read!(@fixture)

  @doc "Node data shaped like `Quicksilver.Integrations.tree_nodes/0`."
  def tree do
    %{
      1 => %{name: "WITCH", kind: :class_start, ascendancy: nil},
      10 => %{name: "Intelligence", kind: :normal, ascendancy: nil},
      20 => %{name: "Arcane Focus", kind: :notable, ascendancy: nil},
      30 => %{name: "Elemental Overload", kind: :keystone, ascendancy: nil},
      40 => %{name: "Heart of Thunder", kind: :notable, ascendancy: nil},
      50 => %{name: "Jewel Socket", kind: :normal, ascendancy: nil},
      60 => %{name: "Elementalist", kind: :ascendancy_start, ascendancy: "Elementalist"},
      61 => %{name: "Shaper of Flames", kind: :ascendancy_notable, ascendancy: "Elementalist"},
      62 => %{name: "Small asc", kind: :normal, ascendancy: "Elementalist"}
    }
  end
end

defmodule Quicksilver.Test.FakeBuildSource do
  @moduledoc """
  `Quicksilver.Builds.Source` for tests. `arg` is a map:
  `:tree` (`{:ok, nodes}` / `{:error, r}`), `:links` (url → result),
  `:test` (pid told `{:fetch, url}`), `:delay_ms` (sleep in fetches).
  """

  @behaviour Quicksilver.Builds.Source

  @impl true
  def tree_nodes(arg), do: Map.get(arg, :tree, {:error, :offline})

  @impl true
  def fetch_build_code(arg, url) do
    if pid = arg[:test], do: send(pid, {:fetch, url})
    if ms = arg[:delay_ms], do: Process.sleep(ms)
    Map.get(arg[:links] || %{}, url, {:error, :unsupported_link})
  end
end
