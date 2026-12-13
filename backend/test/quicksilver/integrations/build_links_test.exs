defmodule Quicksilver.Integrations.BuildLinksTest do
  # PROTOCOL "Builds: Path of Building" (build.load source "link");
  # DATA_SOURCES.md "pobb.in and pastebin.com". Synthetic responses only: the
  # code below is a made-up zlib+base64 string, not someone's build.
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :capture_log
  @moduletag :tmp_dir

  alias Quicksilver.Integrations.{BuildLinks, HTTP}

  @code "eNpLyc9VKEotLs0pKcpMzwMAMgAGFQ=="
  @pobb_raw "https://pobb.in/AbC_12-x/raw"
  @paste_raw "https://pastebin.com/raw/Xy9z"

  defp text(body, status \\ 200),
    do: %HTTP.Response{status: status, headers: [{"content-type", "text/plain"}], body: body}

  defp start_links(ctx, routes, opts \\ []) do
    b = start_base(routes, ctx.tmp_dir)
    name = :"links_#{System.unique_integer([:positive])}"

    start_supervised!(
      {BuildLinks,
       Keyword.merge([name: name, http: b.http, task_sup: b.task_sup, gap_ms: 0], opts)},
      id: name
    )

    Map.put(b, :links, name)
  end

  describe "Urls.build_link_raw/1" do
    test "accepts pobb.in and pastebin links" do
      assert Urls.build_link_raw("https://pobb.in/AbC_12-x") == {:pobbin, @pobb_raw}
      assert Urls.build_link_raw("  https://POBB.in/AbC_12-x\n") == {:pobbin, @pobb_raw}
      assert Urls.build_link_raw("https://pastebin.com/Xy9z") == {:pastebin, @paste_raw}
      assert Urls.build_link_raw("https://pastebin.com/raw/Xy9z") == {:pastebin, @paste_raw}
      assert Urls.build_link_raw("https://pobb.in:443/a") == {:pobbin, "https://pobb.in/a/raw"}

      long = String.duplicate("a", 40)
      assert {:pobbin, _} = Urls.build_link_raw("https://pobb.in/" <> long)
    end

    test "rejects everything else" do
      for link <- [
            "http://pobb.in/abc",
            "https://pobb.in/",
            "https://pobb.in/abc/raw",
            "https://pobb.in/abc/",
            "https://pobb.in/abc?x=1",
            "https://pobb.in/abc#frag",
            "https://pobb.in:8443/abc",
            "https://user@pobb.in/abc",
            "https://user:pw@pastebin.com/abc",
            "https://evil.pobb.in/abc",
            "https://pobb.in.evil.com/abc",
            "https://www.pastebin.com/abc",
            "https://pastebin.com/raw/",
            "https://pastebin.com/u/someone/abc",
            "https://pobb.in/" <> String.duplicate("a", 41),
            "https://pobb.in/a.b",
            "https://pobb.in/%2e%2e",
            "https://pobb.in/../x",
            "file:///C:/x",
            "pobb.in/abc",
            "",
            nil,
            42
          ] do
        assert Urls.build_link_raw(link) == nil, "accepted #{inspect(link)}"
      end
    end
  end

  test "fetches the raw code, strips whitespace, caches it", ctx do
    b = start_links(ctx, %{@pobb_raw => text("  " <> @code <> "\r\n")})

    assert BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x") == {:ok, @code}
    assert BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x") == {:ok, @code}
    assert requested_urls(b) == [@pobb_raw]

    [{"GET", _, headers}] = FixtureHTTP.requests(b.adapter)
    assert {"user-agent", HTTP.user_agent()} in headers
  end

  test "both pastebin forms share one fetch and cache entry; wrapped pastes are joined", ctx do
    {a, z} = String.split_at(@code, 10)
    b = start_links(ctx, %{@paste_raw => text(a <> "\n" <> z <> "\n")})

    assert BuildLinks.fetch(b.links, "https://pastebin.com/Xy9z") == {:ok, @code}
    assert BuildLinks.fetch(b.links, "https://pastebin.com/raw/Xy9z") == {:ok, @code}
    assert requested_urls(b) == [@paste_raw]
  end

  test "unsupported links send nothing", ctx do
    b = start_links(ctx, %{})
    assert BuildLinks.fetch(b.links, "https://example.com/abc") == {:error, :unsupported_link}
    assert BuildLinks.fetch(b.links, "https://pobb.in:8080/abc") == {:error, :unsupported_link}
    assert requested_urls(b) == []
  end

  test "maps upstream failures and does not cache them", ctx do
    b =
      start_links(ctx, %{
        @pobb_raw => [
          text(~s({"code":404,"message":"The requested 'paste' does not exist"}), 404),
          text("<!DOCTYPE html><html>"),
          {:error, :econnrefused},
          text("", 200),
          text(@code)
        ]
      })

    link = "https://pobb.in/AbC_12-x"
    assert BuildLinks.fetch(b.links, link) == {:error, :not_found}
    assert BuildLinks.fetch(b.links, link) == {:error, :bad_response}
    assert BuildLinks.fetch(b.links, link) == {:error, :unavailable}
    assert BuildLinks.fetch(b.links, link) == {:error, :bad_response}
    assert BuildLinks.fetch(b.links, link) == {:ok, @code}
    assert length(requested_urls(b)) == 5
  end

  test "a body over 512 KiB is :too_large (gzip bomb capped)", ctx do
    big = :zlib.gzip(String.duplicate("A", 512 * 1024 + 1))

    resp = %HTTP.Response{
      status: 200,
      headers: [{"content-type", "text/plain"}, {"content-encoding", "gzip"}],
      body: big
    }

    b = start_links(ctx, %{@pobb_raw => resp})
    assert BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x") == {:error, :too_large}
  end

  test "a 429 is :rate_limited and pauses the host", ctx do
    resp = %HTTP.Response{status: 429, headers: [{"retry-after", "120"}], body: ""}
    b = start_links(ctx, %{@pobb_raw => resp}, max_wait_ms: 100)

    assert BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x") == {:error, :rate_limited}
    # The next request would wait 120 s > max_wait: refused without being sent.
    assert BuildLinks.fetch(b.links, "https://pobb.in/Other") == {:error, :rate_limited}
    assert requested_urls(b) == [@pobb_raw]
  end

  test "offline: :offline", ctx do
    b = start_links(ctx, %{}, http: [adapter: HTTP.Disabled])
    _ = b
    assert BuildLinks.fetch(b.links, "https://pobb.in/abc") == {:error, :offline}
  end

  test "concurrent calls for one link share one request", ctx do
    b = start_links(ctx, %{@pobb_raw => {:gate, self(), text(@code)}})

    tasks =
      for _ <- 1..4,
          do: Task.async(fn -> BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x") end)

    assert_receive {:fixture_gate, pid, _}, 2_000
    Process.sleep(50)
    send(pid, :open)

    assert Task.await_many(tasks) == List.duplicate({:ok, @code}, 4)
    assert requested_urls(b) == [@pobb_raw]
  end

  test "requests to one host are at least gap_ms apart; other hosts aren't held up", ctx do
    test_pid = self()

    stamp = fn spec ->
      {:gate, test_pid, spec}
    end

    b =
      start_links(
        ctx,
        %{
          "https://pobb.in/a/raw" => stamp.(text(@code)),
          "https://pobb.in/b/raw" => stamp.(text(@code)),
          @paste_raw => stamp.(text(@code))
        },
        gap_ms: 300
      )

    t0 = System.monotonic_time(:millisecond)

    tasks =
      for l <- ["a", "b"],
          do: Task.async(fn -> BuildLinks.fetch(b.links, "https://pobb.in/" <> l) end)

    paste = Task.async(fn -> BuildLinks.fetch(b.links, "https://pastebin.com/Xy9z") end)

    arrivals =
      for _ <- 1..3 do
        assert_receive {:fixture_gate, pid, url}, 2_000
        send(pid, :open)
        {url, System.monotonic_time(:millisecond) - t0}
      end
      |> Map.new()

    assert Enum.all?(Task.await_many([paste | tasks]), &match?({:ok, _}, &1))
    assert arrivals[@paste_raw] < 250
    first = min(arrivals["https://pobb.in/a/raw"], arrivals["https://pobb.in/b/raw"])
    second = max(arrivals["https://pobb.in/a/raw"], arrivals["https://pobb.in/b/raw"])
    assert second - first >= 250
  end

  test "cached codes expire after ttl", ctx do
    now = :counters.new(1, [])
    clock = fn -> :counters.get(now, 1) end
    b = start_links(ctx, %{@pobb_raw => text(@code)}, clock: clock, ttl_s: 10, gap_ms: 0)

    assert {:ok, _} = BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x")
    :counters.add(now, 1, 9_000)
    assert {:ok, _} = BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x")
    assert length(requested_urls(b)) == 1
    :counters.add(now, 1, 2_000)
    assert {:ok, _} = BuildLinks.fetch(b.links, "https://pobb.in/AbC_12-x")
    assert length(requested_urls(b)) == 2
  end
end
