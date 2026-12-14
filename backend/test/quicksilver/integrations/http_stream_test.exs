defmodule Quicksilver.Integrations.HTTPStreamTest do
  # HTTP.get_stream/4 over the real Mint adapter, against a one-shot HTTP/1.1
  # server on 127.0.0.1 (no external network).
  use ExUnit.Case, async: true

  alias Quicksilver.Integrations.{HTTP, RateLimiter}
  alias Quicksilver.Integrations.HTTP.MintAdapter

  setup do
    limiter = start_supervised!({RateLimiter, name: nil, health: :none})
    %{limiter: limiter}
  end

  # Serves one response. `parts` are written in order; with `ack: true` each
  # part after the first is written only once the test has sent `:ack`
  # (from the stream callback), so two body chunks can never arrive together.
  defp serve(parts, ack \\ false) do
    {:ok, listen} = :gen_tcp.listen(0, [:binary, active: false, ip: {127, 0, 0, 1}])
    {:ok, port} = :inet.port(listen)
    test = self()

    server =
      spawn_link(fn ->
        {:ok, sock} = :gen_tcp.accept(listen)
        {:ok, req} = :gen_tcp.recv(sock, 0, 5_000)
        send(test, {:request, req})

        parts
        |> Enum.with_index()
        |> Enum.each(fn {p, i} ->
          if ack and i > 0 do
            receive do
              :ack -> :ok
            after
              5_000 -> exit(:no_ack)
            end
          end

          _ = :gen_tcp.send(sock, p)
        end)

        # Wait for the client to close (or a timeout) before closing.
        :gen_tcp.recv(sock, 0, 2_000)
        :gen_tcp.close(sock)
        :gen_tcp.close(listen)
      end)

    {"http://127.0.0.1:#{port}/file", server}
  end

  # Headers plus the first 1000-byte chunk in one write, then one write per chunk.
  defp ok_response(body, extra \\ "") do
    [<<first::binary-size(1000), rest::binary>>] = [body]

    ["HTTP/1.1 200 OK\r\ncontent-length: #{byte_size(body)}\r\n#{extra}\r\n" <> first] ++
      for <<chunk::binary-size(1000) <- rest>>, do: chunk
  end

  defp opts(l), do: [bucket: :stream_test, limiter: l, adapter: MintAdapter, timeout: 5_000]

  test "a 2xx body arrives in chunks, with identity encoding and the User-Agent", %{limiter: l} do
    body = :binary.copy("0123456789", 1000)
    {url, server} = serve(ok_response(body), true)

    collect = fn chunk, {n, acc} ->
      send(server, :ack)
      {:cont, {n + 1, [acc | chunk]}}
    end

    assert {:ok, {n, data}, %HTTP.Response{status: 200, body: ""}} =
             HTTP.get_stream(url, opts(l), {0, []}, collect)

    assert IO.iodata_to_binary(data) == body
    # Ten writes, each sent only after the previous chunk reached the
    # callback: at least ten callback calls (a write may arrive split).
    assert n >= 10
    assert_received {:request, req}
    assert req =~ "accept-encoding: identity"
    assert req =~ "user-agent: " <> HTTP.user_agent()
  end

  test "the callback can stop the transfer", %{limiter: l} do
    {url, _} = serve(ok_response(:binary.copy("x", 10_000)))

    assert {:error, {:halted, :too_large}} =
             HTTP.get_stream(url, opts(l), 0, fn c, n ->
               if n + byte_size(c) > 2_500,
                 do: {:halt, :too_large},
                 else: {:cont, n + byte_size(c)}
             end)
  end

  test "a non-2xx answer never reaches the callback", %{limiter: l} do
    {url, _} = serve(["HTTP/1.1 404 Not Found\r\ncontent-length: 3\r\n\r\nnop"])
    fun = fn _, _ -> flunk("callback called") end
    assert {:error, {:http_status, 404}} = HTTP.get_stream(url, opts(l), nil, fun)
  end

  test "a compressed answer is refused before any chunk", %{limiter: l} do
    {url, _} = serve(ok_response(:binary.copy("x", 1000), "content-encoding: gzip\r\n"))
    fun = fn _, _ -> flunk("callback called") end

    assert {:error, {:decode, {:content_encoding, "gzip"}}} =
             HTTP.get_stream(url, opts(l), nil, fun)
  end
end
