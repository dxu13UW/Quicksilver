defmodule Quicksilver.Integrations.Trade do
  @moduledoc """
  Official trade API client (PLAN I3, ADR-004): search, fetch, and the trade
  static data, for pricing (B4). Public entry points are re-exported by
  `Quicksilver.Integrations`; see its moduledoc for the API B4 uses.

  ## Requests only on demand

  Nothing here runs on a timer, at startup or as a retry (ADR-004,
  NFR-API-4). Every search or fetch runs **in the caller's process** because
  a user asked for a price; static data is fetched the first time someone
  needs it. Errors are returned, never retried.

  ## Rate limits (NFR-API-1, PC-6)

  Search and fetch go through `Quicksilver.Integrations.RateLimiter` in
  separate buckets (`:trade_search`, `:trade_fetch`), which the limiter maps
  to the `trade-search-request-limit` and `trade-fetch-request-limit`
  policies from the response headers. A request that would break a tier
  **waits in the queue**; the caller can be notified of its place and
  estimated wait (`:notify`). A request whose estimated wait is longer than
  `:max_wait_s` (default 60 s) is not queued at all and returns
  `{:error, {:rate_limited, until}}`, which B4 turns into the
  `trade_link` fallback. A 429 pauses the whole policy for `Retry-After`
  (or the active restriction, if longer) and returns the same error.
  Static data uses bucket `:trade_data` (no rate-limit headers; one request
  in flight).

  ## Kill switch (PC-8)

  `"trade_api_enabled"` in `Quicksilver.Settings` (absent = `true`), read on
  every call. When off, no request is made and every call returns
  `{:error, :disabled}` (cached static data is still served).

  ## Caches (DATA_SOURCES.md "Caching policy"), in memory

  | cache | key | TTL |
  |---|---|---|
  | search | league + search body | `:search_ttl_s` (300 s) |
  | listings | listing id | `:search_ttl_s` (300 s) |
  | static data | `:stats` / `:items` / `:static` | the larger of the header `max-age - Age` and `:static_ttl_s` (86,400 s) |

  Expired static data is served at once while one refresh runs in the
  background (it is still triggered by a caller needing it). After a failed
  static fetch, no new attempt is made for `:static_retry_s` (60 s).

  ## Health (`trade_api`)

  Registered as `idle` at start (detail "Turned off in settings" when the
  kill switch is off). `ok` after a successful search, fetch or static fetch;
  `down` after a transport error, 5xx, 429 or unexpected response; a query
  rejected with another 4xx only sets `detail`. `rate_limit` comes from the
  limiter (the search or fetch policy, whichever is more restricted/queued).
  """

  use GenServer
  require Logger

  alias Quicksilver.Health
  alias Quicksilver.Integrations.{CacheControl, HTTP, Parser, RateLimiter, Urls}

  @max_fetch 10
  @static_kinds [:stats, :items, :static]
  @defaults [search_ttl_s: 300, static_ttl_s: 86_400, static_retry_s: 60, max_wait_s: 60]

  @type error ::
          :disabled
          | :cancelled
          | {:rate_limited, DateTime.t() | nil}
          | {:rejected, non_neg_integer(), String.t() | nil}
          | :too_many_ids
          | :unavailable
          | :bad_response

  @type search_result :: %{
          league: String.t(),
          id: String.t(),
          total: non_neg_integer(),
          result_ids: [String.t()],
          complexity: integer() | nil,
          inexact: boolean(),
          trade_url: String.t(),
          fetched_at: DateTime.t(),
          cached: boolean()
        }

  @type price_check_result :: %{
          league: String.t(),
          search_id: String.t(),
          total: non_neg_integer(),
          inexact: boolean(),
          listings: [Parser.trade_listing()],
          trade_url: String.t(),
          fetched_at: DateTime.t(),
          cached: boolean()
        }

  # --- Public API -------------------------------------------------------------

  @doc """
  Options: `:name`, `:health`, `:settings`, `:limiter` (servers), `:task_sup`,
  `:http` (keyword for `HTTP`: `:adapter`, `:limiter`), `:search_ttl_s`,
  `:static_ttl_s`, `:static_retry_s`, `:max_wait_s`.
  """
  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc "True unless the `trade_api_enabled` setting is `false`."
  @spec enabled?(GenServer.server()) :: boolean()
  def enabled?(server \\ __MODULE__), do: context(server).enabled

  @doc """
  One trade search. `query` is the full search body (`%{"query" => ...}`); a
  missing `"sort"` becomes `%{"price" => "asc"}`. See
  `Quicksilver.Integrations.trade_search/3` for options and results.
  """
  @spec search(GenServer.server(), String.t(), map(), keyword()) ::
          {:ok, search_result()} | {:error, error()}
  def search(server \\ __MODULE__, league, query, opts \\ []) do
    ctx = context(server)

    if ctx.enabled,
      do: run_search(server, ctx, league, query, opts),
      else: disabled(ctx)
  end

  @doc "Fetches up to 10 listings of search `search_id`. See `Quicksilver.Integrations.trade_fetch/3`."
  @spec fetch(GenServer.server(), [String.t()], String.t(), keyword()) ::
          {:ok, [Parser.trade_listing()]} | {:error, error()}
  def fetch(server \\ __MODULE__, ids, search_id, opts \\ []) do
    ctx = context(server)

    cond do
      length(ids) > @max_fetch -> {:error, :too_many_ids}
      not ctx.enabled -> disabled(ctx)
      true -> run_fetch(server, ctx, ids, search_id, opts)
    end
  end

  @doc "Search, then fetch the first `:count` (≤ 10) listings. See `Quicksilver.Integrations.trade_price_check/3`."
  @spec price_check(GenServer.server(), String.t(), map(), keyword()) ::
          {:ok, price_check_result()} | {:error, error()}
  def price_check(server \\ __MODULE__, league, query, opts \\ []) do
    ctx = context(server)
    count = opts |> Keyword.get(:count, @max_fetch) |> min(@max_fetch) |> max(0)

    if ctx.enabled do
      check = Keyword.get_lazy(opts, :ref, &make_ref/0)
      :ok = RateLimiter.open_check(ctx.limiter, check)

      try do
        with {:ok, s} <-
               run_search(
                 server,
                 ctx,
                 league,
                 query,
                 Keyword.merge(opts, check: check, final: false)
               ),
             {:ok, listings} <-
               run_fetch(
                 server,
                 ctx,
                 Enum.take(s.result_ids, count),
                 s.id,
                 Keyword.merge(opts, check: check, final: true)
               ) do
          {:ok,
           %{
             league: league,
             search_id: s.id,
             total: s.total,
             inexact: s.inexact,
             listings: listings,
             trade_url: s.trade_url,
             fetched_at: s.fetched_at,
             cached: s.cached
           }}
        end
      after
        RateLimiter.close_check(ctx.limiter, check)
      end
    else
      disabled(ctx)
    end
  end

  @doc "Drops the not-yet-sent requests of price check `ref`. See `Quicksilver.Integrations.cancel_trade/1`."
  @spec cancel(GenServer.server(), term()) :: boolean()
  def cancel(server \\ __MODULE__, ref), do: RateLimiter.cancel(context(server).limiter, ref)

  @doc "Trade static data (`:stats`, `:items`, `:static`). See `Quicksilver.Integrations.trade_static/2`."
  @spec static_data(GenServer.server(), :stats | :items | :static, timeout()) ::
          {:ok, [map()]} | {:error, :disabled | :unavailable | :bad_response}
  def static_data(server \\ __MODULE__, kind, timeout \\ 30_000) when kind in @static_kinds do
    GenServer.call(server, {:static, kind}, timeout)
  catch
    :exit, {:timeout, _} -> {:error, :unavailable}
  end

  @doc "Limiter state of both trade buckets, plus the kill switch."
  @spec status(GenServer.server()) :: %{enabled: boolean(), search: map(), fetch: map()}
  def status(server \\ __MODULE__) do
    ctx = context(server)

    %{
      enabled: ctx.enabled,
      search: RateLimiter.status(ctx.limiter, :trade_search),
      fetch: RateLimiter.status(ctx.limiter, :trade_fetch)
    }
  end

  # --- Caller-side request logic -----------------------------------------------

  defp context(server), do: GenServer.call(server, :context)

  defp disabled(ctx) do
    Health.report(ctx.health, :trade_api, status: :idle, detail: "Turned off in settings")
    {:error, :disabled}
  end

  defp run_search(server, ctx, league, query, opts) do
    body = Map.put_new(query, "sort", %{"price" => "asc"})
    key = {league, body}

    case GenServer.call(server, {:get_search, key}) do
      {:ok, s} ->
        {:ok, %{s | cached: true}}

      :miss ->
        http = request_opts(ctx, :trade_search, :search, opts)

        with {:ok, json, _resp} <- HTTP.post_json(Urls.trade_search(league), body, http),
             {:ok, parsed} <- Parser.trade_search(json) do
          s =
            Map.merge(parsed, %{
              league: league,
              trade_url: Urls.trade_site_search(league, parsed.id),
              fetched_at: DateTime.utc_now(),
              cached: false
            })

          :ok = GenServer.call(server, {:put_search, key, s})
          report_ok(ctx)
          {:ok, s}
        else
          {:error, reason} -> failure(ctx, :trade_search, reason)
        end
    end
  end

  defp run_fetch(_server, _ctx, [], _search_id, _opts), do: {:ok, []}

  defp run_fetch(server, ctx, ids, search_id, opts) do
    cached = GenServer.call(server, {:get_listings, ids})

    case Enum.reject(ids, &Map.has_key?(cached, &1)) do
      [] ->
        {:ok, order(ids, cached)}

      missing ->
        http = request_opts(ctx, :trade_fetch, :fetch, opts)

        with {:ok, json, _resp} <- HTTP.get_json(Urls.trade_fetch(missing, search_id), http),
             {:ok, listings} <- Parser.trade_listings(json) do
          :ok = GenServer.call(server, {:put_listings, listings})
          report_ok(ctx)
          {:ok, order(ids, Map.merge(cached, Map.new(listings, &{&1.id, &1})))}
        else
          {:error, reason} -> failure(ctx, :trade_fetch, reason)
        end
    end
  end

  defp order(ids, by_id), do: ids |> Enum.map(&Map.get(by_id, &1)) |> Enum.reject(&is_nil/1)

  defp request_opts(ctx, bucket, step, opts) do
    notify = Keyword.get(opts, :notify)
    ref = Keyword.get(opts, :ref)

    on_queued =
      if notify do
        fn info ->
          send(
            notify,
            {Quicksilver.Integrations, :trade_queued,
             %{
               ref: ref,
               request: step,
               position: info.position,
               wait_s: info.wait_ms && Float.round(info.wait_ms / 1000, 1),
               policy: info.policy,
               restricted_until: info.restricted_until
             }}
          )
        end
      end

    max_wait_ms =
      case Keyword.get(opts, :max_wait_s, ctx.max_wait_s) do
        :infinity -> nil
        s when is_number(s) and s >= 0 -> round(s * 1000)
      end

    acquire =
      [
        on_queued: on_queued,
        max_wait_ms: max_wait_ms,
        check: Keyword.get(opts, :check),
        final: Keyword.get(opts, :final, true)
      ]
      |> Enum.reject(fn {_k, v} -> v == nil end)

    ctx.http ++ [bucket: bucket, acquire: acquire, error_body: true]
  end

  defp report_ok(ctx),
    do: Health.report(ctx.health, :trade_api, status: :ok, detail: nil)

  defp failure(_ctx, _bucket, :cancelled), do: {:error, :cancelled}

  # Waiting would take longer than `:max_wait_s`; nothing was sent.
  defp failure(_ctx, _bucket, {:rate_limited, until}), do: {:error, {:rate_limited, until}}

  defp failure(ctx, bucket, {:http_status, 429, _}) do
    until = RateLimiter.status(ctx.limiter, bucket).restricted_until
    Logger.warning("trade: HTTP 429 on #{bucket}; locked until #{inspect(until)}")
    Health.report(ctx.health, :trade_api, status: :down, detail: "rate limited (HTTP 429)")
    {:error, {:rate_limited, until}}
  end

  defp failure(ctx, bucket, {:http_status, s, body}) when s in 400..499 do
    message =
      case body do
        %{"error" => %{"message" => m}} when is_binary(m) -> m
        _ -> nil
      end

    Logger.warning("trade: #{bucket} rejected with HTTP #{s}: #{inspect(message)}")
    Health.report(ctx.health, :trade_api, detail: "query rejected (HTTP #{s})")
    {:error, {:rejected, s, message}}
  end

  defp failure(ctx, bucket, {:decode, _}), do: failure(ctx, bucket, :bad_shape)

  defp failure(ctx, bucket, :bad_shape = reason) do
    Logger.warning("trade: unexpected #{bucket} response: #{inspect(reason)}")
    Health.report(ctx.health, :trade_api, status: :down, detail: "unexpected response")
    {:error, :bad_response}
  end

  defp failure(ctx, bucket, reason) do
    Logger.warning("trade: #{bucket} failed: #{inspect(reason)}")
    Health.report(ctx.health, :trade_api, status: :down, detail: HTTP.describe_error(reason))
    {:error, :unavailable}
  end

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)
    http = Keyword.get(opts, :http, [])

    state = %{
      health: Keyword.get(opts, :health, Health),
      settings: Keyword.get(opts, :settings, Quicksilver.Settings),
      limiter:
        Keyword.get_lazy(opts, :limiter, fn -> Keyword.get(http, :limiter, RateLimiter) end),
      task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
      http: http,
      search_ttl_ms: opts[:search_ttl_s] * 1000,
      static_ttl_s: opts[:static_ttl_s],
      static_retry_ms: opts[:static_retry_s] * 1000,
      max_wait_s: opts[:max_wait_s],
      searches: %{},
      listings: %{},
      static: %{},
      static_tasks: %{},
      static_waiters: %{},
      static_next_attempt: %{}
    }

    Health.register(state.health, :trade_api)

    unless enabled_setting?(state),
      do: Health.report(state.health, :trade_api, detail: "Turned off in settings")

    {:ok, state}
  end

  @impl true
  def handle_call(:context, _from, state) do
    {:reply,
     %{
       enabled: enabled_setting?(state),
       http: Keyword.put(state.http, :limiter, state.limiter),
       limiter: state.limiter,
       health: state.health,
       max_wait_s: state.max_wait_s
     }, state}
  end

  def handle_call({:get_search, key}, _from, state) do
    case state.searches[key] do
      {s, expires} when is_integer(expires) ->
        if now() < expires, do: {:reply, {:ok, s}, state}, else: {:reply, :miss, state}

      nil ->
        {:reply, :miss, state}
    end
  end

  def handle_call({:put_search, key, s}, _from, state) do
    t = now()
    searches = state.searches |> prune(t) |> Map.put(key, {s, t + state.search_ttl_ms})
    {:reply, :ok, %{state | searches: searches}}
  end

  def handle_call({:get_listings, ids}, _from, state) do
    t = now()

    found =
      Enum.reduce(ids, %{}, fn id, acc ->
        case state.listings[id] do
          {l, expires} when t < expires -> Map.put(acc, id, l)
          _ -> acc
        end
      end)

    {:reply, found, state}
  end

  def handle_call({:put_listings, listings}, _from, state) do
    t = now()
    expires = t + state.search_ttl_ms

    cache =
      Enum.reduce(listings, prune(state.listings, t), fn l, acc ->
        Map.put(acc, l.id, {l, expires})
      end)

    {:reply, :ok, %{state | listings: cache}}
  end

  def handle_call({:static, kind}, from, state) do
    entry = state.static[kind]
    fresh? = entry != nil and now() < entry.expires_at
    running? = Map.has_key?(state.static_waiters, kind)

    cond do
      fresh? ->
        {:reply, {:ok, entry.data}, state}

      not enabled_setting?(state) ->
        {:reply, if(entry, do: {:ok, entry.data}, else: {:error, :disabled}), state}

      entry != nil ->
        # Expired: serve the old copy now, refresh once in the background.
        state =
          if running? or not attempt_allowed?(state, kind),
            do: state,
            else: start_static(state, kind)

        {:reply, {:ok, entry.data}, state}

      running? ->
        {:noreply, update_in(state.static_waiters[kind], &[from | &1])}

      attempt_allowed?(state, kind) ->
        state = start_static(state, kind)
        {:noreply, update_in(state.static_waiters[kind], &[from | &1])}

      true ->
        {:reply, {:error, :unavailable}, state}
    end
  end

  @impl true
  def handle_info({ref, result}, state) when is_map_key(state.static_tasks, ref) do
    Process.demonitor(ref, [:flush])
    {:noreply, static_done(state, ref, result)}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, state)
      when is_map_key(state.static_tasks, ref),
      do: {:noreply, static_done(state, ref, {:error, {:task_crash, reason}})}

  def handle_info(_msg, state), do: {:noreply, state}

  # --- Static data ------------------------------------------------------------

  defp start_static(state, kind) do
    http = Keyword.merge(state.http, bucket: :trade_data, limiter: state.limiter)

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        with {:ok, json, resp} <- HTTP.get_json(Urls.trade_data(kind), http),
             {:ok, data} <- Parser.trade_data(kind, json) do
          {:ok, data, resp.headers}
        end
      end)

    %{
      state
      | static_tasks: Map.put(state.static_tasks, task.ref, kind),
        static_waiters: Map.put_new(state.static_waiters, kind, [])
    }
  end

  defp static_done(state, ref, result) do
    {kind, tasks} = Map.pop(state.static_tasks, ref)
    {waiters, all_waiters} = Map.pop(state.static_waiters, kind, [])
    state = %{state | static_tasks: tasks, static_waiters: all_waiters}

    case result do
      {:ok, data, headers} ->
        ttl_s = max(CacheControl.ttl_s(headers, state.static_ttl_s, 60), state.static_ttl_s)
        entry = %{data: data, fetched_at: DateTime.utc_now(), expires_at: now() + ttl_s * 1000}
        Health.report(state.health, :trade_api, status: :ok, detail: nil)
        Enum.each(waiters, &GenServer.reply(&1, {:ok, data}))

        %{
          state
          | static: Map.put(state.static, kind, entry),
            static_next_attempt: Map.delete(state.static_next_attempt, kind)
        }

      {:error, reason} ->
        Logger.warning("trade: static data #{kind} failed: #{inspect(reason)}")
        entry = state.static[kind]
        detail = "trade data: " <> HTTP.describe_error(reason)

        Health.report(state.health, :trade_api,
          status: if(entry, do: :degraded, else: :down),
          detail: detail
        )

        reply =
          cond do
            entry -> {:ok, entry.data}
            reason == :bad_shape or match?({:decode, _}, reason) -> {:error, :bad_response}
            true -> {:error, :unavailable}
          end

        Enum.each(waiters, &GenServer.reply(&1, reply))
        put_in(state.static_next_attempt[kind], now() + state.static_retry_ms)
    end
  end

  defp attempt_allowed?(state, kind) do
    case state.static_next_attempt[kind] do
      nil -> true
      t -> now() >= t
    end
  end

  # --- Helpers ----------------------------------------------------------------

  defp enabled_setting?(state),
    do: Quicksilver.Settings.get(state.settings, "trade_api_enabled", true) != false

  defp prune(cache, t), do: cache |> Enum.filter(fn {_k, {_v, exp}} -> t < exp end) |> Map.new()

  defp now, do: System.monotonic_time(:millisecond)
end
