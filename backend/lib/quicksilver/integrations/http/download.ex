defmodule Quicksilver.Integrations.HTTP.Download do
  @moduledoc """
  Downloads one URL to a file (update installers, `Quicksilver.Integrations.Updates`).

  Two implementations:

    * `Quicksilver.Integrations.HTTP.Curl`: Windows' own `curl.exe`
      (Schannel, Windows certificate store). The default outside tests,
      because OTP 27.2 refuses GitHub's release-asset host (DATA_SOURCES.md
      "Implementation (update checker)").
    * `Quicksilver.Integrations.HTTP.Download.Mint`: `HTTP.get_stream/4`
      (the test default, with the fixture adapter).

  `download(url, dest, opts)` writes the body to `dest` and returns `:ok`,
  or deletes `dest` and returns `{:error, reason}` with `reason` one of
  `:offline`, `:tls`, `:too_large`, `:bad_release` (HTTP error, redirect,
  unexpected answer) or `:rate_limited`. Redirects are **never** followed:
  the caller has already resolved and checked the final URL
  (`HTTP.get_redirect/2`).

  Options (both): `:max_bytes` (required), `:bucket` (rate-limiter bucket),
  `:limiter`, `:timeout_ms` (connect / idle), `:total_timeout_ms`; Mint also
  takes `:adapter`, Curl `:curl_path`.
  """

  @type reason :: :offline | :tls | :too_large | :bad_release | :rate_limited
  @callback download(url :: String.t(), dest :: Path.t(), opts :: keyword()) ::
              :ok | {:error, reason()}

  defmodule Mint do
    @moduledoc "`HTTP.Download` over `HTTP.get_stream/4` (see `Quicksilver.Integrations.HTTP.Download`)."
    @behaviour Quicksilver.Integrations.HTTP.Download

    alias Quicksilver.Integrations.HTTP

    @impl true
    def download(url, dest, opts) do
      max = Keyword.fetch!(opts, :max_bytes)

      http =
        opts
        |> Keyword.take([:bucket, :limiter, :adapter, :acquire])
        |> Keyword.merge(
          accept: "application/octet-stream",
          timeout: Keyword.get(opts, :timeout_ms, 30_000),
          total_timeout: Keyword.get(opts, :total_timeout_ms, 600_000),
          max_body: max,
          tls_log_level: :error
        )

      result =
        with :ok <- File.mkdir_p(Path.dirname(dest)),
             {:ok, io} <- File.open(dest, [:write, :binary, :raw]) do
          try do
            HTTP.get_stream(url, http, 0, fn chunk, size ->
              size = size + byte_size(chunk)

              cond do
                size > max -> {:halt, :too_large}
                :file.write(io, chunk) == :ok -> {:cont, size}
                true -> {:halt, :disk}
              end
            end)
          after
            File.close(io)
          end
        else
          {:error, _} -> {:error, {:halted, :disk}}
        end

      case result do
        {:ok, _size, _resp} ->
          :ok

        {:error, reason} ->
          File.rm(dest)
          {:error, classify(reason)}
      end
    end

    defp classify({:halted, :too_large}), do: :too_large
    defp classify({:transport, :body_too_large}), do: :too_large
    defp classify({:transport, {:tls_alert, _}}), do: :tls
    defp classify({:rate_limited, _}), do: :rate_limited
    defp classify({:http_status, s}) when s in [403, 429], do: :rate_limited
    defp classify({:http_status, s}) when s in 300..499, do: :bad_release
    defp classify({:decode, _}), do: :bad_release
    defp classify(_), do: :offline
  end
end
