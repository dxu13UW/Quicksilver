defmodule Quicksilver.Integrations.RateLimiter do
  @moduledoc """
  Header-driven request limiter for every external host (DATA_SOURCES.md
  "Client behaviour"). Limits are **learned from response headers**; there are
  no hard-coded rate numbers anywhere.

  ## Buckets and policies

  Callers name a **bucket** (an endpoint family such as `:trade_leagues` or
  `:poe_ninja`). Once a response carries `x-rate-limit-policy`, the bucket is
  mapped to that policy, and the hit history and restrictions are kept **per
  policy**, so two buckets that turn out to share a GGG policy also share its
  budget.

  * **No policy seen yet** (cold start, or a host that never sends the headers,
    like poe.ninja and the trade `data/*` endpoints): one request in flight per
    bucket.
  * **Policy known:** before each request every tier of every rule is checked.
    A request is sent only if it keeps the hits in each tier's window at or
    below `max`; otherwise it **waits in a FIFO queue** until the oldest
    relevant hit leaves the window (plus a small safety margin for clock and
    network skew). Requests are never dropped.
  * **Every response** updates the tiers and resyncs our hit history from the
    `-State` header (if the server counts more hits than we do, we add the
    difference as hits at "now", which is conservative).
  * **Active restriction or 429:** the whole policy pauses until the restriction
    ends. On 429 the pause is `max(Retry-After, active restriction)`; a 429
    without either (e.g. a CDN in front of poe.ninja) pauses the bucket for
    `:fallback_429_pause_s` (default 60 s). That is a back-off, not a rate.

  ## API

      {:ok, ticket} = RateLimiter.acquire(limiter, :trade_leagues)   # blocks while queued
      # ... send the request ...
      RateLimiter.release(limiter, ticket, {:response, status, headers})  # or :error

  `Quicksilver.Integrations.HTTP.get_json/2` does this for you. If the caller
  dies while holding a ticket, the slot is released automatically (monitor).

  ## Observable queue, waiting limits and cancellation (trade API, PC-6)

  `acquire/3` takes options:

    * `:on_queued` - `fun(info)`, called **in the limiter process** (keep it to
      a `send/2`) when the request has to wait, and again whenever its queue
      position changes or its estimated send time moves by 1 s or more, at
      most once per second. `info` is
      `%{position: pos_integer(), wait_ms: non_neg_integer() | nil,
      policy: String.t() | nil, restricted_until: DateTime.t() | nil}`.
      `wait_ms` is nil when it can't be estimated (no policy learned yet and
      another request in flight). Estimates replay the learned tiers over the
      queue ahead, so they assume no other client shares our IP.
    * `:max_wait_ms` - if the request's estimated send time is (or later
      becomes, e.g. after a 429) more than this after it was queued, it is
      removed and `acquire` returns `{:error, {:wait_too_long, until}}`
      (`until`: estimated `DateTime` the request could have been sent, or nil).
      Default: wait as long as needed.
    * `:check` - any term naming a user action (a price check) that may make
      several requests; see `open_check/2` and `cancel/2`.
    * `:final` - true on the last request of a check (default false).

  **Checks.** `open_check(limiter, check)` registers a check for the calling
  process (dropped automatically if it exits); `close_check/2` ends it.
  `cancel(limiter, check)` returns:

    * `true` - a queued request of the check was removed (its `acquire`
      returns `{:error, :cancelled}`), or the check has a later request still
      to come, which will now get `{:error, :cancelled}` without being sent;
    * `false` - the check is unknown or closed, or its final request was
      already sent.

  ## Health

  With `health_sources: [{bucket, health_source}]` (keyword list or map), the
  limiter reports `rate_limit: %{policy, queued, restricted_until}` to
  `Quicksilver.Health` for buckets whose policy is known, whenever it changes.
  When several buckets feed one source (trade search and fetch both feed
  `trade_api`), the one reported is the most restricted, then the one with
  the longest queue, then the first listed.

  ## Options

  `:name`, `:clock` (0-arity fun returning monotonic ms; tests inject one),
  `:margin_ms` (default 500), `:fallback_429_pause_s` (default 60),
  `:health` (server, default `Quicksilver.Health`), `:health_sources`.
  """

  use GenServer
  require Logger

  alias Quicksilver.Integrations.RateLimiter.Headers

  @type bucket :: atom() | String.t()
  @type outcome :: {:response, non_neg_integer(), [{String.t(), String.t()}]} | :error

  # --- Public API -------------------------------------------------------------

  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, if(name, do: [name: name], else: []))
  end

  @doc """
  Waits for a slot in `bucket` (as long as needed, unless `:max_wait_ms` is
  given). Returns a ticket for `release/3`. Options: see the moduledoc.
  """
  @spec acquire(GenServer.server(), bucket(), keyword()) ::
          {:ok, reference()}
          | {:error, :cancelled}
          | {:error, {:wait_too_long, DateTime.t() | nil}}
  def acquire(server \\ __MODULE__, bucket, opts \\ []),
    do: GenServer.call(server, {:acquire, bucket, opts}, :infinity)

  @doc "Registers `check` for the calling process. See the moduledoc."
  @spec open_check(GenServer.server(), term()) :: :ok
  def open_check(server \\ __MODULE__, check), do: GenServer.call(server, {:open_check, check})

  @doc "Ends `check`. Idempotent."
  @spec close_check(GenServer.server(), term()) :: :ok
  def close_check(server \\ __MODULE__, check), do: GenServer.call(server, {:close_check, check})

  @doc "Drops what is left of `check` before it is sent. See the moduledoc."
  @spec cancel(GenServer.server(), term()) :: boolean()
  def cancel(server \\ __MODULE__, check), do: GenServer.call(server, {:cancel, check})

  @doc "Returns the slot and feeds the response headers back. Never blocks."
  @spec release(GenServer.server(), reference(), outcome()) :: :ok
  def release(server \\ __MODULE__, ticket, outcome),
    do: GenServer.cast(server, {:release, ticket, outcome})

  @doc """
  Current state of `bucket`: `%{policy: String.t() | nil, queued: n, in_flight: n,
  restricted_until: DateTime.t() | nil, wait_ms: n | nil}`. `wait_ms` is the
  estimated wait for a request queued now (0 if it would be sent at once, nil
  if unknown).
  """
  @spec status(GenServer.server(), bucket()) :: map()
  def status(server \\ __MODULE__, bucket), do: GenServer.call(server, {:status, bucket})

  @doc "Re-evaluates queues now (tests call this after advancing an injected clock)."
  @spec tick(GenServer.server()) :: :ok
  def tick(server \\ __MODULE__), do: GenServer.call(server, :tick)

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    {:ok,
     %{
       clock: Keyword.get(opts, :clock, fn -> System.monotonic_time(:millisecond) end),
       margin_ms: Keyword.get(opts, :margin_ms, 500),
       fallback_429_ms: Keyword.get(opts, :fallback_429_pause_s, 60) * 1000,
       health: Keyword.get(opts, :health, Quicksilver.Health),
       health_sources: Enum.to_list(Keyword.get(opts, :health_sources, [])),
       buckets: %{},
       checks: %{},
       policies: %{},
       tickets: %{},
       timer: nil,
       reported: %{}
     }}
  end

  @impl true
  def handle_call({:acquire, bucket, opts}, from, state) do
    check = Keyword.get(opts, :check)

    if check != nil and match?(%{cancelled: true}, state.checks[check]) do
      {:reply, {:error, :cancelled}, state}
    else
      now = state.clock.()

      entry = %{
        from: from,
        check: check,
        final: Keyword.get(opts, :final, false),
        on_queued: Keyword.get(opts, :on_queued),
        deadline:
          case Keyword.get(opts, :max_wait_ms) do
            ms when is_integer(ms) and ms >= 0 -> now + ms
            _ -> nil
          end,
        notified: nil
      }

      state = update_bucket(state, bucket, fn b -> %{b | queue: :queue.in(entry, b.queue)} end)
      {:noreply, process(state)}
    end
  end

  def handle_call({:open_check, check}, {pid, _}, state) do
    case state.checks[check] do
      nil ->
        mon = Process.monitor(pid)
        {:reply, :ok, put_in(state.checks[check], %{mon: mon, cancelled: false, done: false})}

      _ ->
        {:reply, :ok, state}
    end
  end

  def handle_call({:close_check, check}, _from, state) do
    case Map.pop(state.checks, check) do
      {nil, _} ->
        {:reply, :ok, state}

      {%{mon: mon}, checks} ->
        Process.demonitor(mon, [:flush])
        {:reply, :ok, %{state | checks: checks}}
    end
  end

  def handle_call({:cancel, check}, _from, state) do
    case state.checks[check] do
      nil ->
        {:reply, false, state}

      %{done: true} ->
        {:reply, false, state}

      c ->
        {state, removed} = remove_queued(state, &(&1.check == check), {:error, :cancelled})

        final_in_flight? =
          Enum.any?(state.tickets, fn {_ref, t} -> t.check == check and t.final end)

        cond do
          removed > 0 ->
            state = put_in(state.checks[check], %{c | cancelled: true})
            {:reply, true, process(state)}

          final_in_flight? ->
            {:reply, false, state}

          true ->
            {:reply, true, put_in(state.checks[check], %{c | cancelled: true})}
        end
    end
  end

  def handle_call({:status, bucket}, _from, state) do
    b = bucket(state, bucket)
    now = state.clock.()

    wait_ms =
      case state |> estimate(b, :queue.len(b.queue) + 1, now) |> List.last() do
        nil -> nil
        t -> max(t - now, 0)
      end

    {:reply,
     %{
       policy: b.policy,
       queued: :queue.len(b.queue),
       in_flight: b.in_flight,
       restricted_until: to_datetime(restricted_until(state, b), now),
       wait_ms: wait_ms
     }, state}
  end

  def handle_call(:tick, _from, state), do: {:reply, :ok, process(state)}

  @impl true
  def handle_cast({:release, ticket, outcome}, state) do
    case Map.pop(state.tickets, ticket) do
      {nil, _} ->
        {:noreply, state}

      {%{bucket: bucket, mon: mon} = t, tickets} ->
        Process.demonitor(mon, [:flush])
        state = mark_done(%{state | tickets: tickets}, t)
        state = update_bucket(state, bucket, &%{&1 | in_flight: max(&1.in_flight - 1, 0)})
        {:noreply, state |> learn(bucket, outcome) |> process()}
    end
  end

  @impl true
  def handle_info(:wake, state), do: {:noreply, process(%{state | timer: nil})}

  def handle_info({:DOWN, mon, :process, _pid, _}, state) do
    case Enum.find(state.tickets, fn {_ref, t} -> t.mon == mon end) do
      nil ->
        {:noreply, check_down(state, mon)}

      {ticket, %{bucket: bucket}} ->
        state = %{state | tickets: Map.delete(state.tickets, ticket)}
        state = update_bucket(state, bucket, &%{&1 | in_flight: max(&1.in_flight - 1, 0)})
        {:noreply, process(state)}
    end
  end

  # A check's owner exited: forget the check and drop its queued requests.
  defp check_down(state, mon) do
    case Enum.find(state.checks, fn {_c, c} -> c.mon == mon end) do
      nil ->
        state

      {check, _} ->
        state = %{state | checks: Map.delete(state.checks, check)}
        {state, removed} = remove_queued(state, &(&1.check == check), {:error, :cancelled})
        if removed > 0, do: process(state), else: state
    end
  end

  defp mark_done(state, %{check: check, final: true}) when check != nil do
    case state.checks[check] do
      nil -> state
      c -> put_in(state.checks[check], %{c | done: true})
    end
  end

  defp mark_done(state, _ticket), do: state

  # Removes queued entries matching `pred` from every bucket, replying `reply`.
  defp remove_queued(state, pred, reply) do
    Enum.reduce(Map.keys(state.buckets), {state, 0}, fn bucket, {state, n} ->
      b = bucket(state, bucket)
      {drop, keep} = b.queue |> :queue.to_list() |> Enum.split_with(pred)
      Enum.each(drop, &GenServer.reply(&1.from, reply))
      state = update_bucket(state, bucket, &%{&1 | queue: :queue.from_list(keep)})
      {state, n + length(drop)}
    end)
  end

  # --- Learning from responses ------------------------------------------------

  defp learn(state, _bucket, :error), do: state

  defp learn(state, bucket, {:response, status, headers}) do
    now = state.clock.()
    parsed = Headers.parse(headers)

    state =
      case parsed do
        nil -> state
        %{policy: name, rules: rules} -> apply_policy(state, bucket, name, rules, now)
      end

    if status == 429, do: apply_429(state, bucket, parsed, headers, now), else: state
  end

  defp apply_policy(state, bucket, name, rules, now) do
    old = Map.get(state.policies, name, %{tiers: [], hits: [], restricted_until: nil})

    tiers =
      for r <- rules, t <- r.tiers, do: {t.max, t.period_s * 1000}

    # Tiers can change at any time (GGG: limits are dynamic). Keep enough
    # history for the longest window.
    hits = prune(old.hits, now, max_period(tiers))

    hits =
      Enum.reduce(rules, hits, fn r, hits ->
        Enum.reduce(r.state, hits, fn s, hits ->
          ours = count_since(hits, now - s.period_s * 1000)
          if s.current > ours, do: List.duplicate(now, s.current - ours) ++ hits, else: hits
        end)
      end)

    active_ms =
      for(r <- rules, s <- r.state, do: s.active_s * 1000) |> Enum.max(fn -> 0 end)

    restricted_until =
      if active_ms > 0,
        do: max_or(old.restricted_until, now + active_ms),
        else: old.restricted_until

    if active_ms > 0,
      do: Logger.warning("rate limit: policy #{name} is restricted for #{div(active_ms, 1000)} s")

    policy = %{tiers: tiers, hits: hits, restricted_until: restricted_until}
    state = put_in(state.policies[name], policy)
    update_bucket(state, bucket, &%{&1 | policy: name})
  end

  defp apply_429(state, bucket, parsed, headers, now) do
    retry_ms = (Headers.retry_after_s(headers) || 0) * 1000

    active_ms =
      case parsed do
        nil ->
          0

        %{rules: rules} ->
          for(r <- rules, s <- r.state, do: s.active_s * 1000) |> Enum.max(fn -> 0 end)
      end

    pause_ms =
      case max(retry_ms, active_ms) do
        0 -> state.fallback_429_ms
        ms -> ms
      end

    Logger.warning("rate limit: HTTP 429 on #{inspect(bucket)}; pausing #{div(pause_ms, 1000)} s")
    until = now + pause_ms

    case bucket(state, bucket).policy do
      nil ->
        update_bucket(
          state,
          bucket,
          &%{&1 | restricted_until: max_or(&1.restricted_until, until)}
        )

      name ->
        update_in(
          state.policies[name],
          &%{&1 | restricted_until: max_or(&1.restricted_until, until)}
        )
    end
  end

  # --- Dispatch ---------------------------------------------------------------

  defp process(state) do
    now = state.clock.()

    {state, wakes} =
      Enum.reduce(Map.keys(state.buckets), {state, []}, fn bucket, {state, wakes} ->
        {state, wake} = drain(state, bucket, now)
        {state, review_wakes} = review(state, bucket, now)
        wakes = review_wakes ++ wakes
        {state, if(wake, do: [wake | wakes], else: wakes)}
      end)

    state |> schedule(wakes, now) |> report_health(now)
  end

  # For requests still queued after draining: drop those past their
  # `:max_wait_ms`, then send queue notifications. Returns wake-up times for
  # throttled notifications.
  defp review(state, bucket, now) do
    b = bucket(state, bucket)

    if :queue.is_empty(b.queue) do
      {state, []}
    else
      entries = :queue.to_list(b.queue)
      etas = estimate(state, b, length(entries), now)

      {late, keep} =
        entries
        |> Enum.zip(etas)
        |> Enum.split_with(fn {e, eta} ->
          e.deadline != nil and eta != nil and eta > e.deadline
        end)

      Enum.each(late, fn {e, eta} ->
        GenServer.reply(e.from, {:error, {:wait_too_long, to_datetime(eta, now)}})
      end)

      keep = Enum.map(keep, &elem(&1, 0))
      etas = if late == [], do: etas, else: estimate(state, b, length(keep), now)
      until = to_datetime(restricted_until(state, b), now)

      {keep, wakes} =
        keep
        |> Enum.zip(etas)
        |> Enum.with_index(1)
        |> Enum.map_reduce([], fn {{e, eta}, pos}, wakes ->
          notify(e, pos, eta, b.policy, until, now, wakes)
        end)

      {update_bucket(state, bucket, &%{&1 | queue: :queue.from_list(keep)}), wakes}
    end
  end

  defp notify(%{on_queued: nil} = e, _pos, _eta, _policy, _until, _now, wakes), do: {e, wakes}

  defp notify(e, pos, eta, policy, until, now, wakes) do
    changed? =
      case e.notified do
        nil -> true
        n -> n.position != pos or eta_moved?(n.eta, eta)
      end

    cond do
      not changed? ->
        {e, wakes}

      e.notified != nil and now - e.notified.at < 1000 ->
        {e, [e.notified.at + 1000 | wakes]}

      true ->
        info = %{
          position: pos,
          wait_ms: eta && max(eta - now, 0),
          policy: policy,
          restricted_until: until
        }

        try do
          e.on_queued.(info)
        catch
          kind, reason ->
            Logger.warning("rate limit: on_queued callback failed: #{inspect({kind, reason})}")
        end

        {%{e | notified: %{position: pos, eta: eta, at: now}}, wakes}
    end
  end

  defp eta_moved?(nil, nil), do: false
  defp eta_moved?(a, b) when is_integer(a) and is_integer(b), do: abs(a - b) >= 1000
  defp eta_moved?(_, _), do: true

  # Estimated send times (monotonic ms) for the first `n` requests queued in
  # `b`, replaying the learned tiers. nil = unknown.
  defp estimate(state, b, n, now) do
    start = max(restricted_until(state, b) || now, now)

    case b.policy && state.policies[b.policy] do
      nil ->
        # One request in flight until a policy is known.
        head = if b.in_flight == 0, do: start, else: nil
        Enum.take([head | List.duplicate(nil, max(n - 1, 0))], n)

      policy ->
        {etas, _} =
          Enum.map_reduce(1..n//1, {start, policy.hits}, fn _, {t, hits} ->
            eta = next_slot(policy.tiers, hits, t, state.margin_ms)
            {eta, {eta, [eta | hits]}}
          end)

        etas
    end
  end

  defp next_slot(tiers, hits, t, margin) do
    case check_tiers(%{tiers: tiers, hits: hits}, t, margin) do
      :ok -> t
      {:wait_until, t2} -> next_slot(tiers, hits, max(t2, t + 1), margin)
    end
  end

  # Grants queued requests in `bucket` while allowed. Returns the time to wake
  # up at if the queue is blocked on time (nil if empty or blocked on in-flight).
  defp drain(state, bucket, now) do
    b = bucket(state, bucket)

    case :queue.out(b.queue) do
      {:empty, _} ->
        {state, nil}

      {{:value, entry}, rest} ->
        case check(state, b, now) do
          :ok ->
            state = grant(state, bucket, entry, rest, now)
            drain(state, bucket, now)

          :busy ->
            {state, nil}

          {:wait_until, t} ->
            {state, t}
        end
    end
  end

  defp check(state, b, now) do
    case restricted_until(state, b) do
      t when is_integer(t) and t > now ->
        {:wait_until, t}

      _ ->
        case b.policy && state.policies[b.policy] do
          nil -> if b.in_flight == 0, do: :ok, else: :busy
          policy -> check_tiers(policy, now, state.margin_ms)
        end
    end
  end

  defp check_tiers(%{tiers: tiers, hits: hits}, now, margin) do
    waits =
      for {max, period} <- tiers,
          in_window = Enum.take_while(hits, &(&1 > now - period)),
          length(in_window) >= max do
        # hits are newest first; after the hit at index max-1 leaves the window,
        # one more request fits.
        Enum.at(in_window, max - 1) + period + margin
      end

    case waits do
      [] -> :ok
      _ -> {:wait_until, Enum.max(waits)}
    end
  end

  defp grant(state, bucket, %{from: {pid, _} = from} = entry, rest, now) do
    ticket = make_ref()
    mon = Process.monitor(pid)
    GenServer.reply(from, {:ok, ticket})

    t = %{bucket: bucket, mon: mon, check: entry.check, final: entry.final}
    state = %{state | tickets: Map.put(state.tickets, ticket, t)}
    state = update_bucket(state, bucket, &%{&1 | queue: rest, in_flight: &1.in_flight + 1})

    case bucket(state, bucket).policy do
      nil ->
        state

      name ->
        update_in(state.policies[name], fn p ->
          %{p | hits: [now | prune(p.hits, now, max_period(p.tiers))]}
        end)
    end
  end

  defp schedule(state, [], _now), do: cancel_timer(state)

  defp schedule(state, wakes, now) do
    state = cancel_timer(state)
    delay = max(Enum.min(wakes) - now, 1)
    %{state | timer: Process.send_after(self(), :wake, delay)}
  end

  defp cancel_timer(%{timer: nil} = state), do: state

  defp cancel_timer(%{timer: t} = state) do
    Process.cancel_timer(t)
    %{state | timer: nil}
  end

  # --- Health -----------------------------------------------------------------

  defp report_health(state, now) do
    state.health_sources
    |> Enum.group_by(&elem(&1, 1), &elem(&1, 0))
    |> Enum.reduce(state, fn {source, buckets}, state ->
      candidates =
        buckets
        |> Enum.map(&bucket(state, &1))
        |> Enum.filter(& &1.policy)
        |> Enum.map(fn b ->
          until = restricted_until(state, b)
          until = if until && until > now, do: until, else: nil
          queued = :queue.len(b.queue)

          {{until || -1, queued},
           %{policy: b.policy, queued: queued, restricted_until: to_datetime(until, now)}}
        end)

      case candidates do
        [] ->
          state

        _ ->
          # max_by keeps the first of equal keys, i.e. the first listed bucket.
          {_, rl} = Enum.max_by(candidates, &elem(&1, 0))

          if Map.get(state.reported, source) == rl do
            state
          else
            Quicksilver.Health.report(state.health, source, rate_limit: rl)
            put_in(state.reported[source], rl)
          end
      end
    end)
  end

  # --- Helpers ----------------------------------------------------------------

  defp bucket(state, bucket),
    do:
      Map.get(state.buckets, bucket, %{
        policy: nil,
        queue: :queue.new(),
        in_flight: 0,
        restricted_until: nil
      })

  defp update_bucket(state, bucket, fun),
    do: put_in(state.buckets[bucket], fun.(bucket(state, bucket)))

  defp restricted_until(state, b) do
    policy_until = b.policy && get_in(state.policies, [b.policy, :restricted_until])
    max_or(b.restricted_until, policy_until)
  end

  defp to_datetime(nil, _now), do: nil
  defp to_datetime(t, now) when t <= now, do: nil
  defp to_datetime(t, now), do: DateTime.add(DateTime.utc_now(), t - now, :millisecond)

  defp prune(hits, now, period), do: Enum.take_while(hits, &(&1 > now - period))

  defp count_since(hits, since), do: Enum.count(hits, &(&1 > since))

  defp max_period([]), do: 0
  defp max_period(tiers), do: tiers |> Enum.map(&elem(&1, 1)) |> Enum.max()

  defp max_or(nil, b), do: b
  defp max_or(a, nil), do: a
  defp max_or(a, b), do: max(a, b)
end
