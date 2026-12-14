defmodule Quicksilver.Integrations.IconsTest do
  # PLAN Stretch "Currency icons"; PROTOCOL icons.update; NFR-MNT-1 (recorded
  # fixtures only, no network). COMPLIANCE: no 4xx storms, GGG artwork never
  # committed (the "PNGs" here are synthetic bytes in a per-test temp dir).
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :capture_log
  @moduletag :tmp_dir

  alias Quicksilver.Integrations
  alias Quicksilver.Integrations.{HTTP, Icons, Leagues, Parser, PoeNinja, PubSub}

  # Synthetic: the PNG signature plus filler. Not an image, not GGG art.
  @png <<0x89, "PNG", 0x0D, 0x0A, 0x1A, 0x0A, "synthetic test bytes">>
  @kept ["chaos", "divine", "alch", "alt"]

  defp png_response(body \\ @png),
    do: %HTTP.Response{status: 200, headers: [{"content-type", "image/png"}], body: body}

  # The recorded Currency overview with `items` cut down to @kept (core.items
  # keeps chaos + divine), so a round asks for exactly 4 icons.
  defp currency_fixture(extra \\ []) do
    trim = fn body ->
      Map.update!(body, "items", fn items -> Enum.filter(items, &(&1["id"] in @kept)) end)
    end

    {:fixture, "ninja_exchange_currency_covens", Keyword.merge([body: trim], extra)}
  end

  defp sources do
    {_, _, body} = FixtureHTTP.load("ninja_exchange_currency_covens")
    body |> Parser.exchange_images() |> Enum.filter(&(&1.id in @kept)) |> Map.new(&{&1.id, &1})
  end

  defp url(id), do: sources()[id].url

  defp routes(image_routes) do
    Map.merge(
      %{
        Urls.trade_leagues() => {:fixture, "trade_leagues"},
        Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
        Urls.poe_ninja_exchange_overview("Covens", "Currency") => currency_fixture()
      },
      image_routes
    )
  end

  defp all_ok, do: Map.new(@kept, &{url(&1), png_response()})

  defp stack(ctx, routes) do
    b = start_base(routes, ctx.tmp_dir)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, types: [{:exchange, "Currency"}])
    Map.put(b, :icons_dir, Path.join(ctx.tmp_dir, "icons"))
  end

  defp start_icons(b, opts \\ []) do
    name = :"icons_#{System.unique_integer([:positive])}"

    opts =
      Keyword.merge(
        [
          name: name,
          pubsub: b.pubsub,
          ninja: b.ninja,
          task_sup: b.task_sup,
          http: b.http,
          dir: b.icons_dir,
          request_gap_ms: 0
        ],
        opts
      )

    start_supervised!({Icons, opts}, id: name)
    name
  end

  defp www_image_requests(b),
    do:
      b.adapter
      |> FixtureHTTP.requests()
      |> Enum.filter(&String.starts_with?(elem(&1, 1), "https://www.pathofexile.com/gen/"))

  defp image_requests(b),
    do:
      b.adapter |> FixtureHTTP.requests() |> Enum.filter(&String.contains?(elem(&1, 1), "poecdn"))

  test "downloads every currency icon, chaos included, after the rates arrive", ctx do
    b = stack(ctx, routes(all_ok()))
    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000

    assert Enum.map(list, & &1.id) |> Enum.sort() == Enum.sort(@kept)
    chaos = Enum.find(list, &(&1.id == "chaos"))
    assert chaos.name == "Chaos Orb"
    assert chaos.path == Icons.native_path(Path.join(b.icons_dir, "chaos.png"))
    assert File.read!(Path.join(b.icons_dir, "chaos.png")) == @png
    assert Path.type(chaos.path) == :absolute
    assert Icons.list(icons) == list
    # Sorted by name.
    assert Enum.map(list, & &1.name) == Enum.sort(Enum.map(list, & &1.name))

    # One request per icon, from the CDN, with the project User-Agent.
    reqs = image_requests(b)
    assert length(reqs) == 4

    for {"GET", "https://web.poecdn.com/gen/image/" <> _, headers} <- reqs do
      assert {"user-agent", HTTP.user_agent()} in headers
      assert {"accept", "image/png"} in headers
    end

    # Only one push per round, not per file.
    refute_receive {Quicksilver.Integrations, :icons, _}, 100

    # No temp files left behind; the index names every icon.
    files = File.ls!(b.icons_dir) |> Enum.sort()
    assert files == Enum.sort(["index.json" | Enum.map(@kept, &(&1 <> ".png"))])

    assert %{"icons" => %{"chaos" => %{"name" => "Chaos Orb"}}} =
             Jason.decode!(File.read!(Path.join(b.icons_dir, "index.json")))
  end

  test "later rounds download nothing again and send no push", ctx do
    b = stack(ctx, routes(all_ok()))
    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000

    Icons.refresh(icons)
    PubSub.broadcast(b.pubsub, :rates, :rates, %{})
    refute_receive {Quicksilver.Integrations, :icons, _}, 200
    assert length(image_requests(b)) == 4
  end

  test "cached files are reused after a restart (no download)", ctx do
    b = stack(ctx, routes(all_ok()))
    PubSub.subscribe(b.pubsub, :icons)
    first = start_icons(b)
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    stop_supervised!(first)

    second = start_icons(b)
    # Listed straight from disk, before any round.
    assert Icons.list(second) == list
    Icons.refresh(second)
    refute_receive {Quicksilver.Integrations, :icons, _}, 200
    assert length(image_requests(b)) == 4
  end

  test "a file already on disk without an index entry is adopted, not downloaded", ctx do
    b = stack(ctx, routes(all_ok()))
    File.mkdir_p!(b.icons_dir)
    File.write!(Path.join(b.icons_dir, "chaos.png"), @png)
    # Not a PNG: replaced by a download.
    File.write!(Path.join(b.icons_dir, "divine.png"), "garbage")
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert length(list) == 4
    urls = Enum.map(image_requests(b), &elem(&1, 1))
    refute url("chaos") in urls
    assert url("divine") in urls
    assert File.read!(Path.join(b.icons_dir, "divine.png")) == @png
  end

  test "a 404 or a non-PNG body is not asked for again this session", ctx do
    image_routes =
      Map.merge(all_ok(), %{
        url("alch") => %HTTP.Response{status: 404, headers: [], body: "not found"},
        url("alt") => png_response("<html>not an image</html>")
      })

    b = stack(ctx, routes(image_routes))
    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert Enum.map(list, & &1.id) |> Enum.sort() == ["chaos", "divine"]
    refute File.exists?(Path.join(b.icons_dir, "alt.png"))

    Icons.refresh(icons)
    Icons.refresh(icons)
    _ = Icons.list(icons)
    Process.sleep(100)
    urls = Enum.map(image_requests(b), &elem(&1, 1))
    assert Enum.count(urls, &(&1 == url("alch"))) == 1
    assert Enum.count(urls, &(&1 == url("alt"))) == 1
  end

  test "a 503 or network error stops the round; the next round retries", ctx do
    # Request order follows the overview: chaos, divine (core), then items.
    image_routes =
      Map.merge(all_ok(), %{
        url("divine") => [%HTTP.Response{status: 503, headers: [], body: ""}, png_response()]
      })

    b = stack(ctx, routes(image_routes))
    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert Enum.map(list, & &1.id) == ["chaos"]
    # Nothing after the 503 was requested.
    assert length(image_requests(b)) == 2

    Icons.refresh(icons)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert length(list) == 4
    assert length(image_requests(b)) == 5
  end

  test "offline (HTTP disabled): nothing is saved, nothing pushed, no crash", ctx do
    b = stack(ctx, routes(all_ok()))
    PubSub.subscribe(b.pubsub, :icons)

    icons =
      start_icons(b, http: [adapter: HTTP.Disabled, limiter: b.limiter])

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    refute_receive {Quicksilver.Integrations, :icons, _}, 200
    assert Icons.list(icons) == []
  end

  test "a changed image URL for a cached id is downloaded once more", ctx do
    b = stack(ctx, routes(all_ok()))
    File.mkdir_p!(b.icons_dir)
    File.write!(Path.join(b.icons_dir, "chaos.png"), "old")

    File.write!(
      Path.join(b.icons_dir, "index.json"),
      Jason.encode!(%{
        "version" => 1,
        "icons" => %{
          "chaos" => %{"name" => "Chaos Orb", "url" => "https://web.poecdn.com/old.png"}
        }
      })
    )

    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)
    assert [%{id: "chaos"}] = Icons.list(icons)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
    assert File.read!(Path.join(b.icons_dir, "chaos.png")) == @png
  end

  test "a CDN TLS failure switches to www.pathofexile.com for the session", ctx do
    tls = {:error, {:tls_alert, {:unsupported_certificate, ~c"key_usage_mismatch"}}}
    cdn = Map.new(@kept, &{url(&1), tls})

    www =
      Map.new(@kept, &{Urls.poe_image_mirror(url(&1)), png_response()})
      |> Map.put(Urls.poe_image_mirror(url("alt")), [
        %HTTP.Response{status: 503, headers: [], body: ""},
        png_response()
      ])

    b = stack(ctx, routes(Map.merge(cdn, www)))
    PubSub.subscribe(b.pubsub, :icons)
    icons = start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert length(list) == 3

    urls = Enum.map(image_requests(b) ++ www_image_requests(b), &elem(&1, 1))
    # One CDN attempt (the handshake failed, nothing was sent), then www only.
    assert Enum.count(urls, &String.starts_with?(&1, "https://web.poecdn.com/")) == 1
    assert Enum.count(urls, &String.starts_with?(&1, "https://www.pathofexile.com/gen/")) == 4

    # The next round stays on www (alt got a 503 above).
    Icons.refresh(icons)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert length(list) == 4
    urls = Enum.map(image_requests(b) ++ www_image_requests(b), &elem(&1, 1))
    assert Enum.count(urls, &String.starts_with?(&1, "https://web.poecdn.com/")) == 1
    assert Enum.count(urls, &String.starts_with?(&1, "https://www.pathofexile.com/gen/")) == 5
  end

  # --- Remembered CDN refusal (index.json "cdn_tls") ----------------------------

  defp write_cdn_record(b, days_ago, ssl) do
    File.mkdir_p!(b.icons_dir)
    at = DateTime.add(DateTime.utc_now(), -days_ago * 86_400) |> DateTime.to_iso8601()

    File.write!(
      Path.join(b.icons_dir, "index.json"),
      Jason.encode!(%{
        "version" => 1,
        "icons" => %{},
        "cdn_tls" => %{"refused_at" => at, "ssl" => ssl}
      })
    )
  end

  defp cdn_record(b),
    do: Jason.decode!(File.read!(Path.join(b.icons_dir, "index.json")))["cdn_tls"]

  defp cdn_count(b),
    do:
      Enum.count(image_requests(b), &String.starts_with?(elem(&1, 1), "https://web.poecdn.com/"))

  defp www_ok, do: Map.new(@kept, &{Urls.poe_image_mirror(url(&1)), png_response()})

  test "a CDN refusal is saved in index.json with the ssl version", ctx do
    tls = {:error, {:tls_alert, {:unsupported_certificate, ~c"key_usage_mismatch"}}}
    b = stack(ctx, routes(Map.merge(Map.new(@kept, &{url(&1), tls}), www_ok())))
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
    assert %{"refused_at" => at, "ssl" => ssl} = cdn_record(b)
    assert ssl == Icons.ssl_version()
    assert {:ok, dt, _} = DateTime.from_iso8601(at)
    assert DateTime.diff(DateTime.utc_now(), dt) < 60
  end

  test "within the window (same ssl), downloads skip the CDN entirely, across restarts", ctx do
    # The CDN routes would succeed: proof that it isn't contacted at all.
    b = stack(ctx, routes(Map.merge(all_ok(), www_ok())))
    write_cdn_record(b, 6, Icons.ssl_version())
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, list}, 2_000
    assert length(list) == 4
    assert cdn_count(b) == 0
    assert length(www_image_requests(b)) == 4
    # Still remembered (the CDN wasn't tested, so nothing to clear).
    assert %{"ssl" => _} = cdn_record(b)
  end

  test "after the window the CDN is probed once; if it answers, the record is cleared", ctx do
    b = stack(ctx, routes(Map.merge(all_ok(), www_ok())))
    write_cdn_record(b, 8, Icons.ssl_version())
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
    assert cdn_count(b) == 4
    assert www_image_requests(b) == []
    assert cdn_record(b) == nil
  end

  test "after the window, a refused probe renews the record and falls back once", ctx do
    tls = {:error, {:tls_alert, {:unsupported_certificate, ~c"key_usage_mismatch"}}}
    b = stack(ctx, routes(Map.merge(Map.new(@kept, &{url(&1), tls}), www_ok())))
    write_cdn_record(b, 8, Icons.ssl_version())
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
    assert cdn_count(b) == 1
    assert length(www_image_requests(b)) == 4
    assert {:ok, dt, _} = DateTime.from_iso8601(cdn_record(b)["refused_at"])
    assert DateTime.diff(DateTime.utc_now(), dt) < 60
  end

  test "a different ssl version re-probes the CDN even inside the window", ctx do
    b = stack(ctx, routes(Map.merge(all_ok(), www_ok())))
    write_cdn_record(b, 1, "0.0.0-older")
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b)

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
    assert cdn_count(b) == 4
    assert cdn_record(b) == nil
  end

  test "CDN requests ask for a quiet ssl log on that connection only; www requests don't", ctx do
    test_pid = self()

    probe =
      {Quicksilver.Integrations.IconsTest.OptsSpy,
       pid: test_pid,
       tls: url("chaos"),
       ok: Map.new(@kept, &{Urls.poe_image_mirror(url(&1)), png_response()})}

    b = stack(ctx, routes(%{}))
    PubSub.subscribe(b.pubsub, :icons)
    start_icons(b, http: [adapter: probe, limiter: b.limiter])

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :icons, _}, 10_000
    assert_received {:adapter_opts, "https://web.poecdn.com/" <> _, cdn_opts}
    assert cdn_opts[:tls_log_level] == :error

    for {"https://www.pathofexile.com/" <> _, opts} <- drain_opts() do
      refute Keyword.has_key?(opts, :tls_log_level)
    end
  end

  defp drain_opts(acc \\ []) do
    receive do
      {:adapter_opts, url, opts} -> drain_opts([{url, opts} | acc])
    after
      0 -> acc
    end
  end

  test "file names are sanitised" do
    assert Icons.file_name("chaos") == "chaos.png"
    assert Icons.file_name("orb-of_x2") == "orb-of_x2.png"
    assert Icons.file_name("/../evil/") =~ ~r/^____evil__[0-9a-f]{8}\.png$/
    refute Icons.file_name("/../evil/") =~ "/"
    refute Icons.file_name("a\\b") =~ "\\"
    assert Icons.file_name("Chaos") != Icons.file_name("chaos")
    assert Icons.file_name("con") =~ ~r/^con_[0-9a-f]{8}\.png$/
    assert Icons.file_name("") =~ ~r/^_[0-9a-f]{8}\.png$/
  end

  test "image paths resolve only to web.poecdn.com" do
    assert Urls.poe_cdn_image("/gen/image/abc/x.png") ==
             "https://web.poecdn.com/gen/image/abc/x.png"

    assert Urls.poe_cdn_image("https://web.poecdn.com/a.png") == "https://web.poecdn.com/a.png"
    assert Urls.poe_cdn_image("//evil.example/a.png") == nil
    assert Urls.poe_cdn_image("https://evil.example/a.png") == nil
    assert Urls.poe_cdn_image("http://web.poecdn.com/a.png") == nil
    assert Urls.poe_cdn_image("https://web.poecdn.com.evil.example/a.png") == nil
    assert Urls.poe_cdn_image(nil) == nil
    assert Urls.poe_cdn_image("relative.png") == nil

    assert Urls.poe_image_mirror("https://web.poecdn.com/gen/image/x/y.png") ==
             "https://www.pathofexile.com/gen/image/x/y.png"

    assert Urls.poe_image_mirror("https://evil.example/gen/image/x/y.png") == nil
    assert Urls.poe_image_mirror(nil) == nil
  end

  test "the recorded Currency overview names chaos first, with CDN URLs" do
    {_, _, body} = FixtureHTTP.load("ninja_exchange_currency_covens")
    [chaos, divine | rest] = Parser.exchange_images(body)

    assert %{id: "chaos", name: "Chaos Orb", url: "https://web.poecdn.com/gen/image/" <> _} =
             chaos

    assert divine.id == "divine"
    # core.items and items overlap (chaos, divine): one entry per id.
    ids = Enum.map([chaos, divine | rest], & &1.id)
    assert ids == Enum.uniq(ids)
    assert length(ids) == 106
    assert Parser.exchange_images(%{"lines" => []}) == []
    assert Parser.exchange_images(nil) == []
  end

  test "the facade allows the :icons topic" do
    assert :ok = Integrations.subscribe(:icons)
    assert :ok = Integrations.unsubscribe(:icons)
  end
end

defmodule Quicksilver.Integrations.IconsTest.OptsSpy do
  @moduledoc false
  # Test adapter: reports the adapter options of every request to `:pid`;
  # the `:tls` URL fails the TLS handshake, `:ok` URLs answer from the map.
  @behaviour Quicksilver.Integrations.HTTP

  @impl true
  def request(_method, url, _headers, _body, opts) do
    send(opts[:pid], {:adapter_opts, url, opts})

    cond do
      url == opts[:tls] -> {:error, {:tls_alert, {:unsupported_certificate, ~c"spy"}}}
      resp = opts[:ok][url] -> {:ok, resp}
      true -> {:error, {:no_route, url}}
    end
  end
end

defmodule Quicksilver.Integrations.IconsLogTest do
  # Not async: it raises the Icons module's log level to :info (the test
  # env's global level is :warning) and captures the log.
  use Quicksilver.IntegrationsCase, async: false
  @moduletag :tmp_dir

  import ExUnit.CaptureLog
  require Logger

  alias Quicksilver.Integrations.{HTTP, Icons, Leagues, Parser, PoeNinja, PubSub}

  @png <<0x89, "PNG", 0x0D, 0x0A, 0x1A, 0x0A, "synthetic test bytes">>
  @kept ["chaos", "divine", "alch", "alt"]

  setup do
    Logger.put_module_level(Icons, :info)
    on_exit(fn -> Logger.delete_module_level(Icons) end)
  end

  test "the CDN fallback is one plain info line per probe, not a warning, not per icon", ctx do
    {_, _, body} = FixtureHTTP.load("ninja_exchange_currency_covens")
    sources = body |> Parser.exchange_images() |> Enum.filter(&(&1.id in @kept))
    tls = {:error, {:tls_alert, {:unsupported_certificate, ~c"key_usage_mismatch"}}}
    ok = %HTTP.Response{status: 200, headers: [], body: @png}

    trim = fn b -> Map.update!(b, "items", &Enum.filter(&1, fn i -> i["id"] in @kept end)) end

    routes =
      Map.merge(
        %{
          Urls.trade_leagues() => {:fixture, "trade_leagues"},
          Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
          Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
            {:fixture, "ninja_exchange_currency_covens", body: trim}
        },
        Map.new(sources, &{&1.url, tls})
      )
      |> Map.merge(Map.new(sources, &{Urls.poe_image_mirror(&1.url), ok}))

    b = start_base(routes, ctx.tmp_dir)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, types: [{:exchange, "Currency"}])
    PubSub.subscribe(b.pubsub, :icons)

    log =
      capture_log([level: :info], fn ->
        start_supervised!(
          {Icons,
           name: :icons_log_test,
           pubsub: b.pubsub,
           ninja: b.ninja,
           task_sup: b.task_sup,
           http: b.http,
           dir: Path.join(ctx.tmp_dir, "icons"),
           request_gap_ms: 0}
        )

        assert {:ok, _} = PoeNinja.rates(b.ninja)
        assert_receive {Quicksilver.Integrations, :icons, _}, 2_000
        Logger.flush()
      end)

    line =
      "icons: web.poecdn.com's certificate chain isn't accepted by this Erlang version " <>
        "(:unsupported_certificate); downloading icons from www.pathofexile.com instead (same files)"

    assert [_] = Regex.scan(~r/\[info\] icons: web\.poecdn\.com's certificate chain/, log)
    assert log =~ line
    refute log =~ ~r/\[(warning|error)\][^\n]*(certificate|TLS|poecdn)/
  end
end
