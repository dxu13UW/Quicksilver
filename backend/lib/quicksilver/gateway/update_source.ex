defmodule Quicksilver.Gateway.UpdateSource do
  @moduledoc """
  The gateway's view of the auto-updater (PROTOCOL.md "Updates"): the calls
  `Quicksilver.Gateway.Handlers.Update` makes.

  The gateway option `:update_source` is `{module, arg}`; every callback gets
  `arg` first. Production uses `{Quicksilver.Gateway.UpdateSource.Integrations, nil}`,
  which forwards to `Quicksilver.Integrations.Updates`. Tests plug in a stub,
  so they never touch the application's updater or the network.

  Which process calls what matters:

    * `subscribe/1` is called from the connection process itself (the
      subscription belongs to the caller). Afterwards the process receives
      `{Quicksilver.Integrations, :update_status, status}` on every status
      change, `status` shaped like `status/1` returns.
    * `check/2` and `status/1` are called from a task, never from the
      connection process (the updater may be busy).
  """

  @type arg :: term()

  @doc "`Quicksilver.Integrations.Updates.check/1`: turn checking on/off; `true` also checks now."
  @callback check(arg(), enabled :: boolean()) :: term()
  @doc "The current status: the `update.status` payload (atom or string keys)."
  @callback status(arg()) :: map()
  @callback subscribe(arg()) :: :ok
end

defmodule Quicksilver.Gateway.UpdateSource.Integrations do
  @moduledoc "Production `Quicksilver.Gateway.UpdateSource`: `Quicksilver.Integrations.Updates`."

  @behaviour Quicksilver.Gateway.UpdateSource

  alias Quicksilver.Integrations.{PubSub, Updates}

  @impl true
  def check(_arg, enabled), do: Updates.check(enabled)

  @impl true
  def status(_arg), do: Updates.status()

  @impl true
  def subscribe(_arg), do: PubSub.subscribe(PubSub, :updates)
end
