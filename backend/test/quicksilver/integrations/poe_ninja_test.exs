defmodule Quicksilver.Integrations.PoeNinjaTest do
  # DASH-1 (rates), DASH-2 (league change), NFR-API-3 (header TTLs, no early refetch),
  # NFR-REL-3 (stale cache served on errors), NFR-API-1 (back-off after failures),
  # NFR-MNT-1 (recorded fixtures only).
  # PLAN I1: poe.ninja client with cache and refresh schedule; PROTOCOL rates.update.
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :capture_log

  alias Quicksilver.Integrations.{Leagues, PoeNinja, PubSub}

  @moduletag :tmp_dir

  defp routes(overrides \\ %{}) do
    Map.merge(
      %{
        Urls.trade_leagues() => {:fixture, "trade_leagues"},
        Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
        Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
          {:fixture, "ninja_exchange_currency_covens"},
        Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory") =>
          {:fixture, "ninja_stash_uniqueaccessory_covens"}
      },
      overrides
    )
  end

  # Leagues loaded (current = Covens), PoeNinja started, rates subscribed.
  defp stack(ctx, routes, ninja_opts \\ []) do
    b = start_base(routes, ctx.tmp_dir)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    PubSub.subscribe(b.pubsub, :rates)
    start_ninja(b, ninja_opts)
    b
  end

  test "rates for the current league, shaped like rates.update", ctx do
    b = stack(ctx, routes())
    assert {:ok, rates} = PoeNinja.rates(b.ninja)

    assert %{
             league: "Covens",
             source: "poe_ninja",
             stale: false,
             divine_chaos: 216.2,
             fetched_at: %DateTime{}
           } = rates

    assert [%{id: "mirror", name: "Mirror of Kalandra"} | _] = rates.rates
    assert Enum.find(rates.rates, &(&1.id == "divine")).divine == 1.0

    # The push goes to subscribers too.
    assert_receive {Quicksilver.Integrations, :rates, ^rates}

    assert %{status: :ok, cached_at: %DateTime{}} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :ok && e
             end)
  end

  test "fetches index-state, Currency and the item category once, then serves from cache", ctx do
    b = stack(ctx, routes())
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    PoeNinja.refresh(b.ninja)
    assert {:ok, items} = PoeNinja.items(b.ninja, "UniqueAccessory")
    assert %{league: "Covens", stale: false, items: [%{name: "Foulborn Headhunter"} | _]} = items

    assert requested_urls(b) -- [Urls.trade_leagues()] == [
             Urls.poe_ninja_index_state(),
             Urls.poe_ninja_exchange_overview("Covens", "Currency"),
             Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory")
           ]

    assert {:error, :not_tracked} = PoeNinja.items(b.ninja, "SkillGem")
  end

  test "refetches once the header TTL (max-age - Age) has passed", ctx do
    # floor 0 and a fixture whose remaining freshness is 0 s → due immediately.
    expired = [headers: [{"cache-control", "max-age=60"}, {"age", "60"}]]

    b =
      stack(
        ctx,
        routes(%{
          Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
            {:fixture, "ninja_exchange_currency_covens", expired}
        }),
        floor_ttl_s: 0
      )

    assert {:ok, _} = PoeNinja.rates(b.ninja)
    assert_receive {Quicksilver.Integrations, :rates, _}
    PoeNinja.refresh(b.ninja)
    assert_receive {Quicksilver.Integrations, :rates, _}

    urls = requested_urls(b)
    assert Enum.count(urls, &(&1 == Urls.poe_ninja_exchange_overview("Covens", "Currency"))) == 2
    # Still fresh: not refetched.
    assert Enum.count(urls, &(&1 == Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory"))) ==
             1
  end

  test "a failed refresh serves the cache marked stale (degraded)", ctx do
    currency = Urls.poe_ninja_exchange_overview("Covens", "Currency")
    expired = [headers: [{"cache-control", "max-age=1"}, {"age", "1"}]]

    b =
      stack(
        ctx,
        routes(%{
          currency => [
            {:fixture, "ninja_exchange_currency_covens", expired},
            {:fixture, "ninja_exchange_currency_covens", status: 503}
          ]
        }),
        floor_ttl_s: 0,
        retry_base_s: 0
      )

    assert {:ok, %{stale: false}} = PoeNinja.rates(b.ninja)
    PoeNinja.refresh(b.ninja)

    assert %{status: :degraded, detail: "showing cached data: HTTP 503"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :degraded && e
             end)

    assert {:ok, %{stale: true, divine_chaos: 216.2}} = PoeNinja.rates(b.ninja)
  end

  # TP-API-012
  test "after failures, retries back off (doubling, capped) and stale data is served until stale-if-error",
       ctx do
    currency = Urls.poe_ninja_exchange_overview("Covens", "Currency")
    # Fresh for 0 s, stale-if-error 600 s.
    headers = [headers: [{"cache-control", "max-age=1, stale-if-error=600"}, {"age", "1"}]]

    b =
      stack(
        ctx,
        routes(%{
          currency => [
            {:fixture, "ninja_exchange_currency_covens", headers},
            {:fixture, "ninja_exchange_currency_covens", status: 503}
          ]
        }),
        floor_ttl_s: 0,
        retry_base_s: 60,
        retry_max_s: 200
      )

    count = fn -> Enum.count(requested_urls(b), &(&1 == currency)) end
    key = {"Covens", :exchange, "Currency"}
    failure = fn -> :sys.get_state(b.ninja).failures[key] end
    now = fn -> System.monotonic_time(:millisecond) end

    assert {:ok, %{stale: false}} = PoeNinja.rates(b.ninja)
    PoeNinja.refresh(b.ninja)
    eventually(fn -> failure.() end)
    assert count.() == 2

    # First failure: next attempt in 60 s; repeated refreshes don't hammer.
    assert %{n: 1, retry_at: at} = failure.()
    assert_in_delta at - now.(), 60_000, 2_000

    for _ <- 1..5, do: PoeNinja.refresh(b.ninja)
    _ = :sys.get_state(b.ninja)
    assert count.() == 2

    # Stale data is served meanwhile, and Health says degraded.
    assert {:ok, %{stale: true, divine_chaos: 216.2}} = PoeNinja.rates(b.ninja)

    assert %{status: :degraded} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :degraded && e
             end)

    # Let the back-off pass: the retry fails again and the wait doubles (120 s).
    expire_retry = fn ->
      :sys.replace_state(b.ninja, fn s -> put_in(s.failures[key].retry_at, now.() - 1) end)
      PoeNinja.refresh(b.ninja)
    end

    expire_retry.()
    eventually(fn -> failure.().n == 2 end)
    assert count.() == 3
    assert_in_delta failure.().retry_at - now.(), 120_000, 2_000

    # Third failure would be 240 s; capped at retry_max_s (200 s).
    expire_retry.()
    eventually(fn -> failure.().n == 3 end)
    assert_in_delta failure.().retry_at - now.(), 200_000, 2_000
    assert count.() == 4
    assert {:ok, %{stale: true}} = PoeNinja.rates(b.ninja)

    # Past stale-if-error, the cache is no longer served (Health turns `down`
    # when the next retry fails).
    :sys.replace_state(b.ninja, fn s -> put_in(s.entries[key].stale_until, now.() - 1) end)
    assert {:error, :unavailable} = PoeNinja.rates(b.ninja)
    PoeNinja.refresh(b.ninja)
    _ = :sys.get_state(b.ninja)
    # Still backing off: neither rates/1 nor refresh/1 sends a request.
    assert count.() == 4
  end

  test "no cache and the source is down: unavailable, Health down", ctx do
    b =
      stack(
        ctx,
        routes(%{
          Urls.poe_ninja_exchange_overview("Covens", "Currency") => {:error, :econnrefused}
        })
      )

    assert {:error, :unavailable} = PoeNinja.rates(b.ninja)

    assert %{status: :down, detail: "network error"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :down && e
             end)

    # The item category still loaded.
    assert {:ok, _} = PoeNinja.items(b.ninja, "UniqueAccessory")
  end

  test "empty lines are treated as an unsupported type, not as no prices", ctx do
    b =
      stack(
        ctx,
        routes(%{
          Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
            {:fixture, "ninja_exchange_currency_covens", body: &%{&1 | "lines" => []}}
        })
      )

    assert {:error, :unavailable} = PoeNinja.rates(b.ninja)

    assert %{detail: "type not supported by source"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :down && e
             end)
  end

  test "leagues poe.ninja doesn't cover are never requested", ctx do
    b = stack(ctx, routes())
    :ok = Leagues.set_current(b.leagues, "Ruthless")
    eventually(fn -> :sys.get_state(b.ninja).league == "Ruthless" end)

    assert {:error, :league_not_covered} = PoeNinja.rates(b.ninja)
    refute Enum.any?(requested_urls(b), &String.contains?(&1, "league=Ruthless"))

    assert %{status: :down, detail: "poe.ninja has no data for Ruthless"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :down && e
             end)
  end

  test "a league change pushes cached rates at once; a new league is fetched", ctx do
    hc = "Hardcore Covens"

    b =
      stack(
        ctx,
        routes(%{
          Urls.poe_ninja_exchange_overview(hc, "Currency") =>
            {:fixture, "ninja_exchange_currency_covens"},
          Urls.poe_ninja_stash_overview(hc, "UniqueAccessory") =>
            {:fixture, "ninja_stash_uniqueaccessory_covens"}
        }),
        auto_refresh: true
      )

    assert_receive {Quicksilver.Integrations, :rates, %{league: "Covens"}}, 2_000

    :ok = Leagues.set_current(b.leagues, hc)
    assert_receive {Quicksilver.Integrations, :rates, %{league: ^hc}}, 2_000
    assert Enum.member?(requested_urls(b), Urls.poe_ninja_exchange_overview(hc, "Currency"))

    # Back to Covens: still fresh, so pushed from cache without a request.
    # (The push comes as soon as Currency arrives; let the cycle finish first.)
    idle?(b)
    count = length(requested_urls(b))
    :ok = Leagues.set_current(b.leagues, "Covens")
    assert_receive {Quicksilver.Integrations, :rates, %{league: "Covens"}}, 2_000
    Process.sleep(50)
    assert length(requested_urls(b)) == count
  end

  test "cold start: rates/1 waits for the first league, then for its rates", ctx do
    gated = Map.put(routes(), Urls.trade_leagues(), {:gate, self(), {:fixture, "trade_leagues"}})
    b = start_base(gated, ctx.tmp_dir)
    # No auto refresh anywhere: the rates call itself must get things moving.
    start_leagues(b)
    start_ninja(b)

    caller = Task.async(fn -> PoeNinja.rates(b.ninja, timeout: 5_000) end)
    assert_receive {:fixture_gate, gate, url}, 1_000
    assert url == Urls.trade_leagues()

    # Waiting, not answered with :no_league; current league stays non-blocking.
    assert Task.yield(caller, 100) == nil
    assert Leagues.current(b.leagues) == nil

    send(gate, :open)
    assert {:ok, %{league: "Covens", divine_chaos: 216.2, stale: false}} = Task.await(caller)

    # Rates are answered as soon as Currency arrives; the rest of the cycle follows.
    eventually(fn -> length(requested_urls(b)) == 4 end)

    assert requested_urls(b) == [
             Urls.trade_leagues(),
             Urls.poe_ninja_index_state(),
             Urls.poe_ninja_exchange_overview("Covens", "Currency"),
             Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory")
           ]
  end

  test "cold start: the Standard fallback also releases waiting callers", ctx do
    b =
      start_base(
        routes(%{
          Urls.trade_leagues() => {:error, :timeout},
          Urls.poe_ninja_exchange_overview("Standard", "Currency") =>
            {:fixture, "ninja_exchange_currency_covens"},
          Urls.poe_ninja_stash_overview("Standard", "UniqueAccessory") =>
            {:fixture, "ninja_stash_uniqueaccessory_covens"}
        }),
        ctx.tmp_dir
      )

    start_leagues(b)
    start_ninja(b)
    assert {:ok, %{league: "Standard"}} = PoeNinja.rates(b.ninja, timeout: 5_000)
  end

  test "cold start: no league within the timeout is :no_league", ctx do
    # The league list never answers within the caller's timeout.
    gated = Map.put(routes(), Urls.trade_leagues(), {:gate, self(), {:fixture, "trade_leagues"}})
    b = start_base(gated, ctx.tmp_dir)
    start_leagues(b)
    start_ninja(b)

    assert {:error, :no_league} = PoeNinja.rates(b.ninja, timeout: 150)
    assert_received {:fixture_gate, gate, _}
    # The server is still healthy; once a league arrives, rates follow.
    send(gate, :open)
    assert {:ok, %{league: "Covens"}} = PoeNinja.rates(b.ninja, timeout: 5_000)
  end

  test "no league known and nobody asking: no requests, Health stays idle", ctx do
    b = start_base(routes(), ctx.tmp_dir)
    start_leagues(b)
    start_ninja(b)
    assert Leagues.current(b.leagues) == nil
    assert {:error, :no_league} = PoeNinja.items(b.ninja, "UniqueAccessory")
    assert requested_urls(b) == []
    assert %{status: :idle} = health_entry(b.health, "poe_ninja")
  end

  test "space in league names is encoded as %20" do
    assert Urls.poe_ninja_exchange_overview("Hardcore Covens", "Currency") ==
             "https://poe.ninja/poe1/api/economy/exchange/current/overview?league=Hardcore%20Covens&type=Currency"
  end

  # --- Week 3: every ADR-004 poe.ninja type (PC-3, NFR-PERF-1) ------------------

  @all_types Quicksilver.Integrations.Config.get(:poe_ninja_types)

  # A route for every default type, each to its recorded Covens fixture.
  defp all_routes(overrides \\ %{}) do
    types =
      for t <- @all_types, into: %{} do
        {kind, type} = {elem(t, 0), elem(t, 1)}
        lower = String.downcase(type)

        case kind do
          :exchange ->
            {exchange_url(type), {:fixture, "ninja_exchange_#{lower}_covens"}}

          :stash ->
            {stash_url(type), {:fixture, "ninja_stash_#{lower}_covens"}}
        end
      end

    routes() |> Map.merge(types) |> Map.merge(overrides)
  end

  defp stash_url(type), do: Urls.poe_ninja_stash_overview("Covens", type)
  defp exchange_url(type), do: Urls.poe_ninja_exchange_overview("Covens", type)
  defp idle?(b), do: eventually(fn -> :sys.get_state(b.ninja).cycle == nil end)

  test "all eager types are fetched once, one by one; BaseType only on demand", ctx do
    b = stack(ctx, all_routes(), types: @all_types)
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    eager = Enum.count(@all_types, &(tuple_size(&1) == 2))
    idle?(b)

    urls = requested_urls(b) -- [Urls.trade_leagues(), Urls.poe_ninja_index_state()]
    assert length(urls) == eager
    assert hd(urls) == exchange_url("Currency")
    assert urls == Enum.uniq(urls)
    refute stash_url("BaseType") in urls

    # Every tracked type answers from cache, with B4's fields.
    for t <- @all_types, tuple_size(t) == 2 do
      assert {:ok, %{type: type, stale: false, source: "poe_ninja"} = p} =
               PoeNinja.items(b.ninja, elem(t, 1), timeout: 0)

      assert p.divine_chaos == 216.2
      assert p.items != [], "#{type} has no lines"
    end

    assert {:ok, %{kind: :stash, items: [gem | _]}} = PoeNinja.items(b.ninja, "SkillGem")
    assert %{gem_level: 21, gem_quality: 23, corrupted: true, listing_count: 1} = gem

    # Scarabs were removed in 3.30: the type is never requested.
    refute exchange_url("Scarab") in urls

    assert %{status: :ok} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :ok && e
             end)
  end

  test "items/3 filters by name and base type", ctx do
    b = stack(ctx, all_routes(), types: @all_types)

    assert {:ok, %{items: [a]}} =
             PoeNinja.items(b.ninja, "UniqueWeapon", name: "Foulborn Tremor Rod")

    assert a.links == 6

    assert {:ok, %{items: [_]}} =
             PoeNinja.items(b.ninja, "ClusterJewel", base_type: "Small Cluster Jewel")

    assert {:ok, %{items: []}} = PoeNinja.items(b.ninja, "UniqueWeapon", name: "Nope")

    assert {:ok, %{items: [%{name: "Divine Orb", chaos: 216.2}]}} =
             PoeNinja.items(b.ninja, "Currency", name: "Divine Orb")
  end

  test "on-demand BaseType: first use waits for the fetch, later uses are cached", ctx do
    types = [{:exchange, "Currency"}, {:stash, "BaseType", :on_demand}]
    b = stack(ctx, all_routes(), types: types)
    assert {:ok, _} = PoeNinja.rates(b.ninja)
    idle?(b)
    refute stash_url("BaseType") in requested_urls(b)

    # timeout: 0 never waits (without auto refresh it doesn't start a fetch either).
    assert {:error, :unavailable} = PoeNinja.items(b.ninja, "BaseType", timeout: 0)

    assert {:ok, %{items: [ring]}} = PoeNinja.items(b.ninja, "BaseType", name: "Unset Ring")
    assert %{ilvl: 85, influences: ["Shaper", "Hunter"]} = ring
    assert {:ok, _} = PoeNinja.items(b.ninja, "BaseType")
    assert Enum.count(requested_urls(b), &(&1 == stash_url("BaseType"))) == 1

    assert [_, %{type: "BaseType", kind: :stash, refresh: :on_demand}] = PoeNinja.types(b.ninja)
  end

  test "an idle on-demand type isn't refreshed and its expired data is dropped", ctx do
    types = [{:exchange, "Currency"}, {:stash, "BaseType", :on_demand}]
    b = stack(ctx, all_routes(), types: types)

    assert {:ok, _} = PoeNinja.items(b.ninja, "BaseType")
    idle?(b)
    key = {"Covens", :stash, "BaseType"}
    past = System.monotonic_time(:millisecond) - 1

    :sys.replace_state(b.ninja, fn s ->
      s
      |> put_in([:entries, key, :expires_at], past)
      |> put_in([:last_used, "BaseType"], past - 7_200_000)
    end)

    PoeNinja.refresh(b.ninja)
    idle?(b)
    assert Enum.count(requested_urls(b), &(&1 == stash_url("BaseType"))) == 1
    refute Map.has_key?(:sys.get_state(b.ninja).entries, key)
  end

  test "a type a caller waits for jumps the queue", ctx do
    gated =
      all_routes(%{
        exchange_url("Currency") => {:gate, self(), {:fixture, "ninja_exchange_currency_covens"}}
      })

    b = stack(ctx, gated, types: @all_types, request_gap_ms: 50)
    rates = Task.async(fn -> PoeNinja.rates(b.ninja) end)
    assert_receive {:fixture_gate, gate, _}, 1_000

    # While Currency is in flight, a price check asks for ClusterJewel.
    check = Task.async(fn -> PoeNinja.items(b.ninja, "ClusterJewel") end)
    eventually(fn -> :sys.get_state(b.ninja).item_waiters != [] end)
    send(gate, :open)

    assert {:ok, _} = Task.await(rates)
    assert {:ok, %{items: [_ | _]}} = Task.await(check)

    urls = requested_urls(b) -- [Urls.trade_leagues(), Urls.poe_ninja_index_state()]
    assert Enum.take(urls, 2) == [exchange_url("Currency"), stash_url("ClusterJewel")]
  end

  test "any failed type makes health degraded; its stale data is still served", ctx do
    expired = [headers: [{"cache-control", "max-age=1"}, {"age", "1"}]]

    b =
      stack(
        ctx,
        all_routes(%{
          stash_url("SkillGem") => [
            {:fixture, "ninja_stash_skillgem_covens", expired},
            {:error, :econnrefused}
          ]
        }),
        types: [{:exchange, "Currency"}, {:stash, "SkillGem"}, {:stash, "Map"}],
        floor_ttl_s: 0
      )

    assert {:ok, %{stale: false}} = PoeNinja.items(b.ninja, "SkillGem")
    idle?(b)
    PoeNinja.refresh(b.ninja)

    assert %{status: :degraded, detail: "showing cached data: network error"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :degraded && e
             end)

    assert {:ok, %{stale: true, items: [_ | _]}} = PoeNinja.items(b.ninja, "SkillGem")
    assert {:ok, %{stale: false}} = PoeNinja.rates(b.ninja)
  end

  test "a type that never loaded: :unavailable at once while backing off, health degraded",
       ctx do
    failing = {:fixture, "ninja_stash_skillgem_covens", status: 503}

    b =
      stack(ctx, all_routes(%{stash_url("SkillGem") => failing}),
        types: [{:exchange, "Currency"}, {:stash, "SkillGem"}]
      )

    assert {:error, :unavailable} = PoeNinja.items(b.ninja, "SkillGem")
    assert {:error, :unavailable} = PoeNinja.items(b.ninja, "SkillGem")
    assert Enum.count(requested_urls(b), &(&1 == stash_url("SkillGem"))) == 1

    assert %{status: :degraded, detail: "some prices unavailable: HTTP 503"} =
             eventually(fn ->
               e = health_entry(b.health, "poe_ninja")
               e.status == :degraded && e
             end)
  end
end
