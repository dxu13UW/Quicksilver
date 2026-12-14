defmodule Quicksilver.Gateway.Handlers.Update do
  @moduledoc """
  PROTOCOL.md "Updates": `update.check {enabled}` → `update.status`, and the
  `update.status` pushes.

  The updater comes from the connection's `Quicksilver.Gateway.UpdateSource`
  (`conn.opts.update_source`; in production `Quicksilver.Integrations.Updates`).

  ## Message flow

    * `update.check {enabled}`: `enabled` must be a boolean, else
      `bad_request`. Subscribes this connection to status broadcasts (from
      the connection process, before anything is read, so no change can be
      missed), then (task: the updater may be busy) calls `check/2` and reads
      `status/1` → `update.status` echoing the request id. A crashed task or
      a missing updater → `internal`; the subscription stays.
    * status broadcast → `update.status` push (id `null`), only once this
      connection has sent an `update.check` (no pushes before that).

  ## Ordering

  While an `update.check` is in flight, broadcasts are held (only the newest:
  each status is complete) and sent right after the reply, unless identical
  to it. The held one is never older than the reply: the updater broadcasts
  on every change from the same process that answers `status`, so the last
  broadcast sent before the read equals the read, and anything different
  came after it.

  ## Payload

  `payload/1` emits exactly PROTOCOL's nine keys, with `null` for anything
  absent; atoms (`state`, `download_error`) become strings and a `DateTime`
  `checked_at` becomes ISO 8601 UTC to the second.

  ## Per-connection state (`conn.assigns`)

    * `:update_subscribed`: an `update.check` was received.
    * `:update_in_flight`: number of `update.check` jobs running.
    * `:update_held`: the newest status broadcast held back meanwhile.
  """

  @behaviour Quicksilver.Gateway.Handler

  require Logger

  alias Quicksilver.Gateway.Connection

  @keys [
    :state,
    :current,
    :latest,
    :release_url,
    :notes,
    :installer_path,
    :sha256,
    :download_error,
    :checked_at
  ]

  # --- Requests -------------------------------------------------------------------

  @impl true
  def handle_message("update.check", %{"enabled" => enabled}, conn) when is_boolean(enabled) do
    {source, arg} = conn.opts.update_source
    :ok = source.subscribe(arg)

    conn =
      conn
      |> put(:update_subscribed, true)
      |> put(:update_in_flight, get(conn, :update_in_flight, 0) + 1)

    job = fn ->
      source.check(arg, enabled)
      source.status(arg)
    end

    {:async, job, conn}
  end

  def handle_message("update.check", _payload, conn),
    do: {:error, :bad_request, ~s(update.check needs a boolean "enabled".), conn}

  # --- Task results ---------------------------------------------------------------

  @impl true
  def handle_async("update.check", outcome, conn) do
    conn = put(conn, :update_in_flight, max(get(conn, :update_in_flight, 0) - 1, 0))

    {reply, sent} =
      case outcome do
        {:ok, status} when is_map(status) ->
          payload = payload(status)
          {{:reply, "update.status", payload}, payload}

        outcome ->
          Logger.error("gateway: update.check failed: #{inspect(outcome)}")
          {{:error, :internal, "Something went wrong in the backend."}, nil}
      end

    {pushes, conn} = flush(conn, sent)
    {:frames, [reply | pushes], conn}
  end

  # --- Broadcasts -------------------------------------------------------------------

  @impl true
  def handle_info({Quicksilver.Integrations, :update_status, status}, conn) when is_map(status) do
    cond do
      not get(conn, :update_subscribed, false) -> {:ok, conn}
      get(conn, :update_in_flight, 0) > 0 -> {:ok, put(conn, :update_held, status)}
      true -> {:push, [{"update.status", payload(status)}], conn}
    end
  end

  def handle_info(_message, conn), do: {:ok, conn}

  # --- Payload ----------------------------------------------------------------------

  @doc """
  The wire `update.status` payload for an updater status map (atom or string
  keys): exactly PROTOCOL's keys, `nil` for missing ones.
  """
  @spec payload(map()) :: map()
  def payload(status) do
    Map.new(@keys, fn key -> {key, wire(key, fetch(status, key))} end)
  end

  defp fetch(status, key) do
    case Map.fetch(status, key) do
      {:ok, value} -> value
      :error -> Map.get(status, Atom.to_string(key))
    end
  end

  defp wire(:checked_at, %DateTime{} = at),
    do:
      at |> DateTime.shift_zone!("Etc/UTC") |> DateTime.truncate(:second) |> DateTime.to_iso8601()

  defp wire(_key, value) when is_boolean(value) or is_nil(value), do: value
  defp wire(_key, value) when is_atom(value), do: Atom.to_string(value)
  defp wire(_key, value), do: value

  # --- Held pushes ------------------------------------------------------------------

  defp flush(conn, sent) do
    held = get(conn, :update_held, nil)

    cond do
      held == nil or get(conn, :update_in_flight, 0) > 0 ->
        {[], conn}

      payload(held) == sent ->
        {[], put(conn, :update_held, nil)}

      true ->
        {[{:push, "update.status", payload(held)}], put(conn, :update_held, nil)}
    end
  end

  defp get(%Connection{assigns: assigns}, key, default), do: Map.get(assigns, key, default)

  defp put(%Connection{} = conn, key, value),
    do: %{conn | assigns: Map.put(conn.assigns, key, value)}
end
