defmodule Quicksilver.Builds.Source do
  @moduledoc """
  The build page's view of the integrations clients: passive tree data and
  fetching a build link. The gateway option `:build_source` is
  `{module, arg}`; every callback gets `arg` first. Production uses
  `{Quicksilver.Builds.Source.Integrations, nil}`; tests plug in fakes, so
  they never touch the network.

  Both callbacks may wait on the network; they are only called from a load
  task, never from the connection process.
  """

  @type arg :: term()

  @callback tree_nodes(arg()) :: {:ok, %{integer() => map()}} | {:error, term()}
  @callback fetch_build_code(arg(), String.t()) ::
              {:ok, String.t()} | {:error, :unsupported_link | term()}
end

defmodule Quicksilver.Builds.Source.Integrations do
  @moduledoc "Production `Quicksilver.Builds.Source`: the app's `Quicksilver.Integrations`."

  @behaviour Quicksilver.Builds.Source

  @impl true
  def tree_nodes(_arg), do: Quicksilver.Integrations.tree_nodes()

  @impl true
  def fetch_build_code(_arg, url), do: Quicksilver.Integrations.fetch_build_code(url)
end
