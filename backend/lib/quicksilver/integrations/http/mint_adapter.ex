defmodule Quicksilver.Integrations.HTTP.MintAdapter do
  @moduledoc """
  Real HTTP transport on top of `Mint` (one connection per request).

  Our request volume is a handful per half hour, so connection reuse isn't worth
  the complexity. TLS always verifies the peer against OTP's system CA store
  (`:public_key.cacerts_get/0`); never turn that off. HTTP/1.1 only.

  Options: `:timeout` (ms, whole request including connect; default 30 s),
  `:max_body` (bytes, default 64 MiB; poe.ninja's `BaseType` overview is the
  largest response we know of), `:tls_log_level` (the `ssl` `log_level` of
  **this connection only**, e.g. `:error` to keep OTP's own `[notice] TLS ...
  CLIENT ALERT` line out of the log when a handshake failure is expected;
  default: OTP's). It changes logging only, never verification.

  `stream/6` (for `HTTP.get_stream/4`) passes a 2xx body to a callback chunk
  by chunk instead of collecting it. There `:timeout` is the longest wait for
  the next bytes and `:total_timeout` (default 30 min) the whole transfer.
  """

  @behaviour Quicksilver.Integrations.HTTP

  alias Quicksilver.Integrations.HTTP.Response

  @impl true
  def request(method, url, headers, body, opts) do
    timeout = Keyword.get(opts, :timeout, 30_000)
    max_body = Keyword.get(opts, :max_body, 64 * 1024 * 1024)
    deadline = now() + timeout
    uri = URI.parse(url)

    with {:ok, scheme} <- scheme(uri),
         {:ok, conn} <-
           Mint.HTTP.connect(scheme, uri.host, uri.port,
             mode: :passive,
             protocols: [:http1],
             transport_opts: transport_opts(scheme, timeout, opts[:tls_log_level])
           ) do
      try do
        case Mint.HTTP.request(conn, method, path(uri), headers, body) do
          {:ok, conn, ref} ->
            recv(conn, ref, deadline, max_body, %{status: nil, headers: [], body: [], size: 0})

          {:error, _conn, reason} ->
            {:error, {:transport, reason}}
        end
      after
        Mint.HTTP.close(conn)
      end
    else
      {:error, %{reason: reason}} -> {:error, {:transport, reason}}
      {:error, reason} -> {:error, {:transport, reason}}
    end
  end

  @doc """
  Streams the response. For a 2xx answer `fun` is called once with
  `{:headers, headers}` and then with each body chunk; it returns
  `{:cont, acc}` or `{:halt, reason}` (→ `{:error, {:halted, reason}}`, the
  connection is closed at once). Returns `{:stream_ok, response, acc}` for a
  2xx (empty `body`), `{:ok, response}` for anything else (body discarded,
  at most 1 MiB read), or `{:error, {:transport, reason}}`.
  """
  @impl true
  def stream(method, url, headers, opts, acc, fun) do
    idle = Keyword.get(opts, :timeout, 30_000)
    deadline = now() + Keyword.get(opts, :total_timeout, 30 * 60_000)
    uri = URI.parse(url)

    with {:ok, scheme} <- scheme(uri),
         {:ok, conn} <-
           Mint.HTTP.connect(scheme, uri.host, uri.port,
             mode: :passive,
             protocols: [:http1],
             transport_opts: transport_opts(scheme, idle, opts[:tls_log_level])
           ) do
      try do
        case Mint.HTTP.request(conn, method, path(uri), headers, nil) do
          {:ok, conn, ref} ->
            st = %{status: nil, headers: [], pass: nil, acc: acc, fun: fun, skipped: 0}
            srecv(conn, ref, idle, deadline, st)

          {:error, _conn, reason} ->
            {:error, {:transport, reason}}
        end
      after
        Mint.HTTP.close(conn)
      end
    else
      {:error, %{reason: reason}} -> {:error, {:transport, reason}}
      {:error, reason} -> {:error, {:transport, reason}}
    end
  end

  @max_skipped 1024 * 1024

  defp srecv(conn, ref, idle, deadline, st) do
    remaining = deadline - now()

    if remaining <= 0 do
      {:error, {:transport, :timeout}}
    else
      case Mint.HTTP.recv(conn, 0, min(idle, remaining)) do
        {:ok, conn, responses} -> shandle(responses, conn, ref, idle, deadline, st)
        {:error, _conn, %{reason: :timeout}, _} -> {:error, {:transport, :timeout}}
        {:error, _conn, reason, _} -> {:error, {:transport, reason}}
      end
    end
  end

  defp shandle([], conn, ref, idle, deadline, st), do: srecv(conn, ref, idle, deadline, st)

  defp shandle([{:status, ref, s} | rest], conn, ref, i, d, st),
    do: shandle(rest, conn, ref, i, d, %{st | status: s})

  defp shandle([{:headers, ref, h} | rest], conn, ref, i, d, st) do
    h = Enum.map(h, fn {k, v} -> {String.downcase(k), v} end)
    shandle(rest, conn, ref, i, d, %{st | headers: st.headers ++ h})
  end

  defp shandle([{:data, ref, data} | rest], conn, ref, i, d, st) do
    with {:ok, st} <- decide(st) do
      if st.pass do
        case st.fun.(data, st.acc) do
          {:cont, acc} -> shandle(rest, conn, ref, i, d, %{st | acc: acc})
          {:halt, reason} -> {:error, {:halted, reason}}
        end
      else
        skipped = st.skipped + byte_size(data)

        if skipped > @max_skipped,
          do: {:error, {:transport, :body_too_large}},
          else: shandle(rest, conn, ref, i, d, %{st | skipped: skipped})
      end
    end
  end

  defp shandle([{:done, ref} | _], _conn, ref, _i, _d, st) do
    with {:ok, st} <- decide(st) do
      resp = %Response{status: st.status, headers: st.headers, body: ""}
      if st.pass, do: {:stream_ok, resp, st.acc}, else: {:ok, resp}
    end
  end

  defp shandle([{:error, ref, reason} | _], _conn, ref, _i, _d, _st),
    do: {:error, {:transport, reason}}

  defp shandle([_other | rest], conn, ref, i, d, st), do: shandle(rest, conn, ref, i, d, st)

  # On the first body bytes (or the end): a 2xx is passed to the callback,
  # which sees the headers first; anything else is discarded.
  defp decide(%{pass: nil, status: s} = st) when s in 200..299 do
    case st.fun.({:headers, st.headers}, st.acc) do
      {:cont, acc} -> {:ok, %{st | pass: true, acc: acc}}
      {:halt, reason} -> {:error, {:halted, reason}}
    end
  end

  defp decide(%{pass: nil} = st), do: {:ok, %{st | pass: false}}
  defp decide(st), do: {:ok, st}

  defp scheme(%URI{scheme: "https", host: h}) when is_binary(h), do: {:ok, :https}
  defp scheme(%URI{scheme: "http", host: h}) when is_binary(h), do: {:ok, :http}
  defp scheme(uri), do: {:error, {:bad_url, URI.to_string(uri)}}

  defp transport_opts(:https, timeout, log_level) do
    opts = [timeout: timeout, verify: :verify_peer, cacerts: :public_key.cacerts_get()]
    if log_level, do: opts ++ [log_level: log_level], else: opts
  end

  defp transport_opts(:http, timeout, _log_level), do: [timeout: timeout]

  defp path(%URI{path: p, query: q}) do
    p = if p in [nil, ""], do: "/", else: p
    if q, do: p <> "?" <> q, else: p
  end

  defp recv(conn, ref, deadline, max_body, acc) do
    remaining = deadline - now()

    if remaining <= 0 do
      {:error, {:transport, :timeout}}
    else
      case Mint.HTTP.recv(conn, 0, remaining) do
        {:ok, conn, responses} ->
          handle(responses, conn, ref, deadline, max_body, acc)

        {:error, _conn, %{reason: :timeout}, _} ->
          {:error, {:transport, :timeout}}

        {:error, _conn, reason, _} ->
          {:error, {:transport, reason}}
      end
    end
  end

  defp handle([], conn, ref, deadline, max_body, acc),
    do: recv(conn, ref, deadline, max_body, acc)

  defp handle([{:status, ref, s} | rest], conn, ref, d, m, acc),
    do: handle(rest, conn, ref, d, m, %{acc | status: s})

  defp handle([{:headers, ref, h} | rest], conn, ref, d, m, acc) do
    h = Enum.map(h, fn {k, v} -> {String.downcase(k), v} end)
    handle(rest, conn, ref, d, m, %{acc | headers: acc.headers ++ h})
  end

  defp handle([{:data, ref, data} | rest], conn, ref, d, m, acc) do
    size = acc.size + byte_size(data)

    if size > m,
      do: {:error, {:transport, :body_too_large}},
      else: handle(rest, conn, ref, d, m, %{acc | body: [acc.body | data], size: size})
  end

  defp handle([{:done, ref} | _], _conn, ref, _d, _m, acc) do
    {:ok,
     %Response{status: acc.status, headers: acc.headers, body: IO.iodata_to_binary(acc.body)}}
  end

  defp handle([{:error, ref, reason} | _], _conn, ref, _d, _m, _acc),
    do: {:error, {:transport, reason}}

  defp handle([_other | rest], conn, ref, d, m, acc), do: handle(rest, conn, ref, d, m, acc)

  defp now, do: System.monotonic_time(:millisecond)
end
