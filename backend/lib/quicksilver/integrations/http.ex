defmodule Quicksilver.Integrations.HTTP do
  @moduledoc """
  The only way the backend makes an external HTTP request (CLAUDE.md rule 3).

  `get_json/2`, `post_json/3`, `get_binary/2` (icons) and `get_stream/4`
  (update installers, streamed to disk):

    1. waits for a slot from `Quicksilver.Integrations.RateLimiter` (requests
       queue, they are never dropped),
    2. sends the project User-Agent (`user_agent/0`, DATA_SOURCES.md), plus
       `accept` (`application/json`, or the caller's for `get_binary/2`) and
       `accept-encoding: gzip`,
    3. hands the response status and headers back to the limiter so it can learn
       the `x-rate-limit-*` policy,
    4. un-gzips the body and decodes the JSON (`get_binary/2` returns it raw).

  The transport is an **adapter** module implementing this behaviour:

    * `Quicksilver.Integrations.HTTP.MintAdapter`: real requests (TLS with
      `verify: :verify_peer` and OTP's `:public_key.cacerts_get/0`).
    * `Quicksilver.Integrations.HTTP.Disabled`: refuses every request. Default
      in the test env and with `QUICKSILVER_OFFLINE=1`.
    * Tests use a fixture adapter that replays recorded responses.

  An adapter is given as `module` or `{module, adapter_opts}`.
  """

  alias Quicksilver.Integrations.RateLimiter

  @contact "https://github.com/dxu13UW/Quicksilver"

  # Largest decompressed body when the caller gives no `:max_body`
  # (SECURITY_REVIEW.md #6: a gzip bomb must not OOM the backend). poe.ninja's
  # biggest response (BaseType overview) is ~9 MB of JSON.
  @default_max_inflated 128 * 1024 * 1024

  defmodule Response do
    @moduledoc "A complete HTTP response. Header names are lowercase."
    defstruct status: nil, headers: [], body: ""

    @type t :: %__MODULE__{
            status: non_neg_integer(),
            headers: [{String.t(), String.t()}],
            body: binary()
          }

    @doc "First value of header `name` (case-insensitive), or nil."
    @spec header(t() | [{String.t(), String.t()}], String.t()) :: String.t() | nil
    def header(%__MODULE__{headers: headers}, name), do: header(headers, name)

    def header(headers, name) when is_list(headers) do
      name = String.downcase(name)

      Enum.find_value(headers, fn {k, v} -> if String.downcase(k) == name, do: v end)
    end
  end

  @type headers :: [{String.t(), String.t()}]
  @type adapter :: module() | {module(), keyword()}
  @type error ::
          {:http_status, non_neg_integer()}
          | {:transport, term()}
          | {:decode, term()}
          | {:http_status, non_neg_integer(), term()}
          | {:rate_limited, DateTime.t() | nil}
          | :cancelled
          | :http_disabled

  @callback request(
              method :: String.t(),
              url :: String.t(),
              headers(),
              body :: iodata() | nil,
              opts :: keyword()
            ) :: {:ok, Response.t()} | {:error, term()}

  @doc "Optional streaming (see `get_stream/4` and `HTTP.MintAdapter.stream/6`)."
  @callback stream(
              method :: String.t(),
              url :: String.t(),
              headers(),
              opts :: keyword(),
              acc :: term(),
              fun :: (term(), term() -> {:cont, term()} | {:halt, term()})
            ) :: {:stream_ok, Response.t(), term()} | {:ok, Response.t()} | {:error, term()}

  @optional_callbacks stream: 6

  @doc "The User-Agent sent on every request (DATA_SOURCES.md \"User-Agent\")."
  @spec user_agent() :: String.t()
  def user_agent, do: "Quicksilver/#{Quicksilver.version()} (contact: #{@contact})"

  @doc """
  GETs `url` through the rate limiter and decodes the JSON body.

  Options:
    * `:bucket` (required): rate-limiter bucket, e.g. `:trade_leagues`. One
      bucket per endpoint family; the limiter maps buckets to GGG policies.
    * `:limiter`: limiter server (default `#{inspect(RateLimiter)}`).
    * `:adapter`: see the moduledoc (default from `Quicksilver.Integrations.Config`).
    * `:timeout`: whole-request timeout in ms once a slot is granted (default 30 s).
    * `:acquire`: options for `RateLimiter.acquire/3` (`:check`, `:on_queued`,
      `:max_wait_ms`, `:final`); default `[]`.
    * `:error_body`: when true, non-2xx errors carry the decoded body as
      `{:http_status, status, json | nil}` (the trade API explains a rejected
      query there). Default false: `{:http_status, status}`.
    * `:accept`: the `accept` header (default `application/json`; GitHub's
      API wants `application/vnd.github+json`).
    * `:on_response`: `fun(response)` called in the caller's process with
      every response received (status and headers; the body is not yet
      decoded), also non-2xx ones and redirect hops. For callers that read
      headers the limiter doesn't know, e.g. GitHub's `x-ratelimit-*`.
    * `:redirect_hosts`: follow `301/302/303/307/308` answers, at most
      3 hops, but only to `https` URLs on exactly these hosts (each hop is
      a new rate-limited request in bucket `:redirect_bucket`, default the
      same bucket). A redirect anywhere else is
      `{:error, {:redirect_refused, host}}` and nothing is sent there.
      Without this option a 3xx is `{:error, {:http_status, status}}`.

  Returns `{:ok, json, response}` for a 2xx JSON response, else
  `{:error, reason}` (`t:error/0`). Non-2xx responses are errors; the limiter
  still sees their headers (a 429 pauses the policy). Nothing is retried.
  """
  @spec get_json(String.t(), keyword()) :: {:ok, term(), Response.t()} | {:error, error()}
  def get_json(url, opts),
    do: request(:json, "GET", url, nil, Keyword.get(opts, :accept, "application/json"), opts)

  @doc """
  GETs `url` through the rate limiter and returns the raw body (un-gzipped if
  the server gzipped it), for binary downloads such as currency icons.

  Same options as `get_json/2` (`:error_body` is ignored), plus:
    * `:accept`: the `accept` header (default `"*/*"`).
    * `:max_body`: largest body accepted, in bytes. The adapter applies it to
      the bytes on the wire (default: the adapter's own limit) and the gzip
      inflater to the decompressed body (default #{div(128 * 1024 * 1024, 1024 * 1024)} MiB).
    * `:tls_log_level`: `ssl` log level of this one connection (passed to the
      adapter, see `HTTP.MintAdapter`). Logging only, never verification.

  Returns `{:ok, body, response}` for a 2xx response, else `{:error, reason}`.
  Callers check the content themselves (e.g. PNG magic bytes).
  """
  @spec get_binary(String.t(), keyword()) :: {:ok, binary(), Response.t()} | {:error, error()}
  def get_binary(url, opts) do
    accept = Keyword.get(opts, :accept, "*/*")
    request(:binary, "GET", url, nil, accept, Keyword.put(opts, :error_body, false))
  end

  @doc "POSTs `json` (any `Jason`-encodable term) to `url`. Same options and results as `get_json/2`."
  @spec post_json(String.t(), term(), keyword()) ::
          {:ok, term(), Response.t()} | {:error, error()}
  def post_json(url, json, opts),
    do: request(:json, "POST", url, json, "application/json", opts)

  defp request(format, method, url, json, accept, opts),
    do: request(format, method, url, json, accept, opts, 0)

  defp request(format, method, url, json, accept, opts, hops) do
    case send_request(method, url, request_headers(accept, json, "gzip"), json, opts) do
      {:ok, result} ->
        case redirect(result, opts, hops) do
          {:follow, location, opts} ->
            request(format, "GET", location, nil, accept, opts, hops + 1)

          {:error, _} = error ->
            error

          :no ->
            max = Keyword.get(opts, :max_body, @default_max_inflated)
            handle_response(format, result, Keyword.get(opts, :error_body, false), max)
        end

      {:error, _} = error ->
        error
    end
  end

  @max_redirects 3

  @doc """
  GETs `url` through the rate limiter and **streams** a 2xx body to `fun`
  instead of keeping it in memory (installer downloads).

  `fun.(chunk, acc)` returns `{:cont, acc}` or `{:halt, reason}`; it is only
  called for a 2xx response, in the caller's process. The request asks for
  `accept-encoding: identity`; a compressed answer is
  `{:error, {:decode, {:content_encoding, enc}}}` before any chunk is passed.

  Options as for `get_binary/2` (`:accept`, `:bucket`, `:limiter`,
  `:adapter`, `:acquire`, `:on_response`, `:redirect_hosts`,
  `:redirect_bucket`, `:tls_log_level`), plus:
    * `:timeout`: longest wait for the next bytes, ms (default 30 s).
    * `:total_timeout`: whole transfer, ms (default 30 min).

  The rate-limit slot is held until the transfer ends. Returns
  `{:ok, acc, response}` (`response.body` is `""`), `{:error, {:halted, reason}}`
  when `fun` stopped it, or `{:error, reason}` as for `get_binary/2`.

  Adapters without a `stream/6` function (test fixtures) are called with
  `request/5` and the whole body is passed as one chunk.
  """
  @spec get_stream(String.t(), keyword(), acc, (binary(), acc -> {:cont, acc} | {:halt, term()})) ::
          {:ok, acc, Response.t()} | {:error, error() | {:halted, term()}}
        when acc: term()
  def get_stream(url, opts, acc, fun), do: stream(url, opts, acc, fun, 0)

  defp stream(url, opts, acc, fun, hops) do
    accept = Keyword.get(opts, :accept, "*/*")
    headers = request_headers(accept, nil, "identity")

    case send_request("GET", url, headers, nil, Keyword.put(opts, :stream, {acc, fun})) do
      {:ok, result} ->
        case redirect(result, opts, hops) do
          {:follow, location, opts} -> stream(location, opts, acc, fun, hops + 1)
          {:error, _} = error -> error
          :no -> stream_result(result)
        end

      {:error, _} = error ->
        error
    end
  end

  defp stream_result({:stream_ok, %Response{} = resp, acc}), do: {:ok, acc, resp}
  defp stream_result({:error, {:halted, _}} = e), do: e
  defp stream_result({:error, {:decode, _}} = e), do: e

  defp stream_result(result) do
    with {:ok, resp} <- normalize_result(result),
         :ok <- check_status(resp, false, 0) do
      # A 2xx on the stream path always comes back as :stream_ok.
      {:error, {:transport, :unexpected_result}}
    end
  end

  defp request_headers(accept, json, encoding) do
    headers = [
      {"user-agent", user_agent()},
      {"accept", accept},
      {"accept-encoding", encoding}
    ]

    if json == nil, do: headers, else: headers ++ [{"content-type", "application/json"}]
  end

  # One request through the limiter. `{:ok, adapter_result}` once a slot was
  # granted (the result may itself be an error), else the limiter's error.
  defp send_request(method, url, headers, json, opts) do
    bucket = Keyword.fetch!(opts, :bucket)
    limiter = Keyword.get(opts, :limiter, RateLimiter)

    {adapter, adapter_opts} =
      normalize_adapter(
        Keyword.get_lazy(opts, :adapter, &Quicksilver.Integrations.Config.http_adapter/0)
      )

    adapter_opts = Keyword.put_new(adapter_opts, :timeout, Keyword.get(opts, :timeout, 30_000))

    adapter_opts =
      Keyword.merge(adapter_opts, Keyword.take(opts, [:max_body, :tls_log_level, :total_timeout]))

    body = if json == nil, do: nil, else: Jason.encode_to_iodata!(json)

    case RateLimiter.acquire(limiter, bucket, Keyword.get(opts, :acquire, [])) do
      {:ok, ticket} ->
        result =
          try do
            case Keyword.fetch(opts, :stream) do
              {:ok, {acc, fun}} -> adapter_stream(adapter, adapter_opts, url, headers, acc, fun)
              :error -> adapter.request(method, url, headers, body, adapter_opts)
            end
          catch
            kind, reason -> {:error, {:transport, {kind, reason}}}
          end

        RateLimiter.release(limiter, ticket, outcome(result))
        notify(result, opts)
        {:ok, result}

      {:error, :cancelled} ->
        {:error, :cancelled}

      {:error, {:wait_too_long, until}} ->
        {:error, {:rate_limited, until}}
    end
  end

  # The adapter's own streaming if it has one, else one chunk from request/5.
  defp adapter_stream(adapter, adapter_opts, url, headers, acc, fun) do
    Code.ensure_loaded(adapter)

    result =
      if function_exported?(adapter, :stream, 6) do
        adapter.stream("GET", url, headers, adapter_opts, acc, stream_guard(fun))
      else
        case adapter.request("GET", url, headers, nil, adapter_opts) do
          {:ok, %Response{status: s} = resp} when s in 200..299 ->
            case stream_guard(fun).({:headers, resp.headers}, acc) do
              {:cont, acc} ->
                case fun.(resp.body, acc) do
                  {:cont, acc} -> {:stream_ok, %{resp | body: ""}, acc}
                  {:halt, reason} -> {:error, {:halted, reason}}
                end

              {:halt, reason} ->
                {:error, {:halted, reason}}
            end

          other ->
            other
        end
      end

    case result do
      {:error, {:halted, {:content_encoding, enc}}} ->
        {:error, {:decode, {:content_encoding, enc}}}

      other ->
        other
    end
  end

  # Adapters call the guard once with `{:headers, headers}` of a 2xx response
  # before the first chunk: a compressed body is refused there.
  defp stream_guard(fun) do
    fn
      {:headers, headers}, acc ->
        case headers |> Response.header("content-encoding") |> normalize_encoding() do
          enc when enc in [nil, "identity"] -> {:cont, acc}
          enc -> {:halt, {:content_encoding, enc}}
        end

      chunk, acc ->
        fun.(chunk, acc)
    end
  end

  defp notify(result, opts) do
    with {:ok, fun} <- Keyword.fetch(opts, :on_response),
         {:ok, %Response{} = resp} <- response_of(result) do
      fun.(resp)
    end

    :ok
  end

  defp response_of({:ok, %Response{} = resp}), do: {:ok, resp}
  defp response_of({:stream_ok, %Response{} = resp, _acc}), do: {:ok, resp}
  defp response_of(_), do: :none

  defp redirect({:ok, %Response{status: s} = resp}, opts, hops)
       when s in [301, 302, 303, 307, 308] do
    case Keyword.fetch(opts, :redirect_hosts) do
      :error ->
        :no

      {:ok, hosts} ->
        if hops >= @max_redirects do
          {:error, {:transport, :too_many_redirects}}
        else
          case check_location(Response.header(resp, "location"), hosts) do
            {:ok, location} ->
              bucket = Keyword.get(opts, :redirect_bucket, Keyword.fetch!(opts, :bucket))
              {:follow, location, Keyword.put(opts, :bucket, bucket)}

            error ->
              error
          end
        end
    end
  end

  defp redirect(_result, _opts, _hops), do: :no

  # A redirect target is accepted only as an absolute `https` URL on port 443
  # of exactly one of `hosts`, without user info, made of printable ASCII
  # (no spaces, quotes or backslashes: it may be handed to another program as
  # one argument). It is returned unchanged (signed URLs must stay byte-exact).
  defp check_location(location, hosts) when is_binary(location) do
    uri = URI.parse(location)

    if location =~ ~r/\A[\x21-\x7e]+\z/ and not String.contains?(location, ["\"", "\\"]) and
         uri.scheme == "https" and is_binary(uri.host) and uri.host in hosts and
         uri.userinfo == nil and uri.port == 443 and
         String.starts_with?(location, "https://" <> uri.host <> "/"),
       do: {:ok, location},
       else: {:error, {:redirect_refused, uri.host}}
  end

  defp check_location(_location, _hosts), do: {:error, {:redirect_refused, nil}}

  @doc """
  One GET through the rate limiter that **must** answer with a redirect
  (`301/302/303/307/308`); the redirect is not followed. Returns
  `{:ok, location}` when the `location` passes the same check as
  `:redirect_hosts` in `get_json/2` (https, port 443, exactly one of
  `:redirect_hosts`, printable ASCII, returned byte-exact), else
  `{:error, {:redirect_refused, host}}`. A 2xx answer is
  `{:error, {:not_redirected, status}}`, other statuses `{:error, {:http_status, s}}`.
  The body is read up to `:max_body` (default 64 KiB) and dropped.

  Options as for `get_binary/2` (`:redirect_hosts` required). Used for
  GitHub release assets, whose bytes are then fetched by `HTTP.Curl`.
  """
  @spec get_redirect(String.t(), keyword()) :: {:ok, String.t()} | {:error, term()}
  def get_redirect(url, opts) do
    hosts = Keyword.fetch!(opts, :redirect_hosts)
    accept = Keyword.get(opts, :accept, "*/*")
    opts = Keyword.put_new(opts, :max_body, 64 * 1024)

    case send_request("GET", url, request_headers(accept, nil, "identity"), nil, opts) do
      {:ok, {:ok, %Response{status: s} = resp}} when s in [301, 302, 303, 307, 308] ->
        check_location(Response.header(resp, "location"), hosts)

      {:ok, result} ->
        with {:ok, resp} <- normalize_result(result),
             :ok <- check_status(resp, false, 0) do
          {:error, {:not_redirected, resp.status}}
        end

      {:error, _} = error ->
        error
    end
  end

  @doc """
  Runs `fun` while holding a rate-limiter slot in `opts[:bucket]` (with
  `:limiter` and `:acquire` as for `get_json/2`), for transfers made by
  another program (`HTTP.Curl`). `fun` returns `{result, outcome}`, `outcome`
  as for `RateLimiter.release/3` (`{:response, status, headers}` or `:error`).
  Returns `result`, or the limiter's error (`{:error, :cancelled}`,
  `{:error, {:rate_limited, until}}`).
  """
  @spec with_slot(keyword(), (-> {term(), RateLimiter.outcome()})) :: term()
  def with_slot(opts, fun) do
    limiter = Keyword.get(opts, :limiter, RateLimiter)
    bucket = Keyword.fetch!(opts, :bucket)

    case RateLimiter.acquire(limiter, bucket, Keyword.get(opts, :acquire, [])) do
      {:ok, ticket} ->
        {result, outcome} =
          try do
            fun.()
          catch
            kind, reason ->
              RateLimiter.release(limiter, ticket, :error)
              :erlang.raise(kind, reason, __STACKTRACE__)
          end

        RateLimiter.release(limiter, ticket, outcome)
        result

      {:error, :cancelled} ->
        {:error, :cancelled}

      {:error, {:wait_too_long, until}} ->
        {:error, {:rate_limited, until}}
    end
  end

  defp handle_response(:binary, result, _error_body?, max) do
    with {:ok, %Response{} = resp} <- normalize_result(result),
         :ok <- check_status(resp, false, max),
         {:ok, body} <- decompress(resp, max) do
      {:ok, body, %{resp | body: body}}
    end
  end

  defp handle_response(:json, result, error_body?, max) do
    with {:ok, %Response{} = resp} <- normalize_result(result),
         :ok <- check_status(resp, error_body?, max),
         {:ok, body} <- decompress(resp, max),
         {:ok, json} <- decode(body) do
      {:ok, json, %{resp | body: body}}
    end
  end

  @doc "Short plain-language description of an error, for `Health` details."
  @spec describe_error(term()) :: String.t()
  def describe_error({:http_status, status}), do: "HTTP #{status}"
  def describe_error({:http_status, status, _body}), do: "HTTP #{status}"
  def describe_error({:rate_limited, _}), do: "rate limited"
  def describe_error(:cancelled), do: "cancelled"
  def describe_error({:transport, :timeout}), do: "network timeout"
  def describe_error({:transport, :body_too_large}), do: "response too large"
  def describe_error({:transport, {:tls_alert, _}}), do: "TLS handshake refused"
  def describe_error({:redirect_refused, _}), do: "redirect to an unexpected host"
  def describe_error({:halted, _}), do: "download stopped"
  def describe_error({:transport, _}), do: "network error"
  def describe_error({:decode, _}), do: "unexpected response"
  def describe_error(:http_disabled), do: "network access disabled"
  def describe_error(:unsupported_type), do: "type not supported by source"
  def describe_error(:league_not_covered), do: "no data for this league"
  def describe_error(:bad_shape), do: "unexpected response"
  def describe_error(:no_divine_rate), do: "unexpected response"
  def describe_error({:task_crash, _}), do: "internal error"
  def describe_error(_), do: "request failed"

  # --- Helpers ----------------------------------------------------------------

  defp normalize_adapter({mod, adapter_opts}) when is_atom(mod), do: {mod, adapter_opts}
  defp normalize_adapter(mod) when is_atom(mod), do: {mod, []}

  defp outcome({:ok, %Response{status: s, headers: h}}), do: {:response, s, h}
  defp outcome({:stream_ok, %Response{status: s, headers: h}, _acc}), do: {:response, s, h}
  defp outcome(_), do: :error

  defp normalize_result({:ok, %Response{}} = ok), do: ok
  defp normalize_result({:error, :http_disabled}), do: {:error, :http_disabled}
  defp normalize_result({:error, {:transport, _}} = e), do: e
  defp normalize_result({:error, reason}), do: {:error, {:transport, reason}}

  defp check_status(%Response{status: s}, _, _max) when s in 200..299, do: :ok
  defp check_status(%Response{status: s}, false, _max), do: {:error, {:http_status, s}}

  defp check_status(%Response{status: s} = resp, true, max) do
    json =
      with {:ok, body} <- decompress(resp, max),
           {:ok, json} <- decode(body) do
        json
      else
        _ -> nil
      end

    {:error, {:http_status, s, json}}
  end

  defp decompress(resp, max) do
    case resp |> Response.header("content-encoding") |> normalize_encoding() do
      nil ->
        {:ok, resp.body}

      "identity" ->
        {:ok, resp.body}

      "gzip" ->
        gunzip_capped(resp.body, max)

      other ->
        {:error, {:decode, {:content_encoding, other}}}
    end
  end

  @doc false
  # Inflates gzip `data` in bounded chunks (`:zlib.safeInflate/2`) and gives up
  # as soon as the output passes `max` bytes, so a gzip bomb costs at most
  # `max` plus one chunk of memory. Over the cap: `{:transport, :body_too_large}`,
  # the same error the adapter gives for a too-large wire body. Truncated or
  # corrupt input: `{:decode, {:gzip, reason}}` (`inflateEnd/1` raises
  # `data_error` when the stream did not reach its end).
  @spec gunzip_capped(binary(), non_neg_integer()) :: {:ok, binary()} | {:error, error()}
  def gunzip_capped(data, max) do
    z = :zlib.open()

    try do
      :ok = :zlib.inflateInit(z, 31)
      inflate_loop(z, :zlib.safeInflate(z, data), [], 0, max)
    catch
      kind, reason -> {:error, {:decode, {:gzip, {kind, reason}}}}
    after
      :zlib.close(z)
    end
  end

  defp inflate_loop(z, {tag, out}, acc, size, max) do
    size = size + IO.iodata_length(out)

    cond do
      size > max ->
        {:error, {:transport, :body_too_large}}

      tag == :continue ->
        inflate_loop(z, :zlib.safeInflate(z, []), [acc | out], size, max)

      tag == :finished ->
        :ok = :zlib.inflateEnd(z)
        {:ok, IO.iodata_to_binary([acc | out])}
    end
  end

  defp normalize_encoding(nil), do: nil
  defp normalize_encoding(v), do: v |> String.trim() |> String.downcase()

  # `strings: :copy`: decoded strings must not be sub-binaries of the body, or
  # a few kept fields would pin a multi-MB poe.ninja response in memory.
  defp decode(body) do
    case Jason.decode(body, strings: :copy) do
      {:ok, json} -> {:ok, json}
      {:error, e} -> {:error, {:decode, e}}
    end
  end
end
