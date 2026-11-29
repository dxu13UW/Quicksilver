defmodule Quicksilver.Gateway.Handlers.Price do
  @moduledoc """
  PROTOCOL.md "Price check": `price.request` → zero or more `price.pending`,
  then exactly one `price.result` or `error`; `price.cancel` →
  `price.cancelled` (PC-6, PC-7, PC-9). Pricing itself is
  `Quicksilver.Pricing`, over `conn.opts.pricing_source`.

  ## Message flow

    * `price.request {text, mode}`: `text` must be a string and `mode`
      `"auto"` (default) or `"trade"`, else `bad_request`. The check runs in
      its own task under the gateway's task supervisor, so the connection
      keeps serving other requests and health pushes, and replies can come
      out of request order (matched by id). The task parses the text
      (`not_an_item` for anything else, PC-7) and prices it.
    * While a trade request of the check waits behind a rate limit, the trade
      client sends `{Quicksilver.Integrations, :trade_queued, info}` to this
      connection (`:notify`); each becomes a `price.pending` echoing the
      request id, `{reason: "rate_limited", wait_s, position, league, item}`,
      **at most one per second per check**: a notification inside the second
      is held (the newest wins) and sent when the second is up, unless the
      final reply comes first (it then drops it).
    * `price.cancel {request_id}`: each check of this connection with that id
      is cancelled:
        - not yet at its first trade request → it will never send one
          (`cancelled: true`);
        - in the trade queue → `cancel_trade/1` (true when the remaining
          requests were dropped).
      Cancelled checks get no further messages. Otherwise `cancelled: false`
      and the result still comes (PROTOCOL). Unknown or finished ids →
      `false`.
    * Connection closed: the socket kills its tasks, and the trade limiter
      drops a dead caller's queued requests. Each check also runs a small
      watcher that kills it if the connection process dies without
      `terminate/2` (e.g. killed), so a vanished client never spends rate
      limit.

  Nothing is retried (ADR-004).

  ## Cancel switch (race-free)

  Each check has an `:atomics` cell: 0 = preparing, 1 = trading (the check's
  last trade call), 3 = trading with another trade call to come (the strict
  and core searches of rare gear, PC-4), 2 = cancelled. `Pricing` calls
  `:before_trade` right before each trade call:

    * first call: 0 → 1 (phase `:final`) or 0 → 3 (phase `:more`);
    * later calls of the strict → core → relaxed ladder: 3 → 3 (`:more`,
      the core search) or 3 → 1 (`:final`, the check's last call).

  Each move fails if the cell is 2, and the check then stops. `price.cancel`:

    * 0 → 2: cancelled before any trade request (`cancelled: true`);
    * 3 → 2: no further call will be made; `cancel_trade/1` also drops the
      current search if it is still queued (`cancelled: true`);
    * at 1: handed to `cancel_trade/1`, whose answer is the reply.

  Every move is a compare-and-swap, so exactly one side wins each race: a
  check is never told "cancelled" and then sends a request.

  ## Per-connection state (`conn.assigns.price_checks`)

  `%{ref => %{id, flag, info, last_pending_ms, held, timer}}`, keyed by the
  check's trade ref `{connection pid, request id, unique integer}` (unique
  even if a client reuses an id). `info` is `%{league, item}` once the check
  reaches the trade API; `held` is the newest unsent queue notification.
  """

  @behaviour Quicksilver.Gateway.Handler

  require Logger

  alias Quicksilver.Gateway.Connection
  alias Quicksilver.Items.{Item, Parser}
  alias Quicksilver.Pricing

  @modes ["auto", "trade"]
  @pending_interval_ms 1_000

  # Cancel switch states (moduledoc).
  @preparing 0
  @trading 1
  @cancelled 2
  @more 3

  # --- Requests --------------------------------------------------------------------

  @impl true
  def handle_message("price.request", %{"text" => text} = payload, conn) when is_binary(text) do
    case Map.get(payload, "mode", "auto") do
      mode when mode in @modes -> start(text, mode, conn)
      _ -> {:error, :bad_request, ~s(price.request "mode" must be "auto" or "trade".), conn}
    end
  end

  def handle_message("price.request", _payload, conn),
    do: {:error, :bad_request, ~s(price.request needs a string "text".), conn}

  def handle_message("price.cancel", %{"request_id" => id}, conn) when is_binary(id) do
    {cancelled, conn} =
      conn
      |> checks()
      |> Enum.filter(fn {_ref, c} -> c.id == id end)
      |> Enum.reduce({false, conn}, fn {ref, check}, {any, conn} ->
        if cancel(ref, check, conn), do: {true, drop(conn, ref)}, else: {any, conn}
      end)

    {:reply, "price.cancelled", %{request_id: id, cancelled: cancelled}, conn}
  end

  def handle_message("price.cancel", _payload, conn),
    do: {:error, :bad_request, ~s(price.cancel needs a string "request_id".), conn}

  defp start(text, mode, conn) do
    socket = self()
    id = conn.request_id
    ref = {socket, id, System.unique_integer([:positive])}
    flag = :atomics.new(1, signed: false)
    source = conn.opts.pricing_source
    timeout = conn.opts.upstream_timeout_ms

    job = fn ->
      watch(socket)
      {ref, run(text, mode, ref, flag, socket, source, timeout)}
    end

    check = %{id: id, flag: flag, info: nil, last_pending_ms: nil, held: nil, timer: nil}
    {:async, job, put_checks(conn, Map.put(checks(conn), ref, check))}
  end

  # Runs in the task.
  defp run(text, mode, ref, flag, socket, source, timeout) do
    case Parser.parse(text) do
      {:error, :not_an_item} ->
        {:ok, Pricing.not_an_item()}

      {:ok, item} ->
        summary = Item.summary(item)

        before_trade = fn league, phase ->
          to = if phase == :more, do: @more, else: @trading

          case :atomics.compare_exchange(flag, 1, @preparing, to) do
            :ok ->
              send(socket, {__MODULE__, :trading, ref, %{league: league, item: summary}})
              :ok

            # A later call of the strict → core → relaxed ladder: 3 → 3
            # (more to come) or 3 → 1 (its last call).
            @more ->
              if :atomics.compare_exchange(flag, 1, @more, to) == :ok,
                do: :ok,
                else: :cancelled

            _cancelled ->
              :cancelled
          end
        end

        Pricing.price(item, mode,
          source: source,
          ref: ref,
          notify: socket,
          before_trade: before_trade,
          timeout: timeout
        )
    end
  rescue
    exception ->
      Logger.error(
        "gateway: price check crashed: " <> Exception.format(:error, exception, __STACKTRACE__)
      )

      {:error, :internal, "Something went wrong in the backend."}
  catch
    :exit, reason ->
      Logger.error("gateway: price check exited: #{inspect(reason)}")
      {:error, :internal, "Something went wrong in the backend."}
  end

  # Kills the calling task if the connection process dies (also when it is
  # killed and terminate/2 never runs); ends with the task otherwise.
  defp watch(socket) do
    task = self()

    spawn(fn ->
      s = Process.monitor(socket)
      t = Process.monitor(task)

      receive do
        {:DOWN, ^s, :process, _, _} -> Process.exit(task, :kill)
        {:DOWN, ^t, :process, _, _} -> :ok
      end
    end)
  end

  defp cancel(ref, check, conn) do
    case :atomics.compare_exchange(check.flag, 1, @preparing, @cancelled) do
      :ok ->
        true

      @more ->
        case :atomics.compare_exchange(check.flag, 1, @more, @cancelled) do
          :ok ->
            # No further trade call; drop the first search if still queued.
            _ = cancel_trade(ref, conn)
            true

          # It just moved on to its last call.
          _ ->
            cancel(ref, check, conn)
        end

      @cancelled ->
        false

      @trading ->
        cancel_trade(ref, conn)
    end
  end

  defp cancel_trade(ref, conn) do
    {module, arg} = conn.opts.pricing_source

    try do
      module.cancel_trade(arg, ref)
    catch
      :exit, reason ->
        Logger.warning("gateway: price.cancel: trade client unavailable: #{inspect(reason)}")
        false
    end
  end

  # --- Task results ------------------------------------------------------------------

  @impl true
  def handle_async("price.request", {:ok, {ref, outcome}}, conn) do
    case Map.fetch(checks(conn), ref) do
      # Cancelled meanwhile: nothing more for this id.
      :error ->
        {:noreply, conn}

      {:ok, _check} ->
        conn = drop(conn, ref)

        case outcome do
          {:ok, payload} ->
            {:reply, "price.result", payload, conn}

          {:error, code, message} ->
            {:error, code, message, conn}

          :cancelled ->
            Logger.error("gateway: price check cancelled without a price.cancel")
            {:error, :internal, "Something went wrong in the backend.", conn}
        end
    end
  end

  def handle_async("price.request", {:exit, reason}, conn) do
    id = conn.request_id

    case Enum.find(checks(conn), fn {_ref, c} -> c.id == id end) do
      nil ->
        {:noreply, conn}

      {ref, _} ->
        Logger.error("gateway: price check task died: #{inspect(reason)}")
        {:error, :internal, "Something went wrong in the backend.", drop(conn, ref)}
    end
  end

  # --- Process messages ----------------------------------------------------------------

  @impl true
  def handle_info({Quicksilver.Integrations, :trade_queued, %{ref: ref} = info}, conn) do
    case Map.fetch(checks(conn), ref) do
      :error -> {:ok, conn}
      {:ok, check} -> pending(ref, %{check | held: info}, conn)
    end
  end

  def handle_info({__MODULE__, :trading, ref, info}, conn) do
    case Map.fetch(checks(conn), ref) do
      :error -> {:ok, conn}
      {:ok, check} -> pending(ref, %{check | info: info}, conn)
    end
  end

  def handle_info({__MODULE__, :flush, ref, _}, conn) do
    case Map.fetch(checks(conn), ref) do
      :error -> {:ok, conn}
      {:ok, check} -> pending(ref, %{check | timer: nil}, conn)
    end
  end

  def handle_info(_message, conn), do: {:ok, conn}

  # Sends the held notification as price.pending if allowed now; otherwise
  # keeps it and makes sure a flush timer is set.
  defp pending(ref, check, conn) do
    now = System.monotonic_time(:millisecond)

    cond do
      check.held == nil or check.info == nil ->
        {:ok, put_check(conn, ref, check)}

      check.last_pending_ms == nil or now - check.last_pending_ms >= @pending_interval_ms ->
        frame = {:reply_to, check.id, "price.pending", pending_payload(check)}
        check = %{check | held: nil, last_pending_ms: now}
        {:frames, [frame], put_check(conn, ref, check)}

      check.timer != nil ->
        {:ok, put_check(conn, ref, check)}

      true ->
        delay = check.last_pending_ms + @pending_interval_ms - now
        timer = Process.send_after(self(), {__MODULE__, :flush, ref, nil}, delay)
        {:ok, put_check(conn, ref, %{check | timer: timer})}
    end
  end

  defp pending_payload(%{held: held, info: info}) do
    %{
      reason: "rate_limited",
      wait_s: held[:wait_s],
      position: held[:position],
      league: info.league,
      item: info.item
    }
  end

  # --- State ----------------------------------------------------------------------------

  defp checks(%Connection{assigns: a}), do: Map.get(a, :price_checks, %{})

  defp put_checks(conn, checks),
    do: %{conn | assigns: Map.put(conn.assigns, :price_checks, checks)}

  defp put_check(conn, ref, check), do: put_checks(conn, Map.put(checks(conn), ref, check))

  defp drop(conn, ref) do
    {check, rest} = Map.pop(checks(conn), ref)
    if check && check.timer, do: Process.cancel_timer(check.timer)
    put_checks(conn, rest)
  end
end
