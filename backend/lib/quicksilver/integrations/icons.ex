defmodule Quicksilver.Integrations.Icons do
  @moduledoc """
  Currency icon downloader and on-disk cache (PLAN Stretch "Currency icons",
  PROTOCOL `icons.update`, DATA_SOURCES.md "web.poecdn.com").

  ## Where icons come from

  The `image` paths in poe.ninja's `Currency` exchange overview, which
  `Quicksilver.Integrations.PoeNinja` already fetches for `rates.update`
  (`core.items` + `items`, so Chaos Orb is included; see
  `Quicksilver.Integrations.Parser.exchange_images/1`). They are relative to
  GGG's CDN, `https://web.poecdn.com`. No extra poe.ninja request is made.

  ## When

  This server subscribes to `:rates`. Each rates push (a Currency refresh,
  about every 30 min, or a league change) starts one **download round** in a
  task, unless one is running (then one more round follows it). A round asks
  PoeNinja for the cached icon sources and downloads only what is missing.
  Rates are never delayed: the push has already gone out, and downloads use
  their own limiter bucket (`:poe_images`), not `:poe_ninja`.

  ## Rules (DATA_SOURCES.md, COMPLIANCE.md)

    * Every request goes through `Quicksilver.Integrations.HTTP.get_binary/2`
      (project User-Agent, rate limiter bucket `:poe_images`: one request in
      flight, as for every host without rate-limit headers; a 429 pauses the
      bucket) and requests are at least `:request_gap_ms` (250 ms) apart, so
      at most 4 per second.
    * **Host.** The URL is `https://web.poecdn.com` + poe.ninja's `image`
      path. If the TLS handshake with that host fails (OTP 27.2's `ssl`
      rejects its Let's Encrypt "YE2" intermediate, verified 2026-12-05), the
      server fetches the same path on
      `https://www.pathofexile.com` (`Urls.poe_image_mirror/1`; verified to
      serve byte-identical PNGs). TLS verification is never relaxed.
    * **The refusal is remembered** in `index.json` (`cdn_tls`: the time and
      the `ssl` application version). For `:cdn_retry_s` (7 days), or until
      the `ssl` version changes, downloads go straight to www and the CDN is
      not contacted, across restarts too. After that, the next download
      probes the CDN once; if the CDN answers, the record is cleared.
    * **Quiet.** CDN requests set that one connection's `ssl` `log_level` to
      `:error` (`HTTP.get_binary/2` `:tls_log_level`), so OTP's own
      `[notice] TLS ... CLIENT ALERT` line isn't logged. Our line is one
      `info` per probe, not per icon. Global logger levels are untouched.
    * **Each icon is downloaded at most once** (per image URL). A cached file
      is reused across restarts. If poe.ninja later names a different URL for
      the same id (new art), it is downloaded again once.
    * **No 4xx storms.** A 4xx answer (other than 429), a body that isn't a
      PNG or is larger than `:max_bytes` (1 MiB) marks that URL as failed **for
      the rest of the session**; it is never asked for again until restart.
      A 429, a 5xx, a rate-limit lockout or a network error ends the round at
      once; the remaining icons wait for the next rates push.
    * Files are checked for the PNG signature, then written atomically (temp
      file + rename) as `<dir>/<id>.png`. Ids are sanitised for file names
      (`file_name/1`). `<dir>/index.json` remembers each id's display name and
      source URL.

  ## Cache directory

  `:dir` start option, else `Quicksilver.Integrations.Config.icons_dir/0`:
  `%LOCALAPPDATA%\\Quicksilver\\icons` on Windows
  (`:filename.basedir(:user_data, "Quicksilver")`), overridable with the
  `:icons_dir` config key or `QUICKSILVER_ICONS_DIR`. In the test env the
  default is a folder under the system temp dir, so `mix test` never touches
  the real cache. Icons are GGG artwork: never commit or bundle them.

  ## API

      [%{id: "chaos", name: "Chaos Orb", path: "C:\\\\Users\\\\...\\\\icons\\\\chaos.png"}, ...] =
        Icons.list(server)

  Pushes `{Quicksilver.Integrations, :icons, icons}` (the full list, same
  shape) on PubSub topic `:icons` once per round that saved a new icon or
  changed a name.
  """

  use GenServer
  require Logger

  alias Quicksilver.Integrations.{Config, HTTP, PoeNinja, PubSub, Urls}

  @defaults [
    request_gap_ms: 250,
    max_bytes: 1_048_576,
    timeout_ms: 15_000,
    # How long a remembered CDN TLS refusal is trusted before probing again.
    cdn_retry_s: 7 * 86_400
  ]
  @index "index.json"
  @png_magic <<0x89, "PNG", 0x0D, 0x0A, 0x1A, 0x0A>>
  @reserved ~w(con prn aux nul com1 com2 com3 com4 com5 com6 com7 com8 com9
               lpt1 lpt2 lpt3 lpt4 lpt5 lpt6 lpt7 lpt8 lpt9)

  @type icon :: %{id: String.t(), name: String.t(), path: String.t()}

  # --- Public API -------------------------------------------------------------

  @doc """
  Options: `:name`, `:pubsub`, `:ninja` (PoeNinja server), `:task_sup`,
  `:http` (keyword for `HTTP.get_binary/2`), `:dir`, and the keys of
  `@defaults` (`:request_gap_ms`, `:max_bytes`, `:timeout_ms`).
  """
  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc "Cached icons whose file exists, sorted by name. Never touches the network."
  @spec list(GenServer.server()) :: [icon()]
  def list(server \\ __MODULE__), do: GenServer.call(server, :list)

  @doc "Starts a download round now (as a rates push would). Async."
  @spec refresh(GenServer.server()) :: :ok
  def refresh(server \\ __MODULE__), do: GenServer.cast(server, :refresh)

  @doc """
  The cache file name for an icon id: the id itself plus `.png` when it is
  made of `a-z`, `0-9`, `-` and `_` only (and isn't a reserved Windows device
  name), else a sanitised form plus a short hash of the id, so two ids never
  share a file.
  """
  @spec file_name(String.t()) :: String.t()
  def file_name(id) when is_binary(id) do
    safe =
      id
      |> String.downcase()
      |> String.replace(~r/[^a-z0-9_-]/u, "_")
      |> String.slice(0, 64)

    if safe == id and safe != "" and safe not in @reserved,
      do: safe <> ".png",
      else: "#{safe}_#{hash(id)}.png"
  end

  @doc "The cache directory as an absolute path in the OS's native form (backslashes on Windows)."
  @spec native_path(Path.t()) :: String.t()
  def native_path(path) do
    path = Path.expand(path)

    case :os.type() do
      {:win32, _} ->
        path = String.replace(path, "/", "\\")

        case path do
          <<d, ":", rest::binary>> when d in ?a..?z -> <<d - 32, ":", rest::binary>>
          other -> other
        end

      _ ->
        path
    end
  end

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)
    pubsub = Keyword.get(opts, :pubsub, PubSub)
    PubSub.subscribe(pubsub, :rates)
    dir = Keyword.get_lazy(opts, :dir, &Config.icons_dir/0)
    {manifest, cdn_tls} = read_index(dir)

    state = %{
      pubsub: pubsub,
      ninja: Keyword.get(opts, :ninja, PoeNinja),
      task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
      http: Keyword.get(opts, :http, []),
      dir: dir,
      cfg: Map.new(Keyword.take(opts, Keyword.keys(@defaults))),
      # id => %{name, url}
      manifest: manifest,
      # url => reason; not retried this session
      failed: %{},
      # nil, or %{refused_at: DateTime, ssl: vsn} once web.poecdn.com failed
      # the TLS handshake (persisted in index.json; see moduledoc).
      cdn_tls: cdn_tls,
      round: nil,
      rerun: false
    }

    # After a restart rates may already be cached: check once.
    {:ok, state, {:continue, :start}}
  end

  @impl true
  def handle_continue(:start, state), do: {:noreply, start_round(state)}

  @impl true
  def handle_call(:list, _from, state), do: {:reply, icons(state), state}

  @impl true
  def handle_cast(:refresh, state), do: {:noreply, start_round(state)}

  @impl true
  def handle_info({Quicksilver.Integrations, :rates, _rates}, state),
    do: {:noreply, start_round(state)}

  def handle_info({ref, result}, %{round: ref} = state) do
    Process.demonitor(ref, [:flush])
    {:noreply, state |> apply_round(result) |> finish_round()}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, %{round: ref} = state) do
    Logger.error("icons: download round crashed: #{inspect(reason)}")
    {:noreply, finish_round(state)}
  end

  def handle_info(_msg, state), do: {:noreply, state}

  # --- Rounds -----------------------------------------------------------------

  defp start_round(%{round: ref} = state) when ref != nil, do: %{state | rerun: true}

  defp start_round(state) do
    %{ninja: ninja, dir: dir, manifest: manifest, failed: failed, cfg: cfg} = state
    http = Keyword.put(state.http, :bucket, :poe_images)
    mirror = cdn_refused?(state.cdn_tls, cfg)

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        run_round(ninja, dir, manifest, failed, http, cfg, mirror)
      end)

    %{state | round: task.ref, rerun: false}
  end

  defp finish_round(state) do
    state = %{state | round: nil}
    if state.rerun, do: start_round(state), else: state
  end

  defp apply_round(state, %{manifest: changes, failed: failed, changed: changed?} = result) do
    manifest = Map.merge(state.manifest, changes)

    cdn_tls =
      case result.cdn do
        {:refused, at} -> %{refused_at: at, ssl: ssl_version()}
        :accepted -> nil
        :unchanged -> state.cdn_tls
      end

    if changed? or cdn_tls != state.cdn_tls, do: write_index(state.dir, manifest, cdn_tls)

    state = %{
      state
      | manifest: manifest,
        failed: Map.merge(state.failed, failed),
        cdn_tls: cdn_tls
    }

    if changed? do
      list = icons(state)
      Logger.info("icons: #{map_size(changes)} new or updated, #{length(list)} cached")
      PubSub.broadcast(state.pubsub, :icons, :icons, list)
    end

    state
  end

  # Runs in a task. Returns manifest changes, new session failures, and
  # whether anything visible changed.
  defp run_round(ninja, dir, manifest, failed, http, cfg, mirror) do
    sources =
      try do
        case PoeNinja.currency_images(ninja, nil) do
          {:ok, sources} -> sources
          {:error, _} -> []
        end
      catch
        :exit, _ -> []
      end

    {renamed, adopted, todo} = plan(sources, dir, manifest, failed)

    acc = %{
      manifest: Map.merge(renamed, adopted),
      failed: %{},
      changed: renamed != %{} or adopted != %{},
      mirror: mirror,
      # :unchanged | {:refused, DateTime} | :accepted (the CDN answered)
      cdn: :unchanged
    }

    if todo != [], do: File.mkdir_p(dir)
    download(todo, dir, http, cfg, acc, true)
  end

  # True while a remembered CDN refusal is recent and from this ssl version.
  defp cdn_refused?(nil, _cfg), do: false

  defp cdn_refused?(%{refused_at: at, ssl: ssl}, cfg),
    do: ssl == ssl_version() and DateTime.diff(DateTime.utc_now(), at) < cfg.cdn_retry_s

  @doc false
  def ssl_version do
    case Application.spec(:ssl, :vsn) do
      nil -> "unknown"
      vsn -> to_string(vsn)
    end
  end

  # Splits the sources into name-only updates, files already on disk with no
  # index entry (adopted without a download), and downloads still needed.
  defp plan(sources, dir, manifest, failed) do
    Enum.reduce(sources, {%{}, %{}, []}, fn %{id: id, name: name, url: url} = s,
                                            {renamed, adopted, todo} ->
      file? = File.regular?(Path.join(dir, file_name(id)))

      case Map.get(manifest, id) do
        %{url: ^url, name: ^name} when file? ->
          {renamed, adopted, todo}

        %{url: ^url} when file? ->
          {Map.put(renamed, id, %{name: name, url: url}), adopted, todo}

        nil when file? ->
          if png_file?(Path.join(dir, file_name(id))),
            do: {renamed, Map.put(adopted, id, %{name: name, url: url}), todo},
            else: skip_or_add(s, failed, renamed, adopted, todo)

        _ ->
          skip_or_add(s, failed, renamed, adopted, todo)
      end
    end)
    |> then(fn {r, a, t} -> {r, a, Enum.reverse(t)} end)
  end

  defp skip_or_add(%{url: url} = s, failed, renamed, adopted, todo) do
    if Map.has_key?(failed, url),
      do: {renamed, adopted, todo},
      else: {renamed, adopted, [s | todo]}
  end

  defp download([], _dir, _http, _cfg, acc, _first?), do: acc

  defp download([%{id: id, name: name, url: url} = item | rest], dir, http, cfg, acc, first?) do
    if not first? and cfg.request_gap_ms > 0, do: Process.sleep(cfg.request_gap_ms)

    opts =
      Keyword.merge(http, accept: "image/png", max_body: cfg.max_bytes, timeout: cfg.timeout_ms)

    # A CDN request may hit the known handshake failure: keep OTP's own alert
    # notice for that one connection out of the log (verification unchanged).
    {fetch_url, opts} =
      if acc.mirror,
        do: {Urls.poe_image_mirror(url) || url, opts},
        else: {url, Keyword.put(opts, :tls_log_level, :error)}

    case HTTP.get_binary(fetch_url, opts) do
      # OTP 27.2 rejects web.poecdn.com's Let's Encrypt "YE" chain (verified
      # 2026-12-05, key_usage_mismatch). Nothing reached the server, so no
      # 4xx: switch to GGG's main host for the session (same path, same
      # bytes, verified) and try this icon again at once.
      {:error, {:transport, {:tls_alert, alert}}} when not acc.mirror ->
        if Urls.poe_image_mirror(url) do
          Logger.info(
            "icons: web.poecdn.com's certificate chain isn't accepted by this Erlang " <>
              "version (#{inspect(elem(alert, 0))}); downloading icons from " <>
              "www.pathofexile.com instead (same files)"
          )

          acc = %{acc | mirror: true, cdn: {:refused, DateTime.utc_now()}}
          download([item | rest], dir, http, cfg, acc, true)
        else
          Logger.info("icons: #{id}: TLS error; #{length(rest)} more wait for the next round")
          acc
        end

      {:ok, @png_magic <> _ = body, _resp} when byte_size(body) <= cfg.max_bytes ->
        case write_atomic(Path.join(dir, file_name(id)), body) do
          :ok ->
            acc = %{
              acc
              | manifest: Map.put(acc.manifest, id, %{name: name, url: url}),
                changed: true,
                # The CDN answered: forget an old refusal.
                cdn: if(acc.mirror, do: acc.cdn, else: :accepted)
            }

            download(rest, dir, http, cfg, acc, false)

          {:error, reason} ->
            Logger.warning(
              "icons: can't write #{file_name(id)}: #{inspect(reason)}; round stopped"
            )

            acc
        end

      {:ok, _body, _resp} ->
        Logger.warning("icons: #{id}: response is not a PNG; not retried this session")
        download(rest, dir, http, cfg, put_failed(acc, url, :not_png), false)

      {:error, {:http_status, s}} when s in 400..499 and s != 429 ->
        Logger.warning("icons: #{id}: HTTP #{s}; not retried this session")
        download(rest, dir, http, cfg, put_failed(acc, url, {:http_status, s}), false)

      {:error, {:transport, :body_too_large}} ->
        Logger.warning(
          "icons: #{id}: larger than #{cfg.max_bytes} bytes; not retried this session"
        )

        download(rest, dir, http, cfg, put_failed(acc, url, :too_large), false)

      {:error, reason} ->
        # 429, 5xx, lockout, network, offline: stop; the next rates push retries.
        Logger.info(
          "icons: #{id}: #{HTTP.describe_error(reason)}; #{length(rest)} more wait for the next round"
        )

        acc
    end
  end

  defp put_failed(acc, url, reason), do: %{acc | failed: Map.put(acc.failed, url, reason)}

  # --- Disk -------------------------------------------------------------------

  defp icons(state) do
    for {id, %{name: name}} <- state.manifest,
        path = Path.join(state.dir, file_name(id)),
        File.regular?(path) do
      %{id: id, name: name, path: native_path(path)}
    end
    |> Enum.sort_by(&{&1.name, &1.id})
  end

  defp png_file?(path) do
    case File.open(path, [:read, :binary], &IO.binread(&1, 8)) do
      {:ok, @png_magic} -> true
      _ -> false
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

  defp read_index(dir) do
    with {:ok, bin} <- File.read(Path.join(dir, @index)),
         {:ok, %{"icons" => icons} = json} when is_map(icons) <- Jason.decode(bin) do
      manifest =
        for {id, %{"name" => name, "url" => url}} <- icons,
            is_binary(id) and id != "" and is_binary(name) and is_binary(url),
            into: %{},
            do: {id, %{name: name, url: url}}

      {manifest, read_cdn_tls(json["cdn_tls"])}
    else
      {:error, :enoent} ->
        {%{}, nil}

      other ->
        Logger.warning("icons: ignoring unreadable #{@index}: #{inspect(other, limit: 5)}")
        {%{}, nil}
    end
  end

  defp read_cdn_tls(%{"refused_at" => at, "ssl" => ssl}) when is_binary(at) and is_binary(ssl) do
    case DateTime.from_iso8601(at) do
      {:ok, dt, _} -> %{refused_at: dt, ssl: ssl}
      _ -> nil
    end
  end

  defp read_cdn_tls(_), do: nil

  defp write_index(dir, manifest, cdn_tls) do
    icons = Map.new(manifest, fn {id, %{name: n, url: u}} -> {id, %{"name" => n, "url" => u}} end)

    cdn =
      if cdn_tls,
        do: %{"refused_at" => DateTime.to_iso8601(cdn_tls.refused_at), "ssl" => cdn_tls.ssl}

    json =
      Jason.encode_to_iodata!(%{"version" => 1, "icons" => icons, "cdn_tls" => cdn},
        pretty: true
      )

    case write_atomic(Path.join(dir, @index), json) do
      :ok -> :ok
      {:error, reason} -> Logger.warning("icons: can't write #{@index}: #{inspect(reason)}")
    end
  end

  defp hash(id),
    do: :crypto.hash(:sha256, id) |> Base.encode16(case: :lower) |> binary_part(0, 8)
end
