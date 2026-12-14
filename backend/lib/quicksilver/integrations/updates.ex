defmodule Quicksilver.Integrations.Updates do
  @moduledoc """
  Update checker: finds a newer Quicksilver on GitHub Releases, downloads the
  installer in the background and verifies it (PROTOCOL.md "Updates",
  DATA_SOURCES.md "Quicksilver releases"). It never runs anything: the client
  installs only on the user's click.

  ## Interface for the gateway

    * `check(enabled)` → the status map (below). `false`: state `disabled`, no
      more requests, the timer stops, a running check is killed. `true`:
      checks now unless a check is running or one started less than
      `:min_gap_ms` (1 min) ago, then every `:interval_ms` (1 h).
    * `status()` → the status map.
    * **Push:** every change of the status map is broadcast on PubSub topic
      `:updates` as `{Quicksilver.Integrations, :update_status, status}`
      (`Quicksilver.Integrations.PubSub.broadcast/4`, as `Icons` does for
      `:icons`).

  The status map is exactly the `update.status` payload, with **atom keys**
  (like `Icons.list/1`) and string values, always all nine keys
  (`nil` = JSON `null`):

      %{state: "ready", current: "0.5.0", latest: "0.5.1",
        release_url: "https://github.com/dxu13UW/Quicksilver/releases/tag/v0.5.1",
        notes: "...", installer_path: "C:\\\\Users\\\\...\\\\Quicksilver-Setup-0.5.1.exe",
        sha256: "<64 hex>", download_error: nil, checked_at: "2026-12-13T21:00:00Z"}

  Before the first `check(true)` the state is `"disabled"` and nothing has
  been requested. `checked_at` is when the last release request finished
  (ISO 8601 UTC, seconds), nil before that.

  ## States

    * `checking`: a check the client asked for is running (the first one, or
      "Check for updates now"). Hourly background checks keep the last
      state visible instead, so a `ready` update doesn't flicker.
    * `up_to_date`: no release, or `tag_name` (one leading `v` stripped) isn't
      strictly `MAJOR.MINOR.PATCH` (no leading zeros), or it isn't greater
      than the running version.
    * `available`: newer release found (`latest`, `release_url`, `notes` set),
      download running or not possible. `download_error` says why it isn't
      possible: `tls` (the asset host's certificate chain is refused, see
      below), `offline` (network error, 5xx, disk error) or `rate_limited`.
    * `ready`: installer downloaded and its SHA-256 matches the release's
      `.sha256` file; `installer_path` and `sha256` set.
    * `failed`: the check itself failed (`offline`, `rate_limited`, `tls`,
      `bad_release`) or the download was refused (`hash_mismatch`,
      `too_large`, `bad_release` for a bad `.sha256` file, missing assets or a
      redirect to an unexpected host). `latest` etc. stay set when known.

  A failure never crashes anything; the next hourly check tries again.

  ## Requests (all through `HTTP`, project User-Agent, TLS always verified)

    1. `GET Urls.quicksilver_latest_release/1` (Mint), `accept:
       application/vnd.github+json`, bucket `:github`.
    2. If newer, for the `.sha256` asset and then the installer:
       `HTTP.get_redirect/2` on `Urls.quicksilver_release_asset/2` (Mint,
       built from the asset's integer id, `accept: application/octet-stream`,
       bucket `:github`). It must answer a redirect to `https` on
       `Urls.release_asset_hosts/0`; the redirect is **not** followed by Mint.
    3. That exact, checked URL goes to the downloader (`:downloader` option,
       default `Config.get(:update_downloader)`): `HTTP.Curl` (Windows'
       `curl.exe`, no redirects, `--max-filesize`, bucket `:github_assets`),
       or `HTTP.Download.Mint` in tests. Any answer other than `200` from the
       asset host (another redirect included) is `bad_release`.

  **TLS (verified 2026-12-13):** OTP 27.2 (ssl 11.2.6) refuses
  release-assets.githubusercontent.com's Let's Encrypt chain
  (`key_usage_mismatch`); Windows' curl (Schannel) accepts it, so asset bytes
  go through curl (owner decision). Verification is never relaxed on either
  side. If curl.exe is missing or its handshake fails, the update stays
  `available` + `download_error: "tls"`; that is remembered in memory for the
  release and `ssl` version for `:tls_retry_s` (24 h), so hourly checks then
  make one API request, not two.

  **Rate limit (header-driven):** GitHub's `x-ratelimit-remaining` /
  `x-ratelimit-reset` are read from every api.github.com response. At `0`
  no request is sent until the reset (the check reports `rate_limited` and
  the next one is scheduled after the reset). A 403 or 429 is `rate_limited`.

  ## Disk

  `:dir` option, else `Config.updates_dir/0` (`%LOCALAPPDATA%\\\\Quicksilver\\\\updates`).
  The installer is downloaded to `Quicksilver-Setup-<version>.exe.part`
  (capped at `:max_bytes`, 200 MB, by the downloader and checked again
  after), then SHA-256-hashed, renamed to
  `Quicksilver-Setup-<version>.exe` only on a hash match, deleted on a
  mismatch or when too large. `<version>` is rebuilt from the parsed
  integers, never taken from the response. A verified file that is already
  there is re-hashed and reused (no download). Cleanup, only of files named
  exactly `Quicksilver-Setup-X.Y.Z.exe[.part|.sha256.part]`: at every check, versions
  equal to or older than the running one and `.part` files of other
  versions; once a version is ready, every older one.

  ## Options (tests)

  `:name`, `:pubsub`, `:task_sup`, `:http` (keyword for `HTTP`), `:dir`,
  `:api_base`, `:redirect_hosts`, `:current_version` (default
  `Quicksilver.version/0`), `:now` (fun → `DateTime`), and `@defaults` keys.
  """

  use GenServer
  require Logger

  alias Quicksilver.Integrations.{Config, HTTP, Icons, PubSub, Urls}

  @defaults [
    interval_ms: 60 * 60 * 1000,
    min_gap_ms: 60 * 1000,
    max_bytes: 200 * 1000 * 1000,
    sha_max_bytes: 1024,
    timeout_ms: 30_000,
    total_timeout_ms: 10 * 60 * 1000,
    tls_retry_s: 24 * 3600
  ]
  @installer "Quicksilver-Setup.exe"
  @sha_asset "Quicksilver-Setup.exe.sha256"
  @notes_max 4000
  @file_re ~r/\AQuicksilver-Setup-(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\.exe(\.part|\.sha256\.part)?\z/

  @type status :: %{
          state: String.t(),
          current: String.t(),
          latest: String.t() | nil,
          release_url: String.t() | nil,
          notes: String.t() | nil,
          installer_path: String.t() | nil,
          sha256: String.t() | nil,
          download_error: String.t() | nil,
          checked_at: String.t() | nil
        }

  # --- Public API -------------------------------------------------------------

  def start_link(opts \\ []) do
    {name, opts} = Keyword.pop(opts, :name, __MODULE__)
    GenServer.start_link(__MODULE__, opts, name: name)
  end

  @doc "Turns checking on (and checks now, at most once a minute) or off. Returns the status."
  @spec check(GenServer.server(), boolean()) :: status()
  def check(server \\ __MODULE__, enabled) when is_boolean(enabled),
    do: GenServer.call(server, {:check, enabled})

  @doc "The current `update.status` payload (atom keys)."
  @spec status(GenServer.server()) :: status()
  def status(server \\ __MODULE__), do: GenServer.call(server, :status)

  @doc """
  Parses a release tag: one optional leading `v`, then strictly
  `MAJOR.MINOR.PATCH` (digits, no leading zeros, at most 9 digits each).
  """
  @spec parse_version(term()) ::
          {:ok, {non_neg_integer(), non_neg_integer(), non_neg_integer()}} | :error
  def parse_version("v" <> rest), do: parse_plain(rest)
  def parse_version(s) when is_binary(s), do: parse_plain(s)
  def parse_version(_), do: :error

  defp parse_plain(s) do
    case Regex.run(~r/\A(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\.(0|[1-9]\d{0,8})\z/, s,
           capture: :all_but_first
         ) do
      [a, b, c] -> {:ok, {String.to_integer(a), String.to_integer(b), String.to_integer(c)}}
      _ -> :error
    end
  end

  @doc """
  Parses a `.sha256` file: one line, `<64 hex>`, one or two spaces (or
  ` *`), `Quicksilver-Setup.exe`, optional line end. Returns the lowercase hash.
  """
  @spec parse_sha_file(binary()) :: {:ok, String.t()} | :error
  def parse_sha_file(bin) when is_binary(bin) do
    case Regex.run(~r/\A([0-9a-fA-F]{64})(?:  | | \*)Quicksilver-Setup\.exe(?:\r?\n)?\z/, bin,
           capture: :all_but_first
         ) do
      [hex] -> {:ok, String.downcase(hex)}
      _ -> :error
    end
  end

  # --- GenServer --------------------------------------------------------------

  @impl true
  def init(opts) do
    opts = Keyword.merge(@defaults, opts)
    current = Keyword.get_lazy(opts, :current_version, &Quicksilver.version/0)

    current_v =
      case parse_version(current) do
        {:ok, v} ->
          v

        :error ->
          Logger.warning("updates: running version #{inspect(current)} isn't X.Y.Z")
          nil
      end

    state = %{
      pubsub: Keyword.get(opts, :pubsub, PubSub),
      task_sup: Keyword.get(opts, :task_sup, Quicksilver.Integrations.TaskSupervisor),
      ctx: %{
        http: Keyword.get(opts, :http, []),
        dir: Keyword.get_lazy(opts, :dir, &Config.updates_dir/0),
        api_base: Keyword.get(opts, :api_base, Urls.github_api()),
        redirect_hosts: Keyword.get(opts, :redirect_hosts, Urls.release_asset_hosts()),
        downloader:
          case Keyword.get_lazy(opts, :downloader, fn -> Config.get(:update_downloader) end) do
            {mod, dopts} -> {mod, dopts}
            mod -> {mod, []}
          end,
        current: current,
        current_v: current_v,
        now: Keyword.get(opts, :now, fn -> DateTime.utc_now() end),
        cfg: Map.new(Keyword.take(opts, Keyword.keys(@defaults)))
      },
      enabled: false,
      # the status before check(false), shown again on a quick re-enable
      paused: nil,
      status: blank(current, "disabled"),
      task: nil,
      timer: nil,
      last_started: nil,
      # posix s: GitHub said 0 requests remain until then
      rate_reset: nil,
      # %{version, sha, path} of a verified installer
      verified: nil,
      # %{version, ssl, at} after the asset host's TLS chain was refused
      tls_refused: nil
    }

    {:ok, state}
  end

  @impl true
  def handle_call(:status, _from, state), do: {:reply, state.status, state}

  def handle_call({:check, false}, _from, state) do
    state = state |> stop_task() |> cancel_timer()
    disabled = %{blank(state.ctx.current, "disabled") | checked_at: state.status.checked_at}
    paused = if state.enabled, do: state.status, else: state.paused
    state = %{state | enabled: false, paused: paused} |> put_status(disabled)
    {:reply, state.status, state}
  end

  def handle_call({:check, true}, _from, state) do
    state =
      cond do
        state.task != nil ->
          state

        recent?(state) ->
          # Re-enabled within the minute: show what the last check found.
          state =
            if state.enabled, do: state, else: put_status(state, state.paused || state.status)

          ensure_timer(%{state | enabled: true})

        true ->
          start_check(%{state | enabled: true}, true)
      end

    {:reply, state.status, state}
  end

  @impl true
  def handle_info({:tick, ref}, %{timer: ref, enabled: true, task: nil} = state),
    do: {:noreply, start_check(%{state | timer: nil}, false)}

  def handle_info({:tick, ref}, %{timer: ref} = state), do: {:noreply, %{state | timer: nil}}

  def handle_info({__MODULE__, :progress, ref, status}, %{task: {ref, _pid}} = state),
    do: {:noreply, put_status(state, status)}

  def handle_info({ref, result}, %{task: {ref, _pid}} = state) when is_map(result) do
    Process.demonitor(ref, [:flush])

    state =
      %{
        state
        | task: nil,
          rate_reset: Map.get(result, :rate_reset, state.rate_reset),
          verified: Map.get(result, :verified, state.verified),
          tls_refused: Map.get(result, :tls_refused, state.tls_refused)
      }
      |> put_status(result.status)

    {:noreply, schedule(state)}
  end

  def handle_info({:DOWN, ref, :process, _, reason}, %{task: {ref, _pid}} = state) do
    Logger.error("updates: check crashed: #{inspect(reason, limit: 10)}")
    {:noreply, schedule(%{state | task: nil})}
  end

  def handle_info(_msg, state), do: {:noreply, state}

  # --- Scheduling -------------------------------------------------------------

  defp recent?(%{last_started: nil}), do: false

  defp recent?(state),
    do: System.monotonic_time(:millisecond) - state.last_started < state.ctx.cfg.min_gap_ms

  defp start_check(state, visible?) do
    state = cancel_timer(state)
    server = self()

    snapshot = Map.take(state, [:rate_reset, :verified, :tls_refused, :status])

    task =
      Task.Supervisor.async_nolink(state.task_sup, fn ->
        receive do
          {:go, ref} -> run_check(state.ctx, snapshot, fn st -> progress(server, ref, st) end)
        end
      end)

    send(task.pid, {:go, task.ref})

    state = %{
      state
      | task: {task.ref, task.pid},
        last_started: System.monotonic_time(:millisecond)
    }

    if visible?,
      do:
        put_status(state, %{
          blank(state.ctx.current, "checking")
          | checked_at: state.status.checked_at
        }),
      else: state
  end

  defp progress(server, ref, status), do: send(server, {__MODULE__, :progress, ref, status})

  defp stop_task(%{task: nil} = state), do: state

  defp stop_task(%{task: {ref, pid}} = state) do
    Process.demonitor(ref, [:flush])
    Process.exit(pid, :kill)
    %{state | task: nil}
  end

  defp schedule(%{enabled: false} = state), do: state

  defp schedule(state) do
    state = cancel_timer(state)
    delay = state.ctx.cfg.interval_ms

    # GitHub said no requests remain: not before its reset.
    delay =
      case state.rate_reset do
        nil ->
          delay

        reset ->
          until = (reset - DateTime.to_unix(state.ctx.now.())) * 1000 + 5_000
          max(delay, until)
      end

    ref = make_ref()
    Process.send_after(self(), {:tick, ref}, delay)
    %{state | timer: ref}
  end

  defp ensure_timer(%{timer: nil} = state), do: schedule(state)
  defp ensure_timer(state), do: state

  defp cancel_timer(%{timer: nil} = state), do: state
  defp cancel_timer(state), do: %{state | timer: nil}

  defp put_status(state, status) do
    if status != state.status,
      do: PubSub.broadcast(state.pubsub, :updates, :update_status, status)

    %{state | status: status}
  end

  defp blank(current, st) do
    %{
      state: st,
      current: current,
      latest: nil,
      release_url: nil,
      notes: nil,
      installer_path: nil,
      sha256: nil,
      download_error: nil,
      checked_at: nil
    }
  end

  # --- The check (runs in a task) ---------------------------------------------

  # Returns %{status: map} plus any of :rate_reset, :verified, :tls_refused.
  defp run_check(ctx, snap, progress) do
    cleanup(ctx.dir, fn v, _part? -> ctx.current_v != nil and v <= ctx.current_v end)

    base = blank(ctx.current, "up_to_date")

    if snap.rate_reset != nil and snap.rate_reset > DateTime.to_unix(ctx.now.()) do
      Logger.info("updates: GitHub rate limit reached; next check after its reset")
      %{status: %{base | state: "failed", download_error: "rate_limited"} |> keep_release(snap)}
    else
      {result, rate_reset} = with_rate(fn opts -> fetch_latest(ctx, opts) end)
      checked = %{base | checked_at: iso(ctx.now.())}
      out = handle_latest(result, ctx, snap, checked, progress)
      Map.put_new(out, :rate_reset, rate_reset)
    end
  end

  # Keeps the known release fields on a `failed` status from an earlier check.
  defp keep_release(status, %{status: old}),
    do: %{status | latest: old.latest, release_url: old.release_url, notes: old.notes}

  defp fetch_latest(ctx, opts) do
    HTTP.get_json(
      Urls.quicksilver_latest_release(ctx.api_base),
      Keyword.merge(ctx.http,
        bucket: :github,
        accept: "application/vnd.github+json",
        timeout: ctx.cfg.timeout_ms,
        max_body: 4 * 1024 * 1024,
        on_response: opts[:on_response]
      )
    )
  end

  # Runs `fun` with an `:on_response` hook that reads GitHub's rate-limit
  # headers; returns the result and the reset time if none remain.
  defp with_rate(fun) do
    key = {__MODULE__, :rate}
    Process.delete(key)

    hook = fn resp ->
      remaining = HTTP.Response.header(resp, "x-ratelimit-remaining")
      reset = HTTP.Response.header(resp, "x-ratelimit-reset")

      with "0" <- remaining, {r, ""} <- Integer.parse(to_string(reset)) do
        Process.put(key, r)
      else
        _ -> if remaining != nil, do: Process.put(key, nil)
      end
    end

    result = fun.(on_response: hook)
    {result, Process.get(key)}
  end

  defp handle_latest({:ok, json, _resp}, ctx, snap, status, progress) do
    case parse_release(json, ctx) do
      :not_newer ->
        %{status: status}

      {:error, :bad_release, why} ->
        Logger.warning("updates: latest release unusable: #{why}")
        %{status: %{status | state: "failed", download_error: "bad_release"}}

      {:ok, rel} ->
        status = %{
          status
          | state: "available",
            latest: rel.version,
            release_url: rel.url,
            notes: rel.notes
        }

        if rel.installer.size > ctx.cfg.max_bytes do
          Logger.warning(
            "updates: #{rel.version} installer is #{rel.installer.size} bytes; refused"
          )

          %{status: %{status | state: "failed", download_error: "too_large"}}
        else
          download(rel, ctx, snap, status, progress)
        end
    end
  end

  defp handle_latest({:error, reason}, _ctx, snap, status, _progress) do
    failed = keep_release(%{status | state: "failed"}, snap)

    case reason do
      {:http_status, 404} ->
        %{status: status}

      {:http_status, s} when s in [403, 429] ->
        Logger.info("updates: GitHub answered #{s} (rate limited)")
        %{status: %{failed | download_error: "rate_limited"}}

      {:rate_limited, _} ->
        %{status: %{failed | download_error: "rate_limited"}}

      {:transport, {:tls_alert, alert}} ->
        Logger.info("updates: api.github.com TLS refused (#{inspect(elem(alert, 0))})")
        %{status: %{failed | download_error: "tls"}}

      {:decode, _} ->
        %{status: %{failed | download_error: "bad_release"}}

      {:http_status, s} when s in 400..499 ->
        %{status: %{failed | download_error: "bad_release"}}

      other ->
        Logger.info("updates: check failed: #{HTTP.describe_error(other)}")
        %{status: %{failed | download_error: "offline"}}
    end
  end

  # :not_newer | {:ok, release} | {:error, :bad_release, why}
  defp parse_release(%{"tag_name" => tag} = json, ctx) when is_binary(tag) do
    with {:ok, v} <- parse_version(tag),
         true <- ctx.current_v != nil and v > ctx.current_v do
      parse_newer(json, v)
    else
      _ -> :not_newer
    end
  end

  defp parse_release(_json, _ctx), do: {:error, :bad_release, "no tag_name"}

  defp parse_newer(json, {a, b, c}) do
    url = json["html_url"]
    prefix = Urls.quicksilver_release_page_prefix()
    assets = if is_list(json["assets"]), do: json["assets"], else: []

    cond do
      not (is_binary(url) and String.starts_with?(url, prefix) and
             url =~ ~r{\A[A-Za-z0-9:/._~%-]+\z} and not String.contains?(url, "..")) ->
        {:error, :bad_release, "html_url #{inspect(url)}"}

      true ->
        with {:ok, installer} <- asset(assets, @installer),
             {:ok, sha} <- asset(assets, @sha_asset) do
          body = if is_binary(json["body"]), do: json["body"], else: ""

          {:ok,
           %{
             version: "#{a}.#{b}.#{c}",
             v: {a, b, c},
             url: url,
             notes: String.slice(body, 0, @notes_max),
             installer: installer,
             sha: sha
           }}
        end
    end
  end

  defp asset(assets, name) do
    case Enum.find(assets, &(is_map(&1) and &1["name"] == name)) do
      %{"id" => id} = a when is_integer(id) and id > 0 ->
        size = if is_integer(a["size"]) and a["size"] >= 0, do: a["size"], else: 0
        {:ok, %{id: id, size: size}}

      _ ->
        {:error, :bad_release, "asset #{name} missing"}
    end
  end

  # --- Download ---------------------------------------------------------------

  defp download(rel, ctx, snap, status, progress) do
    final = Path.join(ctx.dir, "Quicksilver-Setup-#{rel.version}.exe")

    cond do
      reuse_verified?(snap.verified, rel, final) ->
        cleanup_older(ctx.dir, rel.v)
        %{status: ready(status, final, snap.verified.sha)}

      tls_refused?(snap.tls_refused, rel, ctx) ->
        %{status: %{status | download_error: "tls"}}

      true ->
        # Shown while the download runs.
        progress.(status)
        fetch_and_verify(rel, ctx, status, final)
    end
  end

  defp reuse_verified?(%{version: v, sha: sha, path: path}, %{version: v}, path),
    do: hash_file(path) == {:ok, sha}

  defp reuse_verified?(_, _, _), do: false

  defp tls_refused?(%{version: v, ssl: ssl, at: at}, %{version: v}, ctx),
    do: ssl == Icons.ssl_version() and DateTime.diff(ctx.now.(), at) < ctx.cfg.tls_retry_s

  defp tls_refused?(_, _, _), do: false

  # The first request for an asset goes to api.github.com (Mint) and must be
  # a redirect to an allowed asset host. That exact URL, checked, goes to the
  # downloader (curl in production), which never follows redirects itself.
  defp fetch_asset(ctx, id, dest, max) do
    url = Urls.quicksilver_release_asset(id, ctx.api_base)

    {resolved, rate} =
      with_rate(fn hook ->
        HTTP.get_redirect(
          url,
          Keyword.merge(
            ctx.http,
            [
              bucket: :github,
              redirect_hosts: ctx.redirect_hosts,
              accept: "application/octet-stream",
              timeout: ctx.cfg.timeout_ms
            ] ++ hook
          )
        )
      end)

    result =
      case resolved do
        {:ok, location} ->
          {mod, dopts} = ctx.downloader

          opts =
            ctx.http
            |> Keyword.take([:limiter, :adapter])
            |> Keyword.merge(dopts)
            |> Keyword.merge(
              bucket: :github_assets,
              max_bytes: max,
              timeout_ms: ctx.cfg.timeout_ms,
              total_timeout_ms: ctx.cfg.total_timeout_ms
            )

          mod.download(location, dest, opts)

        {:error, reason} ->
          {:error, resolve_error(reason)}
      end

    {result, rate}
  end

  defp resolve_error({:redirect_refused, host}) do
    Logger.warning("updates: asset download redirected to #{inspect(host)}; refused")
    :bad_release
  end

  defp resolve_error({:not_redirected, s}) do
    Logger.warning("updates: asset endpoint answered #{s} instead of a redirect; refused")
    :bad_release
  end

  defp resolve_error({:http_status, s}) when s in [403, 429], do: :rate_limited
  defp resolve_error({:rate_limited, _}), do: :rate_limited
  defp resolve_error({:http_status, s}) when s in 400..499, do: :bad_release
  defp resolve_error({:transport, :body_too_large}), do: :bad_release
  defp resolve_error({:transport, {:tls_alert, _}}), do: :tls
  defp resolve_error(_), do: :offline

  defp fetch_and_verify(rel, ctx, status, final) do
    File.mkdir_p(ctx.dir)
    sha_part = final <> ".sha256.part"
    {result, rate_reset} = fetch_asset(ctx, rel.sha.id, sha_part, ctx.cfg.sha_max_bytes)

    sha =
      with :ok <- result do
        body = File.read(sha_part)
        File.rm(sha_part)

        with {:ok, bin} <- body,
             {:ok, sha} <- parse_sha_file(bin) do
          {:ok, sha}
        else
          _ -> {:error, :bad_sha}
        end
      end

    out =
      case sha do
        {:ok, sha} ->
          case hash_file(final) do
            {:ok, ^sha} ->
              Logger.info("updates: #{rel.version} already downloaded and verified")
              cleanup_older(ctx.dir, rel.v)
              %{status: ready(status, final, sha), verified: verified(rel, sha, final)}

            _ ->
              File.rm(final)
              fetch_installer(rel, ctx, status, final, sha)
          end

        {:error, :bad_sha} ->
          Logger.warning("updates: #{rel.version}: #{@sha_asset} isn't one hash line")
          %{status: %{status | state: "failed", download_error: "bad_release"}}

        {:error, reason} ->
          download_failed(reason, rel, ctx, status)
      end

    Map.put_new(out, :rate_reset, rate_reset)
  end

  defp fetch_installer(rel, ctx, status, final, sha) do
    part = final <> ".part"
    max = ctx.cfg.max_bytes
    {result, rate_reset} = fetch_asset(ctx, rel.installer.id, part, max)

    out =
      with :ok <- result,
           {:ok, %File.Stat{size: size}} when size <= max <- File.stat(part),
           {:ok, got} <- hash_file(part) do
        cond do
          got != sha ->
            File.rm(part)
            Logger.warning("updates: #{rel.version} installer hash mismatch; deleted")
            %{status: %{status | state: "failed", download_error: "hash_mismatch"}}

          File.rename(part, final) != :ok ->
            File.rm(part)
            Logger.warning("updates: can't rename the #{rel.version} installer")
            %{status: %{status | download_error: "offline"}}

          true ->
            Logger.info("updates: #{rel.version} downloaded (#{size} bytes) and verified")
            cleanup_older(ctx.dir, rel.v)
            %{status: ready(status, final, sha), verified: verified(rel, sha, final)}
        end
      else
        {:error, reason}
        when is_atom(reason) and
               reason in [:offline, :tls, :too_large, :bad_release, :rate_limited] ->
          File.rm(part)
          download_failed(reason, rel, ctx, status)

        {:ok, %File.Stat{}} ->
          File.rm(part)
          download_failed(:too_large, rel, ctx, status)

        other ->
          File.rm(part)
          Logger.warning("updates: can't read the downloaded installer: #{inspect(other)}")
          %{status: %{status | download_error: "offline"}}
      end

    Map.put_new(out, :rate_reset, rate_reset)
  end

  defp download_failed(reason, rel, ctx, status) do
    case reason do
      :tls ->
        Logger.info(
          "updates: #{rel.version} found, but it can't be downloaded securely " <>
            "(TLS refused or curl.exe missing); offering the release page"
        )

        %{
          status: %{status | download_error: "tls"},
          tls_refused: %{version: rel.version, ssl: Icons.ssl_version(), at: ctx.now.()}
        }

      :too_large ->
        Logger.warning("updates: #{rel.version} download over its size cap; deleted")
        %{status: %{status | state: "failed", download_error: "too_large"}}

      :bad_release ->
        %{status: %{status | state: "failed", download_error: "bad_release"}}

      :rate_limited ->
        %{status: %{status | download_error: "rate_limited"}}

      _offline ->
        Logger.info("updates: #{rel.version} download failed (network)")
        %{status: %{status | download_error: "offline"}}
    end
  end

  defp ready(status, path, sha),
    do: %{
      status
      | state: "ready",
        installer_path: Icons.native_path(path),
        sha256: sha,
        download_error: nil
    }

  defp verified(rel, sha, path), do: %{version: rel.version, sha: sha, path: path}

  defp hash_file(path) do
    case File.open(path, [:read, :binary, :raw], fn io ->
           hash_io(io, :crypto.hash_init(:sha256))
         end) do
      {:ok, {:ok, hex}} -> {:ok, hex}
      _ -> :error
    end
  end

  defp hash_io(io, hash) do
    case :file.read(io, 1024 * 1024) do
      {:ok, data} -> hash_io(io, :crypto.hash_update(hash, data))
      :eof -> {:ok, :crypto.hash_final(hash) |> Base.encode16(case: :lower)}
      {:error, _} = e -> e
    end
  end

  # --- Cleanup ----------------------------------------------------------------

  defp cleanup_older(dir, ready_v),
    do: cleanup(dir, fn v, part? -> v < ready_v or (part? and v != ready_v) end)

  # Deletes `Quicksilver-Setup-X.Y.Z.exe[.part]` files for which
  # `drop?.(version, part?)` is true. Nothing else in the folder is touched.
  defp cleanup(dir, drop?) do
    case File.ls(dir) do
      {:ok, names} ->
        for name <- names,
            [a, b, c | part] <- [Regex.run(@file_re, name, capture: :all_but_first)],
            v = {String.to_integer(a), String.to_integer(b), String.to_integer(c)},
            drop?.(v, part != []) do
          case File.rm(Path.join(dir, name)) do
            :ok -> Logger.info("updates: removed old #{name}")
            {:error, reason} -> Logger.info("updates: can't remove #{name}: #{inspect(reason)}")
          end
        end

        :ok

      {:error, _} ->
        :ok
    end
  end

  defp iso(dt), do: dt |> DateTime.truncate(:second) |> DateTime.to_iso8601()
end
