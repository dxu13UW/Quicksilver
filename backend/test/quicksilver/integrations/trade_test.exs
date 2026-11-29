defmodule Quicksilver.Integrations.TradeTest do
  # PLAN I3. PC-4 (one search + one fetch per check), PC-6 (queue, don't fail;
  # observable wait), PC-8 (kill switch), NFR-API-1 (429 locks the policy),
  # NFR-API-2 (single client path, User-Agent), NFR-API-3 (caches and TTLs),
  # NFR-API-4 (no automatic retries). Recorded responses only
  # (test/fixtures/integrations/trade_*.json, recorded 2026-11-23).
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :capture_log
  @moduletag :tmp_dir

  alias Quicksilver.Integrations.{HTTP, Trade}

  @league "Covens"
  @query %{
    "query" => %{
      "status" => %{"option" => "online"},
      "type" => "Two-Stone Ring",
      "filters" => %{"type_filters" => %{"filters" => %{"rarity" => %{"option" => "rare"}}}}
    }
  }
  @query2 put_in(@query, ["query", "type"], "Amethyst Ring")

  # A small window so a second search must wait about a second (example
  # values; the limiter only ever uses what the headers say).
  @tight_search [
    {"x-rate-limit-ip", "1:1:60"},
    {"x-rate-limit-ip-state", "1:1:0"}
  ]

  setup ctx do
    {_, _, search} = FixtureHTTP.load("trade_search_covens")
    ids = Enum.take(search["result"], 10)

    %{
      search_id: search["id"],
      ids: ids,
      fetch_url: Urls.trade_fetch(ids, search["id"]),
      dir: ctx.tmp_dir
    }
  end

  defp routes(ctx, overrides \\ %{}) do
    Map.merge(
      %{
        Urls.trade_search(@league) => {:fixture, "trade_search_covens"},
        ctx.fetch_url => {:fixture, "trade_fetch_covens"},
        Urls.trade_data(:stats) => {:fixture, "trade_data_stats"},
        Urls.trade_data(:items) => {:fixture, "trade_data_items"},
        Urls.trade_data(:static) => {:fixture, "trade_data_static"}
      },
      overrides
    )
  end

  defp stack(ctx, overrides \\ %{}, trade_opts \\ []) do
    b = start_base(routes(ctx, overrides), ctx.dir, margin_ms: 0)
    start_trade(b, trade_opts)
    b
  end

  defp trade_api(b), do: health_entry(b.health, "trade_api")

  describe "price check (PC-4)" do
    test "one search + one fetch, normalised listings, trade_url, User-Agent", ctx do
      b = stack(ctx)

      assert {:ok, check} = Trade.price_check(b.trade, @league, @query)
      assert check.league == @league
      assert check.search_id == ctx.search_id
      assert check.total == 10_000
      assert check.cached == false

      assert check.trade_url ==
               "https://www.pathofexile.com/trade/search/Covens/" <> ctx.search_id

      assert length(check.listings) == 10
      assert Enum.map(check.listings, & &1.id) == ctx.ids

      [first | _] = check.listings
      assert first.price == %{amount: 1, currency: "alch", type: "~price"}
      assert %DateTime{} = first.indexed_at

      assert first.item == %{
               name: "Kraken Knuckle",
               type_line: "Two-Stone Ring",
               base_type: "Two-Stone Ring",
               rarity: "rare",
               ilvl: 21,
               identified: true,
               corrupted: false
             }

      # Exactly one search and one fetch; the search body got a default sort.
      assert [{"POST", search_url, headers}, {"GET", fetch_url, _}] =
               FixtureHTTP.requests(b.adapter)

      assert search_url == Urls.trade_search(@league)
      assert fetch_url == ctx.fetch_url
      assert {"user-agent", HTTP.user_agent()} in headers
      assert {"content-type", "application/json"} in headers
      assert [body, nil] = FixtureHTTP.request_bodies(b.adapter)
      assert body == Map.put(@query, "sort", %{"price" => "asc"})

      assert %{status: :ok, last_success: %DateTime{}} =
               eventually(fn -> match?(%{status: :ok}, trade_api(b)) && trade_api(b) end)

      # Both policies were learned from the recorded headers.
      assert %{
               search: %{policy: "trade-search-request-limit"},
               fetch: %{policy: "trade-fetch-request-limit"}
             } =
               Trade.status(b.trade)
    end

    test "drops seller account and character names, whisper and stash", ctx do
      b = stack(ctx)
      assert {:ok, check} = Trade.price_check(b.trade, @league, @query)

      dump = inspect(check, limit: :infinity, printable_limit: :infinity)

      for secret <- ["SellerAccount", "SellerCharacter", "whisper", "account", "stash", "note"] do
        refute dump =~ secret, "#{secret} leaked into the normalised result"
      end

      for l <- check.listings do
        assert Map.keys(l) |> Enum.sort() == [:id, :indexed_at, :item, :price]
      end
    end

    test "results are cached for the search TTL (NFR-API-3)", ctx do
      b = stack(ctx)
      assert {:ok, %{cached: false}} = Trade.price_check(b.trade, @league, @query)

      assert {:ok, %{cached: true, listings: listings}} =
               Trade.price_check(b.trade, @league, @query)

      assert length(listings) == 10
      assert length(FixtureHTTP.requests(b.adapter)) == 2
    end

    test "a search with no results makes no fetch", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) =>
            {:fixture, "trade_search_covens", body: &%{&1 | "result" => [], "total" => 0}}
        })

      assert {:ok, %{total: 0, listings: []}} = Trade.price_check(b.trade, @league, @query)
      assert length(FixtureHTTP.requests(b.adapter)) == 1
    end

    test "fetch takes at most 10 ids", ctx do
      b = stack(ctx)

      assert {:error, :too_many_ids} =
               Trade.fetch(b.trade, List.duplicate("x", 11), ctx.search_id)

      assert FixtureHTTP.requests(b.adapter) == []
    end
  end

  test "registers trade_api as idle and requests nothing on its own (NFR-API-4)", ctx do
    b = stack(ctx)
    assert %{status: :idle, last_success: nil} = eventually(fn -> trade_api(b) end)
    Process.sleep(50)
    assert FixtureHTTP.requests(b.adapter) == []
  end

  describe "kill switch (PC-8)" do
    test "off: no requests at all, :disabled, health says so", ctx do
      b = start_base(routes(ctx), ctx.dir)
      :ok = Quicksilver.Settings.put(b.settings, "trade_api_enabled", false)
      start_trade(b)

      refute Trade.enabled?(b.trade)
      assert {:error, :disabled} = Trade.price_check(b.trade, @league, @query)
      assert {:error, :disabled} = Trade.search(b.trade, @league, @query)
      assert {:error, :disabled} = Trade.fetch(b.trade, ctx.ids, ctx.search_id)
      assert {:error, :disabled} = Trade.static_data(b.trade, :stats)
      assert FixtureHTTP.requests(b.adapter) == []

      assert %{status: :idle, detail: "Turned off in settings"} =
               eventually(fn ->
                 match?(%{detail: "Turned off" <> _}, trade_api(b)) && trade_api(b)
               end)

      # Turning it back on takes effect on the next call.
      :ok = Quicksilver.Settings.put(b.settings, "trade_api_enabled", true)
      assert {:ok, _} = Trade.search(b.trade, @league, @query)
    end

    test "trade-site links for the fallback" do
      assert Quicksilver.Integrations.trade_url("Hardcore Covens", "abc") ==
               "https://www.pathofexile.com/trade/search/Hardcore%20Covens/abc"

      assert Quicksilver.Integrations.trade_url("Covens", nil) ==
               "https://www.pathofexile.com/trade/search/Covens"

      url = Quicksilver.Integrations.trade_url("Covens", @query)
      assert "https://www.pathofexile.com/trade/search/Covens?q=" <> q = url
      assert q |> URI.decode() |> Jason.decode!() == @query
    end
  end

  describe "rate limits (PC-6, NFR-API-1)" do
    test "a search over the limit queues, notifies position and wait, then runs", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) => {:fixture, "trade_search_covens", headers: @tight_search}
        })

      assert {:ok, _} = Trade.search(b.trade, @league, @query)

      started = System.monotonic_time(:millisecond)

      assert {:ok, %{cached: false}} =
               Trade.search(b.trade, @league, @query2, notify: self(), ref: :c1)

      assert System.monotonic_time(:millisecond) - started >= 900

      assert_received {Quicksilver.Integrations, :trade_queued,
                       %{
                         ref: :c1,
                         request: :search,
                         position: 1,
                         wait_s: wait_s,
                         policy: "trade-search-request-limit"
                       }}

      assert wait_s > 0 and wait_s <= 1.0
      assert length(FixtureHTTP.requests(b.adapter)) == 2
    end

    test "no notification when nothing waits", ctx do
      b = stack(ctx)
      assert {:ok, _} = Trade.price_check(b.trade, @league, @query, notify: self(), ref: :c1)
      refute_received {Quicksilver.Integrations, :trade_queued, _}
    end

    test "a wait longer than :max_wait_s is refused without sending", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) => {:fixture, "trade_search_covens", headers: @tight_search}
        })

      assert {:ok, _} = Trade.search(b.trade, @league, @query)

      assert {:error, {:rate_limited, %DateTime{}}} =
               Trade.search(b.trade, @league, @query2, max_wait_s: 0.2)

      assert length(FixtureHTTP.requests(b.adapter)) == 1
    end

    test "a 429 locks the search policy for Retry-After; no retry", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) =>
            {:fixture, "trade_search_covens",
             status: 429,
             headers: [
               {"retry-after", "120"},
               {"x-rate-limit-ip-state", "6:10:60,6:60:0,6:300:0"}
             ],
             body: %{"error" => %{"code" => 3, "message" => "Rate limit exceeded"}}}
        })

      assert {:error, {:rate_limited, %DateTime{} = until}} =
               Trade.search(b.trade, @league, @query)

      assert DateTime.diff(until, DateTime.utc_now()) in 110..120

      # Locked: the next search is refused at once (120 s > the 60 s default
      # max wait) and nothing is sent.
      assert {:error, {:rate_limited, %DateTime{}}} = Trade.search(b.trade, @league, @query2)
      assert length(FixtureHTTP.requests(b.adapter)) == 1

      assert %{
               status: :down,
               detail: "rate limited (HTTP 429)",
               rate_limit: %{policy: "trade-search-request-limit", restricted_until: %DateTime{}}
             } =
               eventually(fn ->
                 e = trade_api(b)
                 match?(%{status: :down, rate_limit: %{restricted_until: %DateTime{}}}, e) && e
               end)

      # The fetch policy is separate, but a price check needs the search first.
      assert {:error, {:rate_limited, _}} = Trade.price_check(b.trade, @league, @query2)
      assert length(FixtureHTTP.requests(b.adapter)) == 1
    end
  end

  describe "cancel (price.cancel)" do
    test "a queued search is removed before it is sent", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) => {:fixture, "trade_search_covens", headers: @tight_search}
        })

      assert {:ok, _} = Trade.search(b.trade, @league, @query)

      task =
        Task.async(fn ->
          Trade.price_check(b.trade, @league, @query2, notify: self(), ref: :c2)
        end)

      eventually(fn -> Trade.status(b.trade).search.queued == 1 end)
      assert Trade.cancel(b.trade, :c2)
      assert {:error, :cancelled} = Task.await(task)
      assert length(FixtureHTTP.requests(b.adapter)) == 1
      refute Trade.cancel(b.trade, :c2)
    end

    test "cancel while the search is in flight skips the fetch", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) => {:gate, self(), {:fixture, "trade_search_covens"}}
        })

      task = Task.async(fn -> Trade.price_check(b.trade, @league, @query, ref: :c3) end)
      assert_receive {:fixture_gate, http_pid, _url}, 2_000

      assert Trade.cancel(b.trade, :c3)
      send(http_pid, :open)

      assert {:error, :cancelled} = Task.await(task)
      assert [{"POST", _, _}] = FixtureHTTP.requests(b.adapter)
    end

    test "cancel after the fetch was sent returns false", ctx do
      b = stack(ctx, %{ctx.fetch_url => {:gate, self(), {:fixture, "trade_fetch_covens"}}})

      task = Task.async(fn -> Trade.price_check(b.trade, @league, @query, ref: :c4) end)
      assert_receive {:fixture_gate, http_pid, _url}, 2_000

      refute Trade.cancel(b.trade, :c4)
      send(http_pid, :open)
      assert {:ok, %{listings: [_ | _]}} = Task.await(task)
      refute Trade.cancel(b.trade, :c4)
      refute Trade.cancel(b.trade, :unknown)
    end
  end

  describe "errors (NFR-API-4: returned, never retried)" do
    test "a rejected query returns GGG's message and doesn't mark the source down", ctx do
      b =
        stack(ctx, %{
          Urls.trade_search(@league) =>
            {:fixture, "trade_search_covens",
             status: 400, body: %{"error" => %{"code" => 2, "message" => "Unknown stat provided"}}}
        })

      assert {:error, {:rejected, 400, "Unknown stat provided"}} =
               Trade.search(b.trade, @league, @query)

      assert %{status: :idle, detail: "query rejected (HTTP 400)"} =
               eventually(fn -> match?(%{detail: "query" <> _}, trade_api(b)) && trade_api(b) end)
    end

    test "a network error is :unavailable, health down, exactly one attempt", ctx do
      b = stack(ctx, %{Urls.trade_search(@league) => {:error, :econnrefused}})

      assert {:error, :unavailable} = Trade.price_check(b.trade, @league, @query)
      assert length(FixtureHTTP.requests(b.adapter)) == 1

      assert %{status: :down, detail: "network error"} =
               eventually(fn -> match?(%{status: :down}, trade_api(b)) && trade_api(b) end)
    end

    test "an unexpected shape is :bad_response", ctx do
      b = stack(ctx, %{ctx.fetch_url => {:fixture, "trade_fetch_covens", body: %{"nope" => 1}}})
      assert {:error, :bad_response} = Trade.price_check(b.trade, @league, @query)
    end
  end

  describe "static data (lazy, cached, one request in flight)" do
    test "nothing is fetched at start; first need fetches once; then cached", ctx do
      b =
        stack(ctx, %{Urls.trade_data(:stats) => {:gate, self(), {:fixture, "trade_data_stats"}}})

      assert FixtureHTTP.requests(b.adapter) == []

      t1 = Task.async(fn -> Trade.static_data(b.trade, :stats) end)
      assert_receive {:fixture_gate, http_pid, _}, 2_000
      t2 = Task.async(fn -> Trade.static_data(b.trade, :stats) end)
      # Both callers wait on the one request.
      eventually(fn -> length(:sys.get_state(b.trade).static_waiters[:stats]) == 2 end)
      send(http_pid, :open)

      assert {:ok, groups} = Task.await(t1)
      assert {:ok, ^groups} = Task.await(t2)
      assert {:ok, ^groups} = Trade.static_data(b.trade, :stats)
      assert [{"GET", url, _}] = FixtureHTTP.requests(b.adapter)
      assert url == Urls.trade_data(:stats)

      entries = Enum.flat_map(groups, & &1.entries)

      assert %{
               id: "pseudo.pseudo_total_life",
               text: "+# total maximum Life",
               type: "pseudo",
               options: nil
             } in entries

      assert %{options: [%{id: 1, text: "Lesser"} | _]} =
               Enum.find(entries, &(&1.id == "pseudo.pseudo_searing_implicit_tier"))

      assert Enum.map(groups, & &1.id) |> hd() == "pseudo"
    end

    test "items and static (currency ids)", ctx do
      b = stack(ctx)
      assert {:ok, [currency | _]} = Trade.static_data(b.trade, :static)
      assert currency.id == "Currency"

      assert %{id: "alch", text: "Orb of Alchemy"} =
               Enum.find(currency.entries, &(&1.id == "alch"))

      assert {:ok, item_groups} = Trade.static_data(b.trade, :items)
      entries = Enum.flat_map(item_groups, & &1.entries)
      assert Enum.any?(entries, & &1.unique)
      assert Enum.any?(entries, &(not &1.unique and &1.name == nil))
    end

    test "a failed fetch is not retried at once", ctx do
      b = stack(ctx, %{Urls.trade_data(:stats) => {:error, :econnrefused}})
      assert {:error, :unavailable} = Trade.static_data(b.trade, :stats)
      assert {:error, :unavailable} = Trade.static_data(b.trade, :stats)
      assert length(FixtureHTTP.requests(b.adapter)) == 1
    end
  end
end
