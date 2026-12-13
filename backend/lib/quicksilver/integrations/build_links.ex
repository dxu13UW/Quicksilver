defmodule Quicksilver.Integrations.BuildLinks do
  @moduledoc """
  Fetches Path of Building export codes from build links (PROTOCOL "Builds:
  Path of Building", `build.load` with `source: "link"`; DATA_SOURCES.md
  "pobb.in and pastebin.com").

  ## Accepted links (`Urls.build_link_raw/1`)

    * `https://pobb.in/<id>` → GET `https://pobb.in/<id>/raw`
    * `https://pastebin.com/<id>` or `/raw/<id>` → GET `https://pastebin.com/raw/<id>`

  `<id>` is `[A-Za-z0-9_-]{1,40}`. Anything else is `:unsupported_link` and
  nothing is sent.

  ## Rules

    * Every request goes through `HTTP.get_binary/2` (project User-Agent, TLS
      verified), limiter bucket `:pobbin` or `:pastebin`. Neither host sends
      rate-limit headers (verified 2026-12-12), so the limiter allows one
      request in flight per host and a 429 pauses the host (`Retry-After`, or
      60 s). On top of that, requests to one host are at least `:gap_ms`
      (2 s) apart: client pacing, not a learned limit.
    * Bodies over `:max_bytes` (512 KiB, on the wire and after gunzip) are
      refused (`:too_large`).
    * A request that would wait more than `:max_wait_ms` (20 s) behind a
      pause is not sent (`:rate_limited`).
    * Successful codes are cached in memory per raw URL for `:ttl_s` (24 h),
      at most `:max_entries` (50) entries (oldest dropped). Errors aren't
      cached. Concurrent calls for one link share one request.

  The returned code has all whitespace removed (pastes may wrap lines) and is
  checked to look like URL-safe base64 (`[A-Za-z0-9+/=_-]`); anything else
  (an HTML page, an empty paste) is `:bad_response`.
  """

  use GenServer
  require Logger

  alias Quicksilver.Integrations.{HTTP, Urls}

  @defaults [
    gap_ms: 2_000,
    ttl_s: 86_400,
    max_entries: 50,
    max_bytes: 512 * 1024,
    timeout_ms: 15_000,
    max_wait_ms: 20_000
  ]

  @type error ::
          :unsupported_link
          | :not_found
          | :too_large
          | :bad_response
          | :rate_limited
          | :unavailable
          | :offline
          | :timeout

  # --- Public API -------------------------------------------------------------

  @doc "Options: `:name`, `:http` (keyword for `HTTP.get_binary/2`), `:task_sup`, `:clock` (fun → monotonic ms), and `@defaults` keys."
  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc """
  The export code behind `link`. Blocks for at most `timeout` ms (default 60 s:
  pacing, a queue behind a pause, then the HTTP timeout), then `{:error, :timeout}`.
  """
  @spec fetch(GenServer.server(), term(), timeout()) :: {:ok, String.t()} | {:error, error()}
  def fetch(server \\ __MODULE__, link, timeout \\ 60_000) do
    case Urls.build_link_raw(link) do
      nil -> {:error, :unsupported_link}
      {host, url} -> GenServer.call(server, {:fetch, host, url}, timeout)
    end
  catch
    :exit, {:timeout, _} -> {:error, :timeout}
    :exit, {:noproc, _} -> {:error, :unavailable}
  end

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)

    {:ok,
     %{
       http: Keyword.get(opts, :http, []),
       task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
       clock: Keyword.get(opts, :clock, fn -> System.monotonic_time(:millisecond) end),
       cfg: Map.new(Keyword.take(opts, Keyword.keys(@defaults))),
       # url => {code, fetched_at_ms}
       cache: %{},
       # url => {task_ref, [from]}
       inflight: %{},
       # host => earliest monotonic ms the next request may be sent
       next_slot: %{}
     }}
  end

  @impl true
  def handle_call({:fetch, host, url}, from, state) do
    now = state.clock.()

    case state.cache do
      %{^url => {code, at}} when now - at < state.cfg.ttl_s * 1000 ->
        {:reply, {:ok, code}, state}

      _ ->
        case state.inflight do
          %{^url => {ref, waiters}} ->
            {:noreply, put_in(state.inflight[url], {ref, [from | waiters]})}

          _ ->
            {:noreply, start_fetch(state, host, url, from, now)}
        end
    end
  end

  @impl true
  def handle_info({ref, result}, state) when is_reference(ref) do
    Process.demonitor(ref, [:flush])
    {:noreply, done(state, ref, result)}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, state) do
    Logger.error("build links: fetch crashed: #{inspect(reason)}")
    {:noreply, done(state, ref, {:error, :unavailable})}
  end

  def handle_info(_msg, state), do: {:noreply, state}

  defp start_fetch(state, host, url, from, now) do
    slot = max(now, Map.get(state.next_slot, host, now))
    delay = slot - now
    opts = fetch_opts(state, host)
    clock = state.clock

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        if delay > 0, do: Process.sleep(delay)
        get(url, opts, clock)
      end)

    %{
      state
      | inflight: Map.put(state.inflight, url, {task.ref, [from]}),
        next_slot: Map.put(state.next_slot, host, slot + state.cfg.gap_ms)
    }
  end

  defp fetch_opts(state, host) do
    Keyword.merge(state.http,
      bucket: host,
      accept: "text/plain",
      max_body: state.cfg.max_bytes,
      timeout: state.cfg.timeout_ms,
      acquire: [max_wait_ms: state.cfg.max_wait_ms]
    )
  end

  defp done(state, ref, result) do
    case Enum.find(state.inflight, fn {_url, {r, _}} -> r == ref end) do
      nil ->
        state

      {url, {_ref, waiters}} ->
        reply =
          case result do
            {:ok, code, _at} -> {:ok, code}
            {:error, _} = e -> e
          end

        Enum.each(waiters, &GenServer.reply(&1, reply))
        state = %{state | inflight: Map.delete(state.inflight, url)}

        case result do
          {:ok, code, at} -> put_cache(state, url, code, at)
          _ -> state
        end
    end
  end

  defp put_cache(state, url, code, at) do
    ttl = state.cfg.ttl_s * 1000

    cache =
      state.cache
      |> Map.reject(fn {_u, {_c, t}} -> at - t >= ttl end)
      |> Map.put(url, {code, at})

    cache =
      if map_size(cache) > state.cfg.max_entries do
        cache
        |> Enum.sort_by(fn {_u, {_c, t}} -> -t end)
        |> Enum.take(state.cfg.max_entries)
        |> Map.new()
      else
        cache
      end

    %{state | cache: cache}
  end

  # Runs in a task.
  defp get(url, opts, clock) do
    case HTTP.get_binary(url, opts) do
      {:ok, body, _resp} ->
        code = String.replace(body, ~r/\s+/, "")

        if code != "" and code =~ ~r/\A[A-Za-z0-9+\/=_-]+\z/,
          do: {:ok, code, clock.()},
          else: {:error, :bad_response}

      {:error, reason} ->
        Logger.info("build links: #{url}: #{HTTP.describe_error(reason)}")
        {:error, map_error(reason)}
    end
  end

  defp map_error({:http_status, s}) when s in [404, 410], do: :not_found
  defp map_error({:transport, :body_too_large}), do: :too_large
  defp map_error({:rate_limited, _}), do: :rate_limited
  defp map_error({:http_status, 429}), do: :rate_limited
  defp map_error(:http_disabled), do: :offline
  defp map_error({:decode, _}), do: :bad_response
  defp map_error(_), do: :unavailable
end
