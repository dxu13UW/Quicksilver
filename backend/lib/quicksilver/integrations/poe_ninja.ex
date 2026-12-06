defmodule Quicksilver.Integrations.PoeNinja do
  @moduledoc """
  poe.ninja client (PLAN I1, extended for B4 pricing in Week 3): keeps the
  tracked overviews fresh for the current league and serves them from cache.

  ## What is tracked

  `:types` (default from `Quicksilver.Integrations.Config`, key
  `:poe_ninja_types`): a list of `{:exchange | :stash, type}` (an **eager**
  type) or `{:exchange | :stash, type, :on_demand}`. `{:exchange, "Currency"}`
  feeds `rates.update`. Before fetching a league, the index-state endpoint is
  consulted (cached 1 h) and leagues poe.ninja doesn't cover (e.g. Ruthless)
  are not requested at all.

  ## Refresh policy (DATA_SOURCES.md "Caching policy")

  * **Eager** types are fetched once a league is known and refetched when they
    expire, for the current league only.
  * **On-demand** types (default: `BaseType`, ~1 MB gzip / 8.7 MB JSON) are
    fetched the first time `items/3` asks for them, then kept fresh like the
    eager ones for as long as they are used. After `:idle_s` (7200 s) without
    a request they stop being refreshed, and their data is dropped once it
    expires.
  * **One request at a time**, `:request_gap_ms` (1000 ms) apart within a
    refresh cycle. The server picks each next request itself: a type a caller
    is waiting for goes first (no gap), then `Currency`, then list order.
    Each overview is stored, pushed and answered as soon as it arrives.
  * Freshness: `max-age - Age` from the response (`CacheControl.ttl_s/3`);
    fallback `:fallback_ttl_s` (1800 s) when the header is missing or
    `no-cache`; never below `:floor_ttl_s` (60 s). **Nothing is refetched
    early.**
  * On error the old data is served, flagged `stale: true`, for up to the
    response's `stale-if-error` (fallback `:stale_fallback_s`, 86,400 s).
    Retries back off from `:retry_base_s` (60 s), doubling, capped at
    `:retry_max_s` (1800 s), per type.
  * An overview with empty `lines` (poe.ninja's answer for a type it has no
    data for, e.g. `DjinnCoin` on 2026-11-23) is cached as an empty list with
    the normal TTL. It is not an error, except for `Currency` (no rates).
  * index-state: TTL `:index_ttl_s` (3600 s).
  * A league change keeps the other league's entries while they are fresh;
    switching back uses them. Expired entries of other leagues are dropped.

  ## Pushes

  On the `:rates` topic of `Quicksilver.Integrations.PubSub`, this server
  broadcasts `{Quicksilver.Integrations, :rates, rates}` (shape: `rates/2`)
  for the current league whenever:

  * the Currency overview is refreshed (success), or
  * the current league changes and cached rates exist for the new league (sent
    at once; a fetch follows if they are missing or expired).

  ## Health

  `poe_ninja`: `ok` (everything fresh), `degraded` (a refresh of any tracked
  type failed; its cached data, if any, is served as stale), `down` (no usable
  Currency data, or the league isn't covered by poe.ninja). Stays `idle` until
  a league is known and a fetch ran.
  """

  use GenServer
  require Logger

  alias Quicksilver.Health
  alias Quicksilver.Integrations.{CacheControl, Config, HTTP, Leagues, Parser, PubSub, Urls}

  @rates_key_type {:exchange, "Currency"}

  @defaults [
    fallback_ttl_s: 1800,
    floor_ttl_s: 60,
    stale_fallback_s: 86_400,
    index_ttl_s: 3600,
    retry_base_s: 60,
    retry_max_s: 1800,
    idle_s: 7200,
    request_gap_ms: 1000
  ]

  @default_items_timeout 5_000

  @type rates :: %{
          league: String.t(),
          source: String.t(),
          fetched_at: DateTime.t(),
          stale: boolean(),
          divine_chaos: float(),
          rates: [Parser.rate_row()]
        }

  @type tracked :: %{kind: :exchange | :stash, type: String.t(), refresh: :eager | :on_demand}

  # --- Public API -------------------------------------------------------------

  @doc """
  Options: `:name`, `:pubsub`, `:health`, `:leagues` (servers), `:task_sup`,
  `:http` (keyword for `HTTP.get_json/2`), `:auto_refresh`, `:types`, and the
  duration keys in the moduledoc.
  """
  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc """
  Cached currency rates, ready to become a `rates.update` payload:

      %{league: "Covens", source: "poe_ninja", fetched_at: ~U[...], stale: false,
        divine_chaos: 216.2,
        rates: [%{id: "divine", name: "Divine Orb", chaos: 216.2, divine: 1.0,
                  change_7d: 245.4, volume_chaos: 12321486.0, ...}, ...]}

  `fetched_at` is a `DateTime` (format it with `Quicksilver.Time.iso8601_ms/1`).
  Rows are sorted by `chaos`, descending; `change_7d` and `volume_chaos` may be
  nil. Rows also carry `category`, `details_id` and `listing_count` (nil),
  which aren't part of `rates.update`.

  Options: `:league` (default: the current league), `:timeout` (default
  15 000 ms). If nothing is cached for the current league yet, waits for the
  fetch in flight (or starts one, unless a failed attempt is backing off).

  **Cold start:** if no league has been chosen yet, the call first waits for
  `Leagues` to choose one (saved setting, list default, or the `Standard`
  fallback; it also nudges `Leagues` to fetch), then for that league's rates,
  all within `:timeout`.

  Errors: `:no_league` (the timeout passed and still no league was chosen),
  `:league_not_covered` (poe.ninja
  has no data for it), `:unavailable` (no usable cache and the fetch failed or
  timed out).
  """
  @spec rates(GenServer.server(), keyword()) ::
          {:ok, rates()} | {:error, :no_league | :league_not_covered | :unavailable}
  def rates(server \\ __MODULE__, opts \\ []) do
    GenServer.call(
      server,
      {:rates, Keyword.get(opts, :league)},
      Keyword.get(opts, :timeout, 15_000)
    )
  catch
    # The late reply (if any) is dropped by the call's alias. Tell apart "still
    # no league" from "league known but no data in time".
    :exit, {:timeout, _} ->
      if GenServer.call(server, :league) == nil,
        do: {:error, :no_league},
        else: {:error, :unavailable}
  end

  @doc """
  Cached lines of a tracked overview type (see `Quicksilver.Integrations`
  for the type list and the line fields):

      %{league: "Covens", type: "UniqueAccessory", kind: :stash,
        source: "poe_ninja", fetched_at: ~U[...], stale: false,
        divine_chaos: 216.2, items: [line, ...]}

  `divine_chaos` is the league's rate from the Currency overview (the one
  `rates.update` uses), or nil when no rates are cached.

  Options:

    * `:league` - default: the current league.
    * `:name`, `:base_type` - keep only lines whose `name` / `base_type` equal
      these (exact match). Cheaper than filtering the full list yourself:
      `SkillGem` has ~7,400 lines, `BaseType` ~18,700.
    * `:timeout` - when nothing usable is cached for the current league but a
      fetch can be made (first start, first use of an on-demand type), wait
      up to this many ms for it (default 5 000). `0` never waits. Once the
      cache is warm this call never waits for the network.

  Errors: `:not_tracked`, `:no_league`, `:league_not_covered`, `:unavailable`.
  """
  @spec items(GenServer.server(), String.t(), keyword()) :: {:ok, map()} | {:error, atom()}
  def items(server \\ __MODULE__, type, opts \\ []) do
    timeout = Keyword.get(opts, :timeout, @default_items_timeout)
    filters = Keyword.take(opts, [:name, :base_type])
    request = {:items, type, Keyword.get(opts, :league), filters, timeout}
    GenServer.call(server, request, timeout + 5_000)
  end

  @doc """
  Icon sources from the cached `Currency` overview of `league` (default: the
  current league): `[%{id, name, url}]`, Chaos Orb first (from `core.items`),
  see `Quicksilver.Integrations.Parser.exchange_images/1`. Answers from cache
  only; never waits for the network. Used by `Quicksilver.Integrations.Icons`.
  """
  @spec currency_images(GenServer.server(), String.t() | nil) ::
          {:ok, [Parser.image_source()]}
          | {:error, :no_league | :league_not_covered | :unavailable}
  def currency_images(server \\ __MODULE__, league \\ nil),
    do: GenServer.call(server, {:currency_images, league})

  @doc "The tracked overview types, in fetch-priority order."
  @spec types(GenServer.server()) :: [tracked()]
  def types(server \\ __MODULE__), do: GenServer.call(server, :types)

  @doc "Starts a refresh now for anything missing or expired (no early refetch). Async."
  @spec refresh(GenServer.server()) :: :ok
  def refresh(server \\ __MODULE__), do: GenServer.cast(server, :refresh)

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)
    pubsub = Keyword.get(opts, :pubsub, PubSub)
    PubSub.subscribe(pubsub, :league)

    raw_types = Keyword.get_lazy(opts, :types, fn -> Config.get(:poe_ninja_types) end)

    state = %{
      pubsub: pubsub,
      health: Keyword.get(opts, :health, Health),
      task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
      http: Keyword.get(opts, :http, []),
      auto_refresh: Keyword.get_lazy(opts, :auto_refresh, fn -> Config.get(:auto_refresh) end),
      types: Enum.map(raw_types, fn t -> {elem(t, 0), elem(t, 1)} end),
      on_demand: MapSet.new(for {_kind, type, :on_demand} <- raw_types, do: type),
      # on-demand type => monotonic ms of its last items/3 request
      last_used: %{},
      # Durations as given; converted where used.
      cfg: Map.new(Keyword.take(opts, Keyword.keys(@defaults))),
      leagues: Keyword.get(opts, :leagues, Leagues),
      # Subscribed to :league above, so no change can slip between these two.
      league: Leagues.current(Keyword.get(opts, :leagues, Leagues)),
      # rates/2 callers waiting for the first league (cold start).
      league_waiters: [],
      entries: %{},
      failures: %{},
      index: nil,
      cycle: nil,
      # rates/2 callers waiting for a fetch: [{from, league}]
      waiters: [],
      # items/3 callers waiting for a fetch: [%{from, key, filters, tag}]
      item_waiters: [],
      timer: nil
    }

    {:ok, state, {:continue, :start}}
  end

  @impl true
  def handle_continue(:start, state) do
    {:noreply, if(state.auto_refresh, do: maybe_cycle(state), else: state)}
  end

  @impl true
  # Cold start: no league chosen yet. Wait for Leagues to pick one (saved
  # setting, list default or Standard fallback; it broadcasts :league_changed),
  # and nudge it to fetch the list in case nothing else has. The caller's
  # timeout bounds the wait (PROTOCOL rates.subscribe).
  def handle_call({:rates, nil}, from, %{league: nil} = state) do
    Leagues.refresh(state.leagues)
    {:noreply, %{state | league_waiters: [from | state.league_waiters]}}
  end

  def handle_call({:rates, league}, from, state),
    do: {:noreply, serve_rates(state, from, league || state.league)}

  def handle_call(:league, _from, state), do: {:reply, state.league, state}

  def handle_call({:currency_images, league}, _from, state) do
    league = league || state.league
    {kind, type} = @rates_key_type

    reply =
      cond do
        league == nil ->
          {:error, :no_league}

        entry = valid_entry(state, {league, kind, type}) ->
          {:ok, Map.get(entry.data, :images, [])}

        true ->
          {:error, missing_reason(state, league)}
      end

    {:reply, reply, state}
  end

  def handle_call(:types, _from, state) do
    reply =
      for {kind, type} <- state.types do
        %{
          kind: kind,
          type: type,
          refresh: if(type in state.on_demand, do: :on_demand, else: :eager)
        }
      end

    {:reply, reply, state}
  end

  def handle_call({:items, type, league, filters, timeout}, from, state) do
    league = league || state.league

    case Enum.find(state.types, fn {_kind, t} -> t == type end) do
      nil ->
        {:reply, {:error, :not_tracked}, state}

      _ when league == nil ->
        {:reply, {:error, :no_league}, state}

      {kind, _} ->
        serve_items(state, from, {league, kind, type}, filters, timeout)
    end
  end

  # One step of a refresh cycle, asked for by the cycle's task: store the
  # previous result, then say what to fetch next.
  def handle_call({:cycle_step, token, prev}, _from, %{cycle: %{token: token}} = state) do
    state = apply_step(state, prev)
    {reply, state} = next_step(state)
    {:reply, reply, state}
  end

  def handle_call({:cycle_step, _token, _prev}, _from, state), do: {:reply, :done, state}

  @impl true
  def handle_cast(:refresh, %{cycle: %{} = cycle} = state),
    do: {:noreply, %{state | cycle: %{cycle | rerun: true}}}

  def handle_cast(:refresh, state), do: {:noreply, maybe_cycle(state)}

  @impl true
  def handle_info(:refresh, state), do: {:noreply, maybe_cycle(%{state | timer: nil})}

  def handle_info({:items_timeout, tag}, state) do
    case Enum.split_with(state.item_waiters, &(&1.tag == tag)) do
      {[w], rest} ->
        GenServer.reply(w.from, lookup_items(state, w.key, w.filters))
        {:noreply, %{state | item_waiters: rest}}

      _ ->
        {:noreply, state}
    end
  end

  def handle_info({Quicksilver.Integrations, :league_changed, league}, state) do
    state = %{state | league: league}

    # Callers that waited for the first league now wait for its rates.
    {pending, state} = {Enum.reverse(state.league_waiters), %{state | league_waiters: []}}
    state = Enum.reduce(pending, state, &serve_rates(&2, &1, league))

    case lookup_rates(state, league) do
      {:ok, rates} -> PubSub.broadcast(state.pubsub, :rates, :rates, rates)
      _ -> :ok
    end

    state = report_health(state)
    {:noreply, if(state.auto_refresh, do: maybe_cycle(state), else: state)}
  end

  def handle_info({ref, _result}, %{cycle: %{ref: ref}} = state) do
    Process.demonitor(ref, [:flush])
    {:noreply, finish_cycle(state)}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, %{cycle: %{ref: ref} = cycle} = state) do
    Logger.error("poe.ninja: refresh task crashed: #{inspect(reason)}")

    state =
      case cycle.current do
        nil -> state
        key -> apply_type(state, key, {:error, {:task_crash, reason}}, now())
      end

    {:noreply, finish_cycle(state)}
  end

  def handle_info(_msg, state), do: {:noreply, state}

  # Replies at once from cache, or queues `from` behind the cycle that will
  # fetch `league`. Returns the new state.
  defp serve_rates(state, from, league) do
    case lookup_rates(state, league) do
      {:ok, _} = ok ->
        GenServer.reply(from, ok)
        state

      error ->
        cond do
          league == nil or league != state.league ->
            GenServer.reply(from, error)
            state

          # A cycle is running (possibly for the previous league): wait for it;
          # finish_cycle/1 starts the next one for the current league.
          state.cycle != nil ->
            %{state | waiters: [{from, league} | state.waiters]}

          plan(state, league) != nil ->
            state = start_cycle(state, league)
            %{state | waiters: [{from, league} | state.waiters]}

          true ->
            GenServer.reply(from, error)
            state
        end
    end
  end

  defp serve_items(state, from, {league, _kind, type} = key, filters, timeout) do
    now = now()
    was_active = active?(state, type, now)
    state = touch(state, type, now)
    entry = valid_entry(state, key)

    cond do
      # An on-demand type that sat idle may hold expired data: refetch first.
      entry != nil and (was_active or now < entry.expires_at) ->
        {:reply, lookup_items(state, key, filters), state}

      timeout > 0 and league == state.league and covered?(state, league) != false and
          due?(state, key, now) ->
        tag = make_ref()
        Process.send_after(self(), {:items_timeout, tag}, timeout)
        waiter = %{from: from, key: key, filters: filters, tag: tag}
        state = %{state | item_waiters: [waiter | state.item_waiters]}

        state =
          cond do
            state.cycle != nil -> state
            plan(state, league) != nil -> start_cycle(state, league)
            true -> state
          end

        {:noreply, state}

      true ->
        state = if state.auto_refresh, do: maybe_cycle(state), else: state
        {:reply, lookup_items(state, key, filters), state}
    end
  end

  # --- Planning ---------------------------------------------------------------

  defp maybe_cycle(%{league: nil} = state), do: state
  defp maybe_cycle(%{cycle: %{}} = state), do: state

  defp maybe_cycle(state) do
    if plan(state, state.league),
      do: start_cycle(state, state.league),
      else: state |> prune() |> schedule()
  end

  # nil if nothing needs fetching for `league`, else the due keys.
  defp plan(state, league) do
    now = now()

    cond do
      league == nil ->
        nil

      index_fresh?(state, now) and league not in state.index.leagues ->
        nil

      true ->
        case due_keys(state, league, now) do
          [] -> nil
          due -> due
        end
    end
  end

  defp due_keys(state, league, now) do
    for {kind, type} <- state.types,
        key = {league, kind, type},
        due?(state, key, now),
        do: key
  end

  defp due?(state, {_league, _kind, type} = key, now) do
    entry = Map.get(state.entries, key)

    active?(state, type, now) and
      case Map.get(state.failures, key) do
        %{retry_at: t} when now < t -> false
        _ -> entry == nil or entry.failed or now >= entry.expires_at
      end
  end

  defp active?(state, type, now) do
    not MapSet.member?(state.on_demand, type) or
      case Map.get(state.last_used, type) do
        nil -> false
        t -> now - t < state.cfg.idle_s * 1000
      end
  end

  defp touch(state, type, now) do
    if MapSet.member?(state.on_demand, type),
      do: %{state | last_used: Map.put(state.last_used, type, now)},
      else: state
  end

  defp index_fresh?(state, now), do: state.index != nil and now < state.index.expires_at

  defp start_cycle(state, league) do
    server = self()
    token = make_ref()
    http = Keyword.put(state.http, :bucket, :poe_ninja)
    cfg = state.cfg

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        step_loop(server, token, nil, http, cfg)
      end)

    cycle = %{
      ref: task.ref,
      token: token,
      league: league,
      need_index: not index_fresh?(state, now()),
      index_done: false,
      done: MapSet.new(),
      current: nil,
      sent: 0,
      rerun: false
    }

    %{state | cycle: cycle}
  end

  # --- The fetch cycle (runs in a task, one request per step) -----------------

  defp step_loop(server, token, prev, http, cfg) do
    case GenServer.call(server, {:cycle_step, token, prev}, :infinity) do
      :index ->
        step_loop(server, token, {:index, fetch_index(http)}, http, cfg)

      {:fetch, {league, kind, type} = key, delay_ms} ->
        if delay_ms > 0, do: Process.sleep(delay_ms)
        step_loop(server, token, {key, fetch_type(league, kind, type, http, cfg)}, http, cfg)

      :done ->
        :done
    end
  end

  defp fetch_index(http) do
    with {:ok, json, _} <- HTTP.get_json(Urls.poe_ninja_index_state(), http) do
      Parser.ninja_economy_leagues(json)
    end
  end

  defp fetch_type(league, kind, type, http, cfg) do
    {url, parse, empty} =
      case kind do
        :exchange ->
          {Urls.poe_ninja_exchange_overview(league, type), &Parser.exchange_rates/1,
           %{divine_chaos: nil, rows: []}}

        :stash ->
          {Urls.poe_ninja_stash_overview(league, type), &Parser.stash_items(&1, type), []}
      end

    with {:ok, json, resp} <- HTTP.get_json(url, http),
         {:ok, data} <- parse_overview(parse, json, {kind, type}, empty) do
      # Only Currency's icon sources are kept (currency icons, PROTOCOL icons.update).
      data =
        if {kind, type} == @rates_key_type,
          do: Map.put(data, :images, Parser.exchange_images(json)),
          else: data

      ttl_ms = CacheControl.ttl_s(resp.headers, cfg.fallback_ttl_s, cfg.floor_ttl_s) * 1000
      stale_ms = CacheControl.stale_if_error_s(resp.headers, cfg.stale_fallback_s) * 1000
      {:ok, data, ttl_ms, stale_ms}
    end
  end

  # Empty lines: poe.ninja has nothing for this type (now). Cache it as empty,
  # except Currency, which must have rates.
  defp parse_overview(parse, json, kind_type, empty) do
    case parse.(json) do
      {:error, :unsupported_type} when kind_type != @rates_key_type ->
        Logger.info("poe.ninja: #{elem(kind_type, 1)} has no lines; cached as empty")
        {:ok, empty}

      other ->
        other
    end
  end

  # --- Steps ------------------------------------------------------------------

  defp apply_step(state, nil), do: state

  defp apply_step(state, {:index, result}) do
    state =
      case result do
        {:ok, names} ->
          %{state | index: %{leagues: names, expires_at: now() + state.cfg.index_ttl_s * 1000}}

        {:error, reason} ->
          log_error("index-state", reason, state)
      end

    put_in(state.cycle.index_done, true)
  end

  defp apply_step(state, {{league, _kind, _type} = key, result}) do
    state = apply_type(state, key, result, now())

    state = %{
      state
      | cycle: %{state.cycle | done: MapSet.put(state.cycle.done, key), current: nil}
    }

    state =
      if rates_key?(key) do
        if match?({:ok, _, _, _}, result) and league == state.league do
          {:ok, rates} = lookup_rates(state, league)
          PubSub.broadcast(state.pubsub, :rates, :rates, rates)
        end

        reply_waiters(state, league)
      else
        state
      end

    state = reply_item_waiters(state, &(&1.key == key))
    if league == state.league, do: report_health(state), else: state
  end

  defp next_step(%{cycle: cycle} = state) do
    league = cycle.league
    known = state.index && state.index.leagues

    cond do
      league != state.league ->
        {:done, state}

      cycle.need_index and not cycle.index_done ->
        {:index, state}

      known != nil and league not in known ->
        Logger.info("poe.ninja: no economy data for league #{inspect(league)}")
        {:done, state}

      true ->
        now = now()
        waited = waited_keys(state, league)

        due =
          for key <- due_keys(state, league, now),
              not MapSet.member?(cycle.done, key),
              do: key

        {first, rest} = Enum.split_with(due, &(&1 in waited))

        case first ++ rest do
          [] ->
            {:done, state}

          [key | _] ->
            delay = if cycle.sent == 0 or key in waited, do: 0, else: state.cfg.request_gap_ms
            cycle = %{cycle | current: key, sent: cycle.sent + 1}
            {{:fetch, key, delay}, %{state | cycle: cycle}}
        end
    end
  end

  defp waited_keys(state, league) do
    items = for %{key: {^league, _, _} = key} <- state.item_waiters, do: key

    rates =
      if Enum.any?(state.waiters, fn {_, l} -> l == league end) do
        {kind, type} = @rates_key_type
        [{league, kind, type}]
      else
        []
      end

    rates ++ items
  end

  defp finish_cycle(state) do
    %{league: league, rerun: rerun} = state.cycle
    state = %{state | cycle: nil}

    state = reply_waiters(state, league)
    state = prune(state)
    state = if league == state.league, do: report_health(state), else: state

    # The league may have changed while the cycle ran, or a refresh was asked
    # for: plan again. Without auto refresh, only callers still waiting (or an
    # explicit refresh) justify another cycle.
    state =
      if state.auto_refresh or rerun or state.waiters != [] or state.item_waiters != [],
        do: maybe_cycle(state),
        else: state

    if state.cycle == nil do
      state = reply_all_waiters(state)
      reply_item_waiters(state, fn _ -> true end)
    else
      # Nothing more will be fetched for these: answer them now.
      now = now()

      reply_item_waiters(state, fn %{key: {l, _, _} = key} ->
        l != state.league or not due?(state, key, now)
      end)
    end
  end

  defp reply_all_waiters(state) do
    for {from, league} <- state.waiters, do: GenServer.reply(from, lookup_rates(state, league))
    %{state | waiters: []}
  end

  defp reply_item_waiters(state, pred) do
    {done, rest} = Enum.split_with(state.item_waiters, pred)
    for w <- done, do: GenServer.reply(w.from, lookup_items(state, w.key, w.filters))
    %{state | item_waiters: rest}
  end

  defp apply_type(state, key, {:ok, data, ttl_ms, stale_ms}, now) do
    entry = %{
      data: data,
      fetched_at: DateTime.utc_now(),
      expires_at: now + ttl_ms,
      stale_until: now + stale_ms,
      failed: false,
      error: nil
    }

    %{
      state
      | entries: Map.put(state.entries, key, entry),
        failures: Map.delete(state.failures, key)
    }
  end

  defp apply_type(state, key, {:error, reason}, now) do
    state = log_error(inspect(key), reason, state)
    n = get_in(state.failures, [key, :n]) || 0
    retry_ms = min(state.cfg.retry_base_s * Integer.pow(2, n), state.cfg.retry_max_s) * 1000

    entries =
      case Map.get(state.entries, key) do
        nil -> state.entries
        entry -> Map.put(state.entries, key, %{entry | failed: true, error: reason})
      end

    %{
      state
      | entries: entries,
        failures:
          Map.put(state.failures, key, %{n: n + 1, retry_at: now + retry_ms, error: reason})
    }
  end

  defp log_error(what, reason, state) do
    Logger.warning("poe.ninja: #{what} failed: #{inspect(reason)}")
    state
  end

  defp reply_waiters(state, league) do
    {mine, others} = Enum.split_with(state.waiters, fn {_from, l} -> l == league end)

    for {from, _} <- mine, do: GenServer.reply(from, lookup_rates(state, league))
    %{state | waiters: others}
  end

  # Drops what can't be served or isn't worth keeping (NFR-PERF-4): entries
  # past stale-if-error, expired entries of other leagues, and expired entries
  # of on-demand types nobody has asked for lately.
  defp prune(state) do
    now = now()

    entries =
      for {{league, _kind, type} = key, e} <- state.entries,
          now < e.stale_until,
          now < e.expires_at or (league == state.league and active?(state, type, now)),
          into: %{},
          do: {key, e}

    failures =
      for {{league, _, _} = key, f} <- state.failures,
          league == state.league,
          into: %{},
          do: {key, f}

    %{state | entries: entries, failures: failures}
  end

  defp schedule(%{auto_refresh: false} = state), do: state
  defp schedule(%{league: nil} = state), do: state

  defp schedule(state) do
    if state.timer, do: Process.cancel_timer(state.timer)
    now = now()
    league = state.league

    times =
      if covered?(state, league) == false do
        [state.index.expires_at]
      else
        for {kind, type} <- state.types, active?(state, type, now) do
          key = {league, kind, type}

          case {Map.get(state.failures, key), Map.get(state.entries, key)} do
            {%{retry_at: t}, _} -> t
            {nil, %{expires_at: t}} -> t
            {nil, nil} -> now
          end
        end
      end

    case times do
      [] ->
        %{state | timer: nil}

      times ->
        delay = max(Enum.min(times) - now, 1000)
        %{state | timer: Process.send_after(self(), :refresh, delay)}
    end
  end

  # --- Reading the cache ------------------------------------------------------

  defp lookup_rates(_state, nil), do: {:error, :no_league}

  defp lookup_rates(state, league) do
    {kind, type} = @rates_key_type

    case valid_entry(state, {league, kind, type}) do
      nil ->
        {:error, missing_reason(state, league)}

      entry ->
        {:ok,
         %{
           league: league,
           source: "poe_ninja",
           fetched_at: entry.fetched_at,
           stale: entry.failed,
           divine_chaos: entry.data.divine_chaos,
           rates: entry.data.rows
         }}
    end
  end

  defp lookup_items(state, {league, kind, type} = key, filters) do
    case valid_entry(state, key) do
      nil ->
        {:error, missing_reason(state, league)}

      entry ->
        lines = if kind == :exchange, do: entry.data.rows, else: entry.data

        {:ok,
         %{
           league: league,
           type: type,
           kind: kind,
           source: "poe_ninja",
           fetched_at: entry.fetched_at,
           stale: entry.failed,
           divine_chaos: divine_chaos(state, league, entry, kind),
           items: filter_lines(lines, filters)
         }}
    end
  end

  defp divine_chaos(state, league, entry, kind) do
    {k, t} = @rates_key_type

    case valid_entry(state, {league, k, t}) do
      %{data: %{divine_chaos: d}} -> d
      nil when kind == :exchange -> entry.data.divine_chaos
      nil -> nil
    end
  end

  defp filter_lines(lines, []), do: lines

  defp filter_lines(lines, filters) do
    Enum.filter(lines, fn line ->
      Enum.all?(filters, fn {field, value} -> Map.get(line, field) == value end)
    end)
  end

  defp valid_entry(state, key) do
    case Map.get(state.entries, key) do
      %{stale_until: t} = entry -> if now() < t, do: entry, else: nil
      nil -> nil
    end
  end

  defp missing_reason(state, league),
    do: if(covered?(state, league) == false, do: :league_not_covered, else: :unavailable)

  # true / false from a fresh index, :unknown otherwise.
  defp covered?(%{index: nil}, _league), do: :unknown

  defp covered?(%{index: index}, league) do
    cond do
      now() >= index.expires_at -> :unknown
      league in index.leagues -> true
      true -> false
    end
  end

  defp rates_key?({_league, kind, type}), do: {kind, type} == @rates_key_type

  # --- Health -----------------------------------------------------------------

  defp report_health(%{league: nil} = state), do: state

  defp report_health(state) do
    league = state.league
    now = now()

    keys =
      for {kind, type} <- state.types,
          key = {league, kind, type},
          active?(state, type, now) or Map.has_key?(state.entries, key),
          do: key

    valid = for k <- keys, e = valid_entry(state, k), do: {k, e}
    failed = for k <- keys, f = Map.get(state.failures, k), do: {k, f}
    rates_entry = Enum.find_value(valid, fn {k, e} -> if rates_key?(k), do: e end)

    attrs =
      cond do
        covered?(state, league) == false ->
          [status: :down, cached_at: nil, detail: "poe.ninja has no data for #{league}"]

        rates_entry == nil and failed != [] ->
          f =
            Enum.find_value(failed, fn {k, f} -> if rates_key?(k), do: f end) ||
              elem(hd(failed), 1)

          [status: :down, cached_at: nil, detail: HTTP.describe_error(f.error)]

        rates_entry == nil ->
          nil

        failed != [] ->
          {_, f} = hd(failed)
          valid_keys = Enum.map(valid, &elem(&1, 0))

          what =
            cond do
              Enum.any?(failed, fn {k, _} -> k not in valid_keys end) ->
                "some prices unavailable: "

              length(failed) == 1 ->
                "showing cached data: "

              true ->
                "showing cached data (#{length(failed)} price lists): "
            end

          [
            status: :degraded,
            cached_at: oldest(valid),
            detail: what <> HTTP.describe_error(f.error)
          ]

        true ->
          [status: :ok, cached_at: oldest(valid), last_success: newest(valid), detail: nil]
      end

    if attrs, do: Health.report(state.health, :poe_ninja, attrs)
    state
  end

  defp oldest(valid), do: valid |> Enum.map(fn {_, e} -> e.fetched_at end) |> Enum.min(DateTime)
  defp newest(valid), do: valid |> Enum.map(fn {_, e} -> e.fetched_at end) |> Enum.max(DateTime)

  defp now, do: System.monotonic_time(:millisecond)
end
