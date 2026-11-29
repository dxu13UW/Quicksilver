defmodule Quicksilver.Gateway.PriceTest do
  # PROTOCOL.md "Price check" over the WebSocket: reply sequence (zero or more
  # price.pending, then exactly one price.result / error, all echoing the id),
  # out-of-order replies, price.cancel → price.cancelled, bad_request rules.
  # PC-6 (queued → price.pending, ≤ 1/s), PC-7 (not an item), PC-8, PC-9.
  #
  # "scripted" tests drive Quicksilver.Test.PricingScripted (every data-source
  # call reported); the "stack" test runs the real trade client and limiter on
  # recorded responses with a tight (example) rate limit.
  use ExUnit.Case, async: true
  @moduletag :tmp_dir
  @moduletag :capture_log

  import Quicksilver.GatewayCase
  import Quicksilver.IntegrationsCase

  alias Quicksilver.Integrations.{FixtureHTTP, Leagues, PoeNinja, Urls}
  alias Quicksilver.Test.{PricingScripted, PricingStack, ScriptedSource, WSClient}

  @samples Path.expand("../../../../shared/samples", __DIR__)

  @headhunter %{name: "Headhunter", base_type: "Leather Belt", chaos: 10_000.0, listing_count: 31}

  defp sample(name), do: File.read!(Path.join(@samples, name))

  # --- Setup -------------------------------------------------------------------------

  defp scripted(ctx, arg, gateway_opts \\ []) do
    n = System.unique_integer([:positive])
    pubsub = :"pubsub_#{n}"
    settings = :"settings_#{n}"
    health = :"health_#{n}"

    start_supervised!({Quicksilver.Integrations.PubSub, name: pubsub}, id: pubsub)
    start_supervised!({Quicksilver.Settings, name: settings, dir: ctx.tmp_dir}, id: settings)
    start_supervised!({Quicksilver.Health, name: health}, id: health)

    gw =
      start_gateway!(
        Keyword.merge(
          [
            health: health,
            settings: settings,
            data_source: {ScriptedSource, %{pubsub: pubsub}},
            pricing_source: {PricingScripted, Map.put(arg, :test, self())}
          ],
          gateway_opts
        )
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)
    Map.put(gw, :client, client)
  end

  defp request(client, type, id, payload) do
    :ok = WSClient.send_json(client, %{"type" => type, "id" => id, "payload" => payload})
  end

  defp price(client, id, text, mode \\ nil) do
    payload = if mode, do: %{"text" => text, "mode" => mode}, else: %{"text" => text}
    request(client, "price.request", id, payload)
  end

  # The next frame that isn't a health push.
  defp recv!(client, timeout \\ 2_000) do
    case recv_json!(client, timeout) do
      %{"type" => "health"} -> recv!(client, timeout)
      msg -> msg
    end
  end

  defp refute_reply(client, timeout) do
    receive do
      {:ws, ^client, {:text, text}} ->
        case Jason.decode!(text) do
          %{"type" => "health"} -> refute_reply(client, timeout)
          msg -> flunk("unexpected frame: #{inspect(msg)}")
        end
    after
      timeout -> :ok
    end
  end

  # Every {:pricing_call, ...} message left in the mailbox, in order.
  defp drain do
    receive do
      {:pricing_call, _, _} = m -> [m | drain()]
    after
      0 -> []
    end
  end

  # A trade step that reports {:trade_waiting, pid, opts} and waits for
  # {:release, result}. With `queued`, it first sends those :trade_queued
  # notifications, like the limiter does while a request waits. The strict
  # search of rare gear (`count: 0`, PC-4) is answered at once with 57
  # results, so the held call is the check's last one (search + fetch).
  defp held_trade(test, queued \\ []) do
    fn _league, _body, opts ->
      if opts[:count] == 0 do
        {:ok, PricingScripted.check([], 57)}
      else
        hold(test, queued, opts)
      end
    end
  end

  defp hold(test, queued, opts) do
    for info <- queued do
      send(
        opts[:notify],
        {Quicksilver.Integrations, :trade_queued, Map.put(info, :ref, opts[:ref])}
      )
    end

    send(test, {:trade_waiting, self(), opts})

    receive do
      {:release, result} -> result
    end
  end

  defp queued(position, wait_s),
    do: %{
      request: :search,
      position: position,
      wait_s: wait_s,
      policy: "p",
      restricted_until: nil
    }

  defp assert_result(msg, id) do
    assert %{"type" => "price.result", "id" => ^id, "payload" => p} = msg

    assert Map.keys(p) |> Enum.sort() ==
             ~w(can_check_live confidence fetched_at item league listing_count match message price reason source stale status strong_base trade_url)

    p
  end

  # --- Requests ------------------------------------------------------------------------

  test "PC-7: not an item → price.result not_an_item (not bad_request); league null", ctx do
    s = scripted(ctx, %{})
    price(s.client, "c-2", "just some text I copied")
    p = assert_result(recv!(s.client), "c-2")
    assert p["status"] == "not_an_item"
    assert p["item"] == nil and p["league"] == nil

    price(s.client, "c-3", String.duplicate("x", 16 * 1024 + 1))
    assert assert_result(recv!(s.client), "c-3")["status"] == "not_an_item"
  end

  test "bad_request: missing/non-string text, unknown mode, cancel without request_id", ctx do
    s = scripted(ctx, %{})

    for {payload, id} <- [
          {%{}, "c-2"},
          {%{"text" => 5}, "c-3"},
          {%{"text" => "x", "mode" => "fast"}, "c-4"},
          {%{"text" => "x", "mode" => nil}, "c-5"}
        ] do
      request(s.client, "price.request", id, payload)

      assert %{"type" => "error", "id" => ^id, "payload" => %{"code" => "bad_request"}} =
               recv!(s.client)
    end

    request(s.client, "price.cancel", "c-6", %{"request_id" => 12})

    assert %{"type" => "error", "id" => "c-6", "payload" => %{"code" => "bad_request"}} =
             recv!(s.client)
  end

  test "PC-3/PC-9: a poe.ninja item → one price.result, no pending, no trade request", ctx do
    s = scripted(ctx, %{prices: %{"UniqueAccessory" => [%{@headhunter | listing_count: 3}]}})
    text = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")
    price(s.client, "c-2", text)

    p = assert_result(recv!(s.client), "c-2")
    assert p["status"] == "priced"
    assert p["source"] == "poe_ninja"
    assert p["league"] == "Covens"
    assert p["item"]["name"] == "Headhunter"
    assert p["price"]["median"] == %{"chaos" => 10_000.0, "divine" => 50.0}
    assert p["price"]["display"] == "divine"
    assert p["confidence"] == "low"
    assert p["can_check_live"] == true
    assert p["fetched_at"] =~ ~r/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$/
    refute_received {:pricing_call, :trade_price_check, _}
    refute_reply(s.client, 100)
  end

  test "PC-6: queued trade request → price.pending (id echoed, fields), then exactly one price.result",
       ctx do
    test = self()
    s = scripted(ctx, %{trade: held_trade(test, [queued(2, 8.5)])})
    price(s.client, "c-2", sample("rare_belt.txt"))

    assert_receive {:trade_waiting, task, _opts}, 2_000

    assert %{"type" => "price.pending", "id" => "c-2", "payload" => pending} = recv!(s.client)

    assert pending == %{
             "reason" => "rate_limited",
             "wait_s" => 8.5,
             "position" => 2,
             "league" => "Covens",
             "item" => %{
               "name" => "Blood Cord",
               "base_type" => "Heavy Belt",
               "rarity" => "rare",
               "item_class" => "Belts",
               "item_level" => 84,
               "corrupted" => false,
               "links" => nil,
               "stack_size" => nil,
               "gem_level" => nil,
               "gem_quality" => nil,
               "map_tier" => nil,
               "variant" => nil
             }
           }

    send(task, {:release, {:ok, PricingScripted.check([{5, "chaos"}])}})
    p = assert_result(recv!(s.client), "c-2")
    assert p["status"] == "priced" and p["source"] == "trade_api"
    refute_reply(s.client, 100)
  end

  test "PC-6: price.pending at most once per second; the newest estimate wins", ctx do
    test = self()
    notes = [queued(3, 9.0), queued(2, 6.0), queued(1, 3.0)]
    s = scripted(ctx, %{trade: held_trade(test, notes)})
    price(s.client, "c-2", sample("rare_belt.txt"))
    assert_receive {:trade_waiting, task, _}, 2_000

    t0 = System.monotonic_time(:millisecond)
    assert %{"type" => "price.pending", "payload" => %{"position" => 3}} = recv!(s.client)

    assert %{"type" => "price.pending", "payload" => %{"position" => 1, "wait_s" => 3.0}} =
             recv!(s.client)

    assert System.monotonic_time(:millisecond) - t0 >= 900

    send(task, {:release, {:ok, PricingScripted.check([{5, "chaos"}])}})
    assert_result(recv!(s.client), "c-2")
  end

  test "a pending estimate held when the result arrives is dropped", ctx do
    test = self()
    s = scripted(ctx, %{trade: held_trade(test, [queued(2, 2.0), queued(1, 1.0)])})
    price(s.client, "c-2", sample("rare_belt.txt"))
    assert_receive {:trade_waiting, task, _}, 2_000
    assert %{"type" => "price.pending", "payload" => %{"position" => 2}} = recv!(s.client)

    send(task, {:release, {:ok, PricingScripted.check([{5, "chaos"}])}})
    assert_result(recv!(s.client), "c-2")
    refute_reply(s.client, 1_300)
  end

  test "PC-4/PC-6 ladder: a later call's queue wait → price.pending; floor result",
       ctx do
    test = self()

    # Strict finds 1, core 1: the core search's fetch call waits in the queue.
    trade = fn _league, _body, opts ->
      if opts[:count] == 0,
        do: {:ok, PricingScripted.check([], 1)},
        else: hold(test, [queued(1, 4.0)], opts)
    end

    s = scripted(ctx, %{trade: trade})
    price(s.client, "c-2", sample("rare_gloves_fractured_eater.txt"))
    assert_receive {:trade_waiting, task, _opts}, 2_000

    assert %{"type" => "price.pending", "id" => "c-2", "payload" => pending} = recv!(s.client)
    assert pending["position"] == 1 and pending["wait_s"] == 4.0
    assert pending["item"]["name"] == "Onslaught Touch"

    relaxed = %{PricingScripted.check([{40, "chaos"}, {50, "chaos"}], 12) | search_id: "rel"}
    send(task, {:release, {:ok, relaxed}})

    p = assert_result(recv!(s.client), "c-2")
    assert p["status"] == "priced"
    assert p["match"] == "floor"
    assert p["confidence"] == "low"
    assert p["listing_count"] == 12
  end

  test "strong_base: the fractured Eater Leviathan Gauntlets (ilvl 86) → set; a unique → null",
       ctx do
    s =
      scripted(ctx, %{trade_enabled: false, prices: %{"UniqueAccessory" => [@headhunter]}})

    price(s.client, "c-2", sample("rare_gloves_fractured_eater.txt"))
    p = assert_result(recv!(s.client), "c-2")
    assert p["status"] == "trade_link"

    assert p["strong_base"] == %{
             "base_type" => "Leviathan Gauntlets",
             "min_item_level" => 85,
             "note" => "Highest pure Armour"
           }

    hh = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")
    price(s.client, "c-3", hh)
    p = assert_result(recv!(s.client), "c-3")
    assert p["status"] == "priced" and p["strong_base"] == nil
    refute_received {:pricing_call, :trade_price_check, _}
  end

  test "replies arrive out of request order: a slow trade check doesn't hold up a poe.ninja one",
       ctx do
    test = self()

    s =
      scripted(ctx, %{
        trade: held_trade(test),
        prices: %{"UniqueAccessory" => [@headhunter]}
      })

    price(s.client, "c-2", sample("rare_belt.txt"))
    assert_receive {:trade_waiting, task, _}, 2_000

    hh = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")
    price(s.client, "c-3", hh)
    assert assert_result(recv!(s.client), "c-3")["source"] == "poe_ninja"

    send(task, {:release, {:ok, PricingScripted.check([{5, "chaos"}])}})
    assert assert_result(recv!(s.client), "c-2")["source"] == "trade_api"
  end

  describe "price.cancel (PC-6)" do
    test "while queued: cancel_trade drops it → cancelled true, then nothing more for that id",
         ctx do
      test = self()
      {:ok, waiting} = Agent.start_link(fn -> nil end)

      cancel = fn ref ->
        case Agent.get(waiting, & &1) do
          {pid, ^ref} ->
            send(pid, {:release, {:error, :cancelled}})
            true

          _ ->
            false
        end
      end

      trade = fn league, body, opts ->
        Agent.update(waiting, fn _ -> {self(), opts[:ref]} end)
        held_trade(test, [queued(1, 30.0)]).(league, body, opts)
      end

      s = scripted(ctx, %{trade: trade, cancel: cancel})
      price(s.client, "c-2", sample("rare_belt.txt"))
      assert_receive {:trade_waiting, _task, opts}, 2_000
      assert %{"type" => "price.pending", "id" => "c-2"} = recv!(s.client)

      request(s.client, "price.cancel", "c-3", %{"request_id" => "c-2"})

      assert %{
               "type" => "price.cancelled",
               "id" => "c-3",
               "payload" => %{"request_id" => "c-2", "cancelled" => true}
             } = recv!(s.client)

      # The trade client was asked with the check's ref: {connection, id, n}.
      assert_received {:pricing_call, :cancel_trade, [ref]}
      assert ref == opts[:ref]
      assert {_pid, "c-2", _n} = ref
      refute_reply(s.client, 300)
    end

    test "before the first trade request: cancelled true and the trade API is never called",
         ctx do
      test = self()

      on_rates = fn ->
        send(test, {:rates_waiting, self()})

        receive do
          :go -> :ok
        end
      end

      s = scripted(ctx, %{on_rates: on_rates})
      price(s.client, "c-2", sample("rare_belt.txt"))
      assert_receive {:rates_waiting, task}, 2_000

      request(s.client, "price.cancel", "c-3", %{"request_id" => "c-2"})
      assert %{"payload" => %{"cancelled" => true}} = recv!(s.client)
      ref = Process.monitor(task)
      send(task, :go)
      assert_receive {:DOWN, ^ref, :process, _, _}, 2_000

      refute_received {:pricing_call, :trade_price_check, _}
      refute_received {:pricing_call, :cancel_trade, _}
      refute_reply(s.client, 200)
    end

    test "fetch already sent (cancel_trade false): cancelled false and the result still comes",
         ctx do
      test = self()
      s = scripted(ctx, %{trade: held_trade(test), cancel: fn _ -> false end})
      price(s.client, "c-2", sample("rare_belt.txt"))
      assert_receive {:trade_waiting, task, _}, 2_000

      request(s.client, "price.cancel", "c-3", %{"request_id" => "c-2"})
      assert %{"payload" => %{"request_id" => "c-2", "cancelled" => false}} = recv!(s.client)

      send(task, {:release, {:ok, PricingScripted.check([{5, "chaos"}])}})
      assert_result(recv!(s.client), "c-2")
    end

    test "PC-4 ladder: a cancel during the core search → cancelled true, no relaxed search",
         ctx do
      test = self()

      # Strict finds nothing at once; the core search (2nd count-0 call, same
      # task process) is held, then also finds nothing.
      trade = fn league, body, opts ->
        n = Process.get(:calls, 0) + 1
        Process.put(:calls, n)

        cond do
          n == 1 -> {:ok, PricingScripted.check([], 0)}
          n == 2 -> hold(test, [], opts)
          true -> send(test, {:third_call, league, body, opts})
        end
      end

      s = scripted(ctx, %{trade: trade})
      price(s.client, "c-2", sample("rare_gloves_fractured_eater.txt"))
      assert_receive {:trade_waiting, task, opts}, 2_000
      assert opts[:count] == 0

      request(s.client, "price.cancel", "c-3", %{"request_id" => "c-2"})
      assert %{"payload" => %{"request_id" => "c-2", "cancelled" => true}} = recv!(s.client)

      ref = Process.monitor(task)
      send(task, {:release, {:ok, PricingScripted.check([], 0)}})
      assert_receive {:DOWN, ^ref, :process, _, _}, 2_000

      refute_received {:third_call, _, _, _}
      assert [_strict, _core] = for({:pricing_call, :trade_price_check, _} = c <- drain(), do: c)
      refute_reply(s.client, 200)
    end

    test "PC-4 strict first: a cancel after the strict search → cancelled true, no second search",
         ctx do
      test = self()

      # The strict search (count 0) is held; it then reports 0 results, which
      # would otherwise lead to the relaxed search.
      trade = fn league, body, opts ->
        if opts[:count] == 0,
          do: hold(test, [], opts),
          else: send(test, {:second_call, league, body, opts})
      end

      s = scripted(ctx, %{trade: trade})
      price(s.client, "c-2", sample("rare_gloves_fractured_eater.txt"))
      assert_receive {:trade_waiting, task, _opts}, 2_000

      request(s.client, "price.cancel", "c-3", %{"request_id" => "c-2"})

      assert %{"payload" => %{"request_id" => "c-2", "cancelled" => true}} = recv!(s.client)
      # Asked to drop the strict search too, in case it was still queued.
      assert_receive {:pricing_call, :cancel_trade, [{_, "c-2", _}]}

      ref = Process.monitor(task)
      send(task, {:release, {:ok, PricingScripted.check([], 0)}})
      assert_receive {:DOWN, ^ref, :process, _, _}, 2_000

      refute_received {:second_call, _, _, _}
      assert [_strict] = for({:pricing_call, :trade_price_check, _} = c <- drain(), do: c)
      refute_reply(s.client, 200)
    end

    test "unknown or finished id → cancelled false", ctx do
      s = scripted(ctx, %{})
      request(s.client, "price.cancel", "c-2", %{"request_id" => "c-99"})
      assert %{"payload" => %{"request_id" => "c-99", "cancelled" => false}} = recv!(s.client)

      price(s.client, "c-3", "not an item")
      assert_result(recv!(s.client), "c-3")
      request(s.client, "price.cancel", "c-4", %{"request_id" => "c-3"})
      assert %{"payload" => %{"cancelled" => false}} = recv!(s.client)
    end
  end

  test "closing the connection drops its checks (the waiting task is stopped)", ctx do
    test = self()
    s = scripted(ctx, %{trade: held_trade(test)})
    price(s.client, "c-2", sample("rare_belt.txt"))
    assert_receive {:trade_waiting, task, _}, 2_000
    ref = Process.monitor(task)

    WSClient.close(s.client)
    assert_receive {:DOWN, ^ref, :process, _, _}, 2_000
  end

  # --- Real trade client and limiter -------------------------------------------------

  @tag timeout: 20_000
  test "stack, PC-6: a second rare queued behind the search limit → price.pending, then both results",
       ctx do
    {_, _, search} = FixtureHTTP.load("trade_search_covens")
    ids = Enum.take(search["result"], 10)
    # Example tier (never hardcoded in the client): 1 search per second.
    tight = [{"x-rate-limit-ip", "1:1:60"}, {"x-rate-limit-ip-state", "1:1:0"}]

    routes = %{
      Urls.trade_leagues() => {:fixture, "trade_leagues"},
      Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
      Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
        {:fixture, "ninja_exchange_currency_covens"},
      Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory") =>
        {:fixture, "ninja_stash_uniqueaccessory_covens"},
      Urls.trade_search("Covens") => {:fixture, "trade_search_covens", headers: tight},
      Urls.trade_fetch(ids, search["id"]) => {:fixture, "trade_fetch_covens"},
      Urls.trade_data(:stats) => {:fixture, "trade_data_stats"}
    }

    b = start_base(routes, ctx.tmp_dir, margin_ms: 0)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, auto_refresh: true)
    {:ok, _} = PoeNinja.rates(b.ninja)
    start_trade(b)

    gw =
      start_gateway!(
        health: b.health,
        settings: b.settings,
        data_source: {Quicksilver.Test.StackSource, b},
        pricing_source: {PricingStack, b}
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)

    price(client, "c-2", sample("rare_belt.txt"))
    p = assert_result(recv!(client), "c-2")
    assert p["status"] == "priced"
    # Rare gear, strict search with >= 2 results (PC-4).
    assert p["match"] == "close"

    ring = File.read!(Path.expand("../../fixtures/items/synthetic_rare_ring.txt", __DIR__))
    price(client, "c-3", ring)

    assert %{"type" => "price.pending", "id" => "c-3", "payload" => pending} = recv!(client)
    assert pending["reason"] == "rate_limited"
    assert pending["position"] == 1
    assert is_number(pending["wait_s"])
    assert pending["item"]["name"] == "Gale Coil"

    p = assert_result(recv!(client, 5_000), "c-3")
    assert p["status"] == "priced"

    searches = for {"POST", _url, _} <- FixtureHTTP.requests(b.adapter), do: :search
    assert length(searches) == 2
  end

  @tag timeout: 20_000
  test "stack, PC-4: price.cancel while the strict search is in flight → no second search, no fetch",
       ctx do
    # The strict search is held at the HTTP layer and then reports 0
    # results, which would otherwise lead to the relaxed search.
    none = fn body -> %{body | "id" => "strict0", "total" => 0, "result" => []} end

    routes = %{
      Urls.trade_leagues() => {:fixture, "trade_leagues"},
      Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
      Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
        {:fixture, "ninja_exchange_currency_covens"},
      Urls.trade_search("Covens") => [
        {:gate, self(), {:fixture, "trade_search_covens", body: none}},
        {:fixture, "trade_search_covens"}
      ],
      Urls.trade_data(:stats) => {:fixture, "trade_data_stats"}
    }

    b = start_base(routes, ctx.tmp_dir, margin_ms: 0)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, auto_refresh: true, types: [{:exchange, "Currency"}])
    {:ok, _} = PoeNinja.rates(b.ninja)
    start_trade(b)

    gw =
      start_gateway!(
        health: b.health,
        settings: b.settings,
        data_source: {Quicksilver.Test.StackSource, b},
        pricing_source: {PricingStack, b}
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)

    price(client, "c-2", sample("rare_gloves_fractured_eater.txt"))
    assert_receive {:fixture_gate, http_pid, _url}, 5_000

    request(client, "price.cancel", "c-3", %{"request_id" => "c-2"})
    assert %{"payload" => %{"request_id" => "c-2", "cancelled" => true}} = recv!(client)

    send(http_pid, :open)
    refute_reply(client, 500)

    urls = for {_method, url, _} <- FixtureHTTP.requests(b.adapter), do: url
    assert Enum.count(urls, &(&1 == Urls.trade_search("Covens"))) == 1
    refute Enum.any?(urls, &(&1 =~ "/api/trade/fetch/"))
  end
end
