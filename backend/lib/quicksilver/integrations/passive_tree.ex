defmodule Quicksilver.Integrations.PassiveTree do
  @moduledoc """
  Passive tree node names for the build page (PROTOCOL "Builds: Path of
  Building", `tree_data`; DATA_SOURCES.md "GGG skilltree-export").

  ## Source

  GGG's official export, `Urls.skilltree_export/0`
  (`raw.githubusercontent.com/grindinggear/skilltree-export/master/data.json`),
  fetched through `HTTP.get_binary/2` (project User-Agent, limiter bucket
  `:skilltree`: one request in flight, a 429 pauses it), TLS verified.

  raw.githubusercontent.com serves a Let's Encrypt `YR2` chain that OTP 27.2
  rejects (`key_usage_mismatch`, verified 2026-12-12; the same bug as
  web.poecdn.com in `Quicksilver.Integrations.Icons`). On a TLS alert the same
  download goes to `Urls.skilltree_export_mirror/0` (GitHub's REST API,
  Sectigo chain, byte-identical file). Downloads are weekly at most, so the
  refusal isn't remembered: each download tries raw first.

  ## Cache

    * **Disk:** the downloaded file is kept as `<dir>/data.json` (written
      atomically, only after it parsed). `<dir>` is the `:dir` option, else
      `Config.tree_dir/0` (`%LOCALAPPDATA%\\Quicksilver\\tree`). The full file
      (positions, groups, orbits) stays on disk for the future tree drawing.
    * **Memory:** only the compact lookup (`t:nodes/0`), never the raw JSON.
    * **Age:** the file's modification time. Older than `:refresh_s` (7 days):
      the cached copy is served at once and one refresh runs in the
      background. A failed refresh keeps the old copy.
    * **Lazy:** nothing happens until the first `nodes/2` call (no prefetch).
      A cold call reads the disk copy if there is one, else downloads.
    * **Failures:** after a failed download no new attempt is made for
      `:retry_s` (5 min); calls in that window get the error at once.
    * Offline (`QUICKSILVER_OFFLINE=1`, test env): the adapter refuses, so only
      a disk copy can be served; otherwise `{:error, :offline}`.

  Concurrent callers share one load/download.
  """

  use GenServer
  require Logger

  alias Quicksilver.Integrations.{Config, HTTP, Urls}

  @defaults [
    refresh_s: 7 * 86_400,
    retry_s: 300,
    timeout_ms: 30_000,
    # Wire and inflated cap. The file was 6.7 MB on 2026-12-12.
    max_bytes: 64 * 1024 * 1024
  ]
  @file_name "data.json"

  @type kind ::
          :keystone
          | :notable
          | :ascendancy_notable
          | :ascendancy_start
          | :class_start
          | :mastery
          | :normal
  @type node_info :: %{name: String.t(), kind: kind(), ascendancy: String.t() | nil}
  @type nodes :: %{non_neg_integer() => node_info()}
  @type error :: :offline | :unavailable | :bad_response | :timeout

  # --- Public API -------------------------------------------------------------

  @doc "Options: `:name`, `:dir`, `:http` (keyword for `HTTP.get_binary/2`), `:task_sup`, `:now` (fun → posix s), and `@defaults` keys."
  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc """
  The node lookup. Blocks only while nothing is loaded yet (disk read or
  download), for at most `timeout` ms (default 35 s: the 30 s HTTP timeout plus
  the parse); then `{:error, :timeout}` (the load keeps going for later calls).
  """
  @spec nodes(GenServer.server(), timeout()) :: {:ok, nodes()} | {:error, error()}
  def nodes(server \\ __MODULE__, timeout \\ 35_000) do
    GenServer.call(server, :nodes, timeout)
  catch
    :exit, {:timeout, _} -> {:error, :timeout}
    :exit, {:noproc, _} -> {:error, :unavailable}
  end

  @doc """
  Parses the export JSON (decoded) into the compact lookup. Node kinds, first
  match wins: `classStartIndex` → `:class_start`, `isAscendancyStart` →
  `:ascendancy_start`, `isKeystone` → `:keystone`, `isMastery` → `:mastery`,
  `isNotable` with `ascendancyName` → `:ascendancy_notable`, `isNotable` →
  `:notable`, else `:normal` (also jewel sockets and small ascendancy nodes).
  The `"root"` entry and entries without an integer id or a name are skipped.
  """
  @spec parse(term()) :: {:ok, nodes()} | {:error, :bad_response}
  def parse(%{"nodes" => nodes}) when is_map(nodes) do
    parsed =
      for {key, %{"name" => name} = n} <- nodes,
          is_binary(name),
          id = node_id(key, n["skill"]),
          is_integer(id),
          into: %{} do
        {id, %{name: name, kind: kind(n), ascendancy: string_or_nil(n["ascendancyName"])}}
      end

    if map_size(parsed) > 0, do: {:ok, parsed}, else: {:error, :bad_response}
  end

  def parse(_), do: {:error, :bad_response}

  defp node_id(_key, skill) when is_integer(skill) and skill >= 0, do: skill

  defp node_id(key, _skill) when is_binary(key) do
    case Integer.parse(key) do
      {id, ""} when id >= 0 -> id
      _ -> nil
    end
  end

  defp node_id(_, _), do: nil

  defp kind(n) do
    cond do
      is_integer(n["classStartIndex"]) -> :class_start
      n["isAscendancyStart"] == true -> :ascendancy_start
      n["isKeystone"] == true -> :keystone
      n["isMastery"] == true -> :mastery
      n["isNotable"] == true and is_binary(n["ascendancyName"]) -> :ascendancy_notable
      n["isNotable"] == true -> :notable
      true -> :normal
    end
  end

  defp string_or_nil(s) when is_binary(s) and s != "", do: s
  defp string_or_nil(_), do: nil

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)

    {:ok,
     %{
       dir: Keyword.get_lazy(opts, :dir, &Config.tree_dir/0),
       http: Keyword.get(opts, :http, []),
       task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
       now: Keyword.get(opts, :now, fn -> System.os_time(:second) end),
       cfg: Map.new(Keyword.take(opts, Keyword.keys(@defaults))),
       nodes: nil,
       fetched_at: nil,
       task: nil,
       waiters: [],
       failed: nil
     }}
  end

  @impl true
  def handle_call(:nodes, _from, %{nodes: nodes} = state) when nodes != nil,
    do: {:reply, {:ok, nodes}, maybe_refresh(state)}

  def handle_call(:nodes, from, %{task: {_ref, _}} = state),
    do: {:noreply, %{state | waiters: [from | state.waiters]}}

  def handle_call(:nodes, from, state) do
    case backing_off(state) do
      {:error, reason} ->
        {:reply, {:error, reason}, state}

      :ok ->
        {:noreply, %{start_task(state, :load) | waiters: [from]}}
    end
  end

  @impl true
  def handle_info({ref, result}, %{task: {ref, _}} = state) do
    Process.demonitor(ref, [:flush])
    {:noreply, finish(%{state | task: nil}, result)}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, %{task: {ref, _}} = state) do
    Logger.error("passive tree: load crashed: #{inspect(reason)}")
    {:noreply, finish(%{state | task: nil}, {:error, :unavailable})}
  end

  def handle_info(_msg, state), do: {:noreply, state}

  defp finish(state, {:ok, nodes, fetched_at, source}) do
    Enum.each(state.waiters, &GenServer.reply(&1, {:ok, nodes}))
    if source == :download, do: Logger.info("passive tree: #{map_size(nodes)} nodes downloaded")

    %{state | nodes: nodes, fetched_at: fetched_at, waiters: [], failed: nil}
    |> maybe_refresh()
  end

  defp finish(state, {:error, reason}) do
    Enum.each(state.waiters, &GenServer.reply(&1, {:error, reason}))

    Logger.info(
      "passive tree: download failed (#{reason})" <>
        if(state.nodes, do: "; keeping the cached copy", else: "")
    )

    %{state | waiters: [], failed: {state.now.(), reason}}
  end

  defp maybe_refresh(%{task: nil} = state) do
    stale? = state.fetched_at == nil or state.now.() - state.fetched_at >= state.cfg.refresh_s

    if stale? and backing_off(state) == :ok, do: start_task(state, :download), else: state
  end

  defp maybe_refresh(state), do: state

  defp backing_off(%{failed: {at, reason}} = state) do
    if state.now.() - at < state.cfg.retry_s, do: {:error, reason}, else: :ok
  end

  defp backing_off(_state), do: :ok

  defp start_task(state, mode) do
    %{dir: dir, http: http, cfg: cfg, now: now} = state

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        case mode do
          :load -> load(dir, http, cfg, now)
          :download -> download(dir, http, cfg, now)
        end
      end)

    %{state | task: {task.ref, mode}}
  end

  # --- Tasks ------------------------------------------------------------------

  defp load(dir, http, cfg, now) do
    path = Path.join(dir, @file_name)

    with {:ok, %File.Stat{mtime: mtime}} <- File.stat(path, time: :posix),
         {:ok, bin} <- File.read(path),
         {:ok, json} <- Jason.decode(bin, strings: :copy),
         {:ok, nodes} <- parse(json) do
      {:ok, nodes, mtime, :disk}
    else
      {:error, :enoent} ->
        download(dir, http, cfg, now)

      other ->
        Logger.warning("passive tree: ignoring unreadable #{path}: #{inspect(other, limit: 5)}")
        download(dir, http, cfg, now)
    end
  end

  defp download(dir, http, cfg, now) do
    opts =
      Keyword.merge(http,
        bucket: :skilltree,
        max_body: cfg.max_bytes,
        timeout: cfg.timeout_ms
      )

    with {:ok, body, _resp} <- get_export(opts),
         {:ok, json} <- decode(body),
         {:ok, nodes} <- parse(json) do
      case write_atomic(Path.join(dir, @file_name), body) do
        :ok ->
          :ok

        {:error, reason} ->
          Logger.warning("passive tree: can't save #{@file_name}: #{inspect(reason)}")
      end

      {:ok, nodes, now.(), :download}
    else
      {:error, :http_disabled} -> {:error, :offline}
      {:error, :bad_response} -> {:error, :bad_response}
      {:error, {:decode, _}} -> {:error, :bad_response}
      {:error, _} -> {:error, :unavailable}
    end
  end

  # raw.githubusercontent.com first (quiet TLS log for that one connection);
  # on a TLS alert nothing reached the server, so ask GitHub's API host for
  # the same file (moduledoc "Source"). Verification is never relaxed.
  defp get_export(opts) do
    raw_opts = Keyword.merge(opts, accept: "application/json, text/plain", tls_log_level: :error)

    case HTTP.get_binary(Urls.skilltree_export(), raw_opts) do
      {:error, {:transport, {:tls_alert, alert}}} ->
        Logger.info(
          "passive tree: raw.githubusercontent.com's certificate chain isn't accepted by " <>
            "this Erlang version (#{inspect(elem(alert, 0))}); using api.github.com (same file)"
        )

        HTTP.get_binary(
          Urls.skilltree_export_mirror(),
          Keyword.put(opts, :accept, "application/vnd.github.raw+json")
        )

      other ->
        other
    end
  end

  defp decode(body) do
    case Jason.decode(body, strings: :copy) do
      {:ok, json} -> {:ok, json}
      {:error, _} -> {:error, :bad_response}
    end
  end

  defp write_atomic(path, data) do
    tmp = "#{path}.#{System.unique_integer([:positive])}.tmp"

    with :ok <- File.mkdir_p(Path.dirname(path)),
         :ok <- File.write(tmp, data),
         :ok <- File.rename(tmp, path) do
      :ok
    else
      error ->
        File.rm(tmp)
        error
    end
  end
end
