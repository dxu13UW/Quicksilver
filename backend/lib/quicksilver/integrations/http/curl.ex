defmodule Quicksilver.Integrations.HTTP.Curl do
  @moduledoc """
  `Quicksilver.Integrations.HTTP.Download` with Windows' built-in `curl.exe`
  (owner decision 2026-12-13). curl uses Schannel and the Windows certificate
  store, which accept GitHub's release-asset host; OTP 27.2 refuses it
  (DATA_SOURCES.md "Implementation (update checker)"). Used **only** for
  update installer downloads; every other request stays in Mint.

  Rules:

    * The executable is `%SystemRoot%\\System32\\curl.exe`, an absolute path
      (never `PATH`). Missing → `{:error, :tls}` (the PROTOCOL fallback:
      `available` + `download_error: "tls"`), nothing is run.
    * Started with an argument list, no shell (`System.cmd/3`). `-q` first, so
      no `.curlrc` is read; `CURL_CA_BUNDLE`, `SSL_CERT_FILE`,
      `SSL_CERT_DIR` and `CURL_HOME` are removed from its environment.
    * HTTPS only (`--proto =https`), TLS 1.2 or later, **no redirects**
      (no `-L`, `--max-redirs 0`): the URL was resolved and checked by
      `HTTP.get_redirect/2`, and any answer other than `200` is a failure.
    * `--max-filesize <cap>`, `--max-time` (`:total_timeout_ms`, default
      600 s), `--connect-timeout` (`:timeout_ms`), the project User-Agent,
      `-o <dest>`. The caller still checks size and SHA-256 afterwards.
    * The transfer holds a slot in the rate limiter (`HTTP.with_slot/2`,
      bucket `opts[:bucket]`).

  Exit codes: 6, 7, 28, 52, 55, 56 → `:offline`; 35, 60 → `:tls`;
  63 → `:too_large`; 22 (HTTP ≥ 400) → `:rate_limited` for 403/429, else
  `:bad_release`; 0 with a status other than 200 (e.g. a redirect) →
  `:bad_release`; anything else → `:offline`. On any error `dest` is deleted.
  """

  @behaviour Quicksilver.Integrations.HTTP.Download

  require Logger

  alias Quicksilver.Integrations.HTTP

  @doc "`%SystemRoot%\\\\System32\\\\curl.exe` (`C:\\\\Windows` if `SystemRoot` is unset)."
  @spec default_path() :: String.t()
  def default_path do
    root =
      case System.get_env("SystemRoot") do
        r when is_binary(r) and r != "" -> r
        _ -> "C:\\Windows"
      end

    Path.join([root, "System32", "curl.exe"])
  end

  @impl true
  def download(url, dest, opts) do
    exe = Keyword.get_lazy(opts, :curl_path, &default_path/0)

    if File.regular?(exe) do
      File.mkdir_p(Path.dirname(dest))

      result =
        HTTP.with_slot(opts, fn ->
          {out, code} = run(exe, args(url, dest, opts))
          status = parse_status(out)
          outcome = if status, do: {:response, status, []}, else: :error
          {classify(code, status, out), outcome}
        end)

      case result do
        :ok ->
          :ok

        {:error, {:rate_limited, _}} ->
          File.rm(dest)
          {:error, :rate_limited}

        {:error, :cancelled} ->
          File.rm(dest)
          {:error, :offline}

        {:error, reason} ->
          File.rm(dest)
          {:error, reason}
      end
    else
      Logger.info("updates: #{exe} not found; can't download the installer")
      {:error, :tls}
    end
  end

  @doc false
  def args(url, dest, opts) do
    max = Keyword.fetch!(opts, :max_bytes)
    total_s = div(Keyword.get(opts, :total_timeout_ms, 600_000), 1000)
    connect_s = max(div(Keyword.get(opts, :timeout_ms, 30_000), 1000), 1)

    [
      "-q",
      "--proto",
      "=https",
      "--tlsv1.2",
      "--max-redirs",
      "0",
      "-f",
      "-sS",
      "--max-filesize",
      Integer.to_string(max),
      "--max-time",
      Integer.to_string(max(total_s, 1)),
      "--connect-timeout",
      Integer.to_string(connect_s),
      "-A",
      HTTP.user_agent(),
      "-w",
      "\n%{http_code}",
      "-o",
      dest,
      url
    ]
  end

  defp run(exe, args) do
    System.cmd(exe, args,
      stderr_to_stdout: true,
      env: [
        {"CURL_CA_BUNDLE", nil},
        {"SSL_CERT_FILE", nil},
        {"SSL_CERT_DIR", nil},
        {"CURL_HOME", nil}
      ]
    )
  catch
    kind, reason -> {"#{kind}: #{inspect(reason)}", -1}
  end

  # `-w "\n%{http_code}"`: the last line is the HTTP status (000 if none).
  defp parse_status(out) do
    case out |> String.trim_trailing() |> String.split("\n") |> List.last() |> Integer.parse() do
      {s, ""} when s in 100..599 -> s
      _ -> nil
    end
  end

  @doc false
  def classify(0, 200, _out), do: :ok

  def classify(0, status, _out) do
    Logger.warning("updates: download answered HTTP #{inspect(status)}; refused")
    {:error, :bad_release}
  end

  def classify(code, status, out) do
    Logger.info("updates: curl exit #{code}: #{out |> String.trim() |> String.slice(0, 200)}")

    cond do
      code in [6, 7, 28, 52, 55, 56] -> {:error, :offline}
      code in [35, 60] -> {:error, :tls}
      code == 63 -> {:error, :too_large}
      code == 22 and status in [403, 429] -> {:error, :rate_limited}
      code == 22 -> {:error, :bad_release}
      true -> {:error, :offline}
    end
  end
end
