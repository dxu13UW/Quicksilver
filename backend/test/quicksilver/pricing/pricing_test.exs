defmodule Quicksilver.PricingTest do
  # PROTOCOL "Price check" price.result payloads. PC-3 (poe.ninja kinds make no
  # trade request), PC-4 (rares: one trade price check), PC-7 (not an item),
  # PC-8 (kill switch), PC-9 (low confidence → can_check_live; mode "trade"),
  # PC-2 (unsupported). Scripted source: every data-source call is reported.
  use ExUnit.Case, async: true
  @moduletag :capture_log

  alias Quicksilver.Pricing
  alias Quicksilver.Test.PricingScripted

  @samples Path.expand("../../../../shared/samples", __DIR__)

  @headhunter %{
    name: "Headhunter",
    base_type: "Leather Belt",
    variant: nil,
    links: nil,
    chaos: 10_000.0,
    divine: 50.0,
    listing_count: 31
  }

  defp sample(name), do: File.read!(Path.join(@samples, name))

  defp check(text, mode \\ "auto", arg \\ %{}, opts \\ []) do
    source = {PricingScripted, Map.put(arg, :test, self())}
    Pricing.check(text, mode, Keyword.put(opts, :source, source))
  end

  defp calls do
    receive do
      {:pricing_call, name, args} -> [{name, args} | calls()]
    after
      0 -> []
    end
  end

  # The client only opens links on this exact prefix (main session, 2026-11-23).
  defp assert_site_url(url),
    do: assert(String.starts_with?(url, "https://www.pathofexile.com/trade/"))

  defp trade_calls, do: for({:trade_price_check, _} = c <- calls(), do: c)

  test "PC-7: text that isn't an item → not_an_item, league null, no data-source calls" do
    assert {:ok, r} = check("hello world")
    assert r.status == "not_an_item"
    assert r.league == nil and r.item == nil
    assert calls() == []
  end

  describe "PC-3: poe.ninja kinds" do
    test "a unique: priced from poe.ninja, per protocol fields, no trade request" do
      text = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")

      assert {:ok, r} = check(text, "auto", %{prices: %{"UniqueAccessory" => [@headhunter]}})

      assert r.status == "priced"
      assert r.league == "Covens"
      assert r.source == "poe_ninja"
      assert r.item.name == "Headhunter"

      assert r.price == %{
               display: "divine",
               median: %{chaos: 10_000.0, divine: 50.0},
               low: nil,
               high: nil,
               stack_total: nil
             }

      assert r.confidence == "high"
      assert r.listing_count == 31
      assert r.fetched_at == "2026-11-23T18:00:00.000Z"
      assert r.stale == false
      assert r.can_check_live == false
      assert r.trade_url == nil and r.reason == nil
      assert trade_calls() == []
    end

    test "item_prices is asked with exact-match filters; fallback types never wait" do
      text = sample("sacred_orb.txt")
      assert {:ok, %{source: "trade_api"}} = check(text, "auto", %{prices: %{"Currency" => []}})

      [first, second | _] = for {:item_prices, [type, opts]} <- calls(), do: {type, opts}
      assert first == {"Currency", [league: "Covens", name: "Sacred Orb"]}
      assert {"Fragment", opts} = second
      assert opts[:name] == "Sacred Orb" and opts[:timeout] == 0
    end

    test "each poe.ninja kind: matched in its type, never a trade request" do
      cases = [
        {"sacred_orb.txt", "Currency", %{name: "Sacred Orb", chaos: 3.0, volume_chaos: 300.0}},
        {"div_card.txt", "DivinationCard", %{name: "The One With All", chaos: 40.0}},
        {"fragment_tier_1.txt", "Fragment", %{name: "Traumatic Fragment", chaos: 12.0}},
        {"transfigured_gem.txt", "SkillGem",
         %{
           name: "Lightning Tendrils of Eccentricity",
           gem_level: 20,
           gem_quality: 0,
           corrupted: true,
           chaos: 5.0,
           listing_count: 40
         }},
        {"large_cluster.txt", "ClusterJewel",
         %{
           name: "10% increased Elemental Damage",
           base_type: "Large Cluster Jewel",
           cluster_passives: 12,
           ilvl: 75,
           chaos: 2.0,
           listing_count: 40
         }}
      ]

      for {file, type, line} <- cases do
        assert {:ok, r} = check(sample(file), "auto", %{prices: %{type => [line]}})

        assert {r.status, r.source, r.price.median.chaos} == {"priced", "poe_ninja", line.chaos},
               file

        assert trade_calls() == [], file
      end
    end

    test "stack: price per unit, stack_total = median × stack size; divine from the league rate" do
      assert {:ok, r} =
               check(sample("div_card.txt"), "auto", %{
                 prices: %{"DivinationCard" => [%{name: "The One With All", chaos: 50.0}]}
               })

      assert r.price.median == %{chaos: 50.0, divine: 0.25}
      assert r.price.stack_total == %{chaos: 300.0, divine: 1.5}
    end

    test "PC-9: few listings → low confidence and can_check_live, still no trade request" do
      line = %{@headhunter | listing_count: 2}
      text = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")

      assert {:ok, r} = check(text, "auto", %{prices: %{"UniqueAccessory" => [line]}})
      assert r.confidence == "low"
      assert r.can_check_live == true
      assert trade_calls() == []

      assert {:ok, r} =
               check(text, "auto", %{prices: %{"UniqueAccessory" => [line]}, trade_enabled: false})

      assert r.can_check_live == false
    end

    test "poe.ninja down with nothing cached → upstream_unavailable, no trade request" do
      assert {:error, :upstream_unavailable, msg} =
               check(sample("sacred_orb.txt"), "auto", %{
                 prices: %{"Currency" => {:error, :unavailable}}
               })

      assert msg =~ "poe.ninja"
      assert trade_calls() == []
    end

    test "poe.ninja has data but no entry → the trade API (ADR-004)" do
      assert {:ok, r} =
               check(sample("sacred_orb.txt"), "auto", %{
                 prices: %{"Currency" => [%{name: "X", chaos: 1.0}]}
               })

      assert r.source == "trade_api"
      assert [{:trade_price_check, ["Covens", body, _]}] = trade_calls()
      assert body["query"]["type"] == "Sacred Orb"
    end
  end

  describe "PC-4: rares" do
    test "strict search, then ≤ 10 listings → low/median/high, listing count, trade_url" do
      prices = [{1, "chaos"}, {4, "alch"}, {1, "divine"}, {3, "unknown-orb"}, {nil, nil}]

      assert {:ok, r} =
               check(sample("rare_belt.txt"), "auto", %{
                 trade: fn _l, _b, _o -> {:ok, PricingScripted.check(prices, 57)} end
               })

      # Rare gear: the strict search alone (count 0), then the same body with
      # the fetch (its search is served from the trade client's cache).
      assert [
               {:trade_price_check, ["Covens", body, %{count: 0}]},
               {:trade_price_check, ["Covens", body, %{count: 10}]}
             ] = for({name, [l, b, o]} <- trade_calls(), do: {name, [l, b, Map.new(o)]})

      assert body["query"]["type"] == "Heavy Belt"
      assert r.match == "close"

      assert r.status == "priced"
      assert r.source == "trade_api"
      assert r.price.low == %{chaos: 1.0, divine: 0.005}
      assert r.price.median == %{chaos: 2.0, divine: 0.01}
      assert r.price.high == %{chaos: 200.0, divine: 1.0}
      assert r.price.stack_total == nil
      assert r.listing_count == 57
      assert r.confidence == "low"
      assert r.trade_url == "https://www.pathofexile.com/trade/search/Covens/abc"
      assert r.can_check_live == false
    end

    test "no listings → no_matches with the search's trade_url" do
      assert {:ok, r} =
               check(sample("rare_belt.txt"), "auto", %{
                 trade: fn _l, _b, _o -> {:ok, PricingScripted.check([], 0)} end
               })

      assert r.status == "no_matches"
      assert r.source == "trade_api"
      assert r.trade_url =~ "/trade/search/Covens/abc"
      assert_site_url(r.trade_url)
    end

    test "PC-8: kill switch off → trade_link (trade_api_disabled), zero trade requests" do
      assert {:ok, r} = check(sample("rare_belt.txt"), "auto", %{trade_enabled: false})
      assert r.status == "trade_link"
      assert r.reason == "trade_api_disabled"
      assert r.trade_url =~ "https://www.pathofexile.com/trade/search/Covens?q="
      assert_site_url(r.trade_url)
      assert r.item.name == "Blood Cord"
      assert trade_calls() == []
    end

    test "PC-8: locked out / unreachable → trade_link (trade_api_unavailable)" do
      for error <- [{:rate_limited, nil}, :unavailable, :bad_response, {:rejected, 400, "bad"}] do
        assert {:ok, r} =
                 check(sample("rare_belt.txt"), "auto", %{
                   trade: fn _, _, _ -> {:error, error} end
                 })

        assert {r.status, r.reason} == {"trade_link", "trade_api_unavailable"}
        assert r.trade_url =~ "?q="
        assert_site_url(r.trade_url)
      end
    end

    test "no rates for the league → trade_link without a request" do
      assert {:ok, r} =
               check(sample("rare_belt.txt"), "auto", %{rates: {:error, :league_not_covered}})

      assert {r.status, r.reason} == {"trade_link", "trade_api_unavailable"}
      assert trade_calls() == []
    end

    test "QA m4: listings below a third of the median are dropped" do
      prices = [{1, "chaos"}, {30, "chaos"}, {33, "chaos"}, {36, "chaos"}, {2, "chaos"}]

      assert {:ok, r} =
               check(sample("rare_belt.txt"), "auto", %{
                 trade: fn _l, _b, _o -> {:ok, PricingScripted.check(prices, 5)} end
               })

      assert r.price.low.chaos == 30.0
      assert r.price.median.chaos == 33.0
      assert r.price.high.chaos == 36.0
      assert r.confidence == "low"
    end

    test "QA m4: listings exist but none convertible -> trade_link with the search link" do
      assert {:ok, r} =
               check(sample("rare_belt.txt"), "auto", %{
                 trade: fn _l, _b, _o ->
                   {:ok, PricingScripted.check([{1, "mirror-shard-x"}, {2, "nope"}], 2)}
                 end
               })

      assert {r.status, r.reason} == {"trade_link", "trade_api_unavailable"}
      assert r.trade_url == "https://www.pathofexile.com/trade/search/Covens/abc"
      assert is_binary(r.message)
    end

    test "QA m3: no static data fetched before the gates (rates missing, cancelled)" do
      assert {:ok, %{status: "trade_link"}} =
               check(sample("rare_belt.txt"), "auto", %{rates: {:error, :league_not_covered}})

      refute Enum.any?(calls(), &match?({:trade_static, _}, &1))

      assert :cancelled =
               check(sample("rare_belt.txt"), "auto", %{}, before_trade: fn _ -> :cancelled end)

      refute Enum.any?(calls(), &match?({:trade_static, _}, &1))
    end

    test "cancelled before the first trade request: nothing sent" do
      assert :cancelled =
               check(sample("rare_belt.txt"), "auto", %{}, before_trade: fn _ -> :cancelled end)

      assert trade_calls() == []
    end

    test "cancelled in the queue → :cancelled" do
      assert :cancelled =
               check(sample("rare_belt.txt"), "auto", %{
                 trade: fn _, _, _ -> {:error, :cancelled} end
               })
    end
  end

  describe "PC-4: the strict → core → relaxed ladder for rare gear (PROTOCOL match)" do
    @strict_url "https://www.pathofexile.com/trade/search/Covens/strict"
    @core_url "https://www.pathofexile.com/trade/search/Covens/core"
    @relaxed_url "https://www.pathofexile.com/trade/search/Covens/relaxed"

    defp gloves, do: sample("rare_gloves_fractured_eater.txt")

    defp gloves_item do
      {:ok, item} = Quicksilver.Items.Parser.parse(gloves())
      item
    end

    # The bodies Pricing builds, from the same static stats the script serves
    # (that trimmed fixture has only the elemental resistance total, so the
    # gloves' core search here is "elemental resistance >= 34").
    defp bodies do
      alias Quicksilver.Pricing.{CorePriorities, TradeQuery}
      {_, _, raw} = Quicksilver.Integrations.FixtureHTTP.load("trade_data_stats")
      {:ok, stats} = Quicksilver.Integrations.Parser.trade_data(:stats, raw)
      {strict, _} = TradeQuery.build(gloves_item(), stats, nil)
      {core, _} = TradeQuery.core(gloves_item(), stats, nil, CorePriorities.defaults())
      {relaxed, _} = TradeQuery.build(gloves_item(), stats, nil, :relaxed)
      %{strict: strict, core: core, relaxed: relaxed}
    end

    # A scripted trade API answering by body: the strict search finds
    # `strict_total`, the core search `core_total`; with `count: 10` those
    # return listings. The relaxed search returns `relaxed`.
    defp ladder(strict_total, core_total, relaxed) do
      b = bodies()

      fn _league, body, opts ->
        listings = [{30, "chaos"}, {40, "chaos"}]

        cond do
          body == b.strict and opts[:count] == 0 ->
            {:ok, %{PricingScripted.check([], strict_total) | trade_url: @strict_url}}

          body == b.strict ->
            {:ok, %{PricingScripted.check(listings, strict_total) | trade_url: @strict_url}}

          body == b.core and opts[:count] == 0 ->
            {:ok, %{PricingScripted.check([], core_total) | trade_url: @core_url}}

          body == b.core and is_tuple(core_total) ->
            core_total

          body == b.core ->
            {:ok, %{PricingScripted.check(listings, core_total) | trade_url: @core_url}}

          body == b.relaxed ->
            relaxed
        end
      end
    end

    defp relaxed_check(prices, total),
      do: {:ok, %{PricingScripted.check(prices, total) | trade_url: @relaxed_url}}

    defp searched,
      do: for({:trade_price_check, [_, body, opts]} <- calls(), do: {body, opts[:count]})

    test "strict ≥ 2 → close, no other search (search, then the same body with the fetch)" do
      b = bodies()

      assert {:ok, %{match: "close", listing_count: 2, confidence: "low"}} =
               check(gloves(), "auto", %{trade: ladder(2, :unused, :unused)})

      assert searched() == [{b.strict, 0}, {b.strict, 10}]
    end

    test "strict 0 or 1 → core; core ≥ 1 → floor from core (no relaxed search)" do
      b = bodies()
      assert b.strict != b.core and b.core != b.relaxed

      for strict_total <- [0, 1] do
        assert {:ok, r} = check(gloves(), "auto", %{trade: ladder(strict_total, 1, :unused)})
        assert searched() == [{b.strict, 0}, {b.core, 0}, {b.core, 10}]

        assert r.status == "priced"
        assert r.match == "floor"
        assert r.confidence == "low"
        assert r.listing_count == 1
        assert r.trade_url == @strict_url
      end
    end

    test "core 0 → relaxed; floor from relaxed with the relaxed count" do
      b = bodies()
      # 10 listings would be "high" confidence for a close match.
      prices = for i <- 1..10, do: {100 + i, "chaos"}

      assert {:ok, r} = check(gloves(), "auto", %{trade: ladder(1, 0, relaxed_check(prices, 12))})
      assert searched() == [{b.strict, 0}, {b.core, 0}, {b.relaxed, 10}]

      assert r.status == "priced"
      assert r.source == "trade_api"
      assert r.match == "floor"
      assert r.confidence == "low"
      assert r.listing_count == 12
      assert r.trade_url == @strict_url
      assert r.price.median.chaos == 105.5
    end

    test "no priority stat → core skipped: strict, then relaxed" do
      b = bodies()
      trade = ladder(0, :unused, relaxed_check([{40, "chaos"}], 5))

      # An empty priority list for Gloves: nothing to search in core.
      assert {:ok, %{match: "floor", listing_count: 5}} =
               check(gloves(), "auto", %{trade: trade}, core_priorities: %{"Gloves" => []})

      assert searched() == [{b.strict, 0}, {b.relaxed, 10}]
    end

    test "relaxed search finds nothing → no_matches with the strict trade_url" do
      assert {:ok, r} = check(gloves(), "auto", %{trade: ladder(0, 0, relaxed_check([], 0))})
      assert r.status == "no_matches"
      assert r.match == nil
      assert r.trade_url == @strict_url
      assert r.listing_count == 0
    end

    test "a later search locked out / failing → trade_link with the strict URL" do
      for error <- [{:rate_limited, nil}, :unavailable, {:rejected, 400, "bad"}] do
        # The relaxed search fails ...
        assert {:ok, r} = check(gloves(), "auto", %{trade: ladder(0, 0, {:error, error})})

        assert {r.status, r.reason, r.trade_url, r.match} ==
                 {"trade_link", "trade_api_unavailable", @strict_url, nil}

        # ... or the core search's fetch.
        assert {:ok, r} = check(gloves(), "auto", %{trade: ladder(0, {:error, error}, :unused)})
        assert {r.status, r.trade_url} == {"trade_link", @strict_url}
      end

      assert :cancelled = check(gloves(), "auto", %{trade: ladder(0, 0, {:error, :cancelled})})
    end

    test "first (strict) search fails → trade_link with the strict query, no other search" do
      b = bodies()

      assert {:ok, r} =
               check(gloves(), "auto", %{trade: fn _, _, _ -> {:error, :unavailable} end})

      assert r.trade_url == Quicksilver.Integrations.Urls.trade_site_query("Covens", b.strict)
      assert [_one] = searched()
    end

    test "cancel switch: :more before strict and core, :final before the last call" do
      test = self()

      hook = fn league, phase ->
        send(test, {:hook, league, phase})
        :ok
      end

      phases = fn ->
        for {:hook, "Covens", phase} <- Process.info(self(), :messages) |> elem(1), do: phase
      end

      trade = ladder(0, 0, relaxed_check([{40, "chaos"}], 3))
      assert {:ok, _} = check(gloves(), "auto", %{trade: trade}, before_trade: hook)
      assert phases.() == [:more, :more, :final]
      flush_hooks()
      assert length(searched()) == 3

      assert {:ok, _} =
               check(gloves(), "auto", %{trade: ladder(0, 1, :unused)}, before_trade: hook)

      # strict, core, then the core fetch.
      assert phases.() == [:more, :more, :final]
      flush_hooks()
      _ = searched()

      # Cancelled between strict and core: nothing more.
      hook = fn _league, _phase -> :cancelled end
      first = fn _league, _phase -> :ok end
      once = once_then(first, hook)
      assert :cancelled = check(gloves(), "auto", %{trade: trade}, before_trade: once)
      assert [{_strict, 0}] = searched()

      # Cancelled between core and relaxed: no relaxed search.
      twice = once_then(first, once_then(first, hook))
      assert :cancelled = check(gloves(), "auto", %{trade: trade}, before_trade: twice)
      b = bodies()
      assert searched() == [{b.strict, 0}, {b.core, 0}]

      # One-call checks (not rare gear) get :final once.
      text = sample("viscera_poachers_leg.txt")
      assert {:ok, %{match: "close"}} = check(text, "auto", %{}, before_trade: hook_to(test))
      assert phases.() == [:final]
      flush_hooks()
    end

    test "match is nil for poe.ninja prices and non-priced statuses" do
      text = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")

      assert {:ok, %{source: "poe_ninja", match: nil}} =
               check(text, "auto", %{prices: %{"UniqueAccessory" => [@headhunter]}})

      assert {:ok, %{status: "trade_link", match: nil}} =
               check(gloves(), "auto", %{trade_enabled: false})

      assert {:ok, %{status: "not_an_item", match: nil}} = check("hello")
    end
  end

  # A 2-arity hook that answers with `first` once, then with `rest`.
  defp once_then(first, rest) do
    {:ok, used} = Agent.start_link(fn -> false end)

    fn league, phase ->
      if Agent.get_and_update(used, &{&1, true}),
        do: rest.(league, phase),
        else: first.(league, phase)
    end
  end

  defp hook_to(test) do
    fn league, phase ->
      send(test, {:hook, league, phase})
      :ok
    end
  end

  defp flush_hooks do
    receive do
      {:hook, _, _} -> flush_hooks()
    after
      0 -> :ok
    end
  end

  describe "price.display (one currency on the panel; 1 divine = 200 chaos here)" do
    defp trade_display(prices) do
      {:ok, r} =
        check(sample("rare_belt.txt"), "auto", %{
          trade: fn _l, _b, _o -> {:ok, PricingScripted.check(prices, length(prices))} end
        })

      r.price.display
    end

    test "trade: most used listings in divine -> divine" do
      assert trade_display([{1, "divine"}, {1, "divine"}, {150, "chaos"}]) == "divine"
    end

    test "trade: most in chaos (or other currencies) -> chaos, even above 1 divine" do
      assert trade_display([{250, "chaos"}, {600, "alch"}, {1, "divine"}]) == "chaos"
    end

    test "trade: a tie goes by value" do
      # median 210 c = 1.05 div
      assert trade_display([{1, "divine"}, {220, "chaos"}]) == "divine"
      # median 95 c
      assert trade_display([{0.5, "divine"}, {90, "chaos"}]) == "chaos"
    end

    test "trade: only listings kept after the outlier trim count" do
      # 1, 1 (chaos) are below a third of the 150 c median and dropped:
      # 150 chaos vs 200, 200 divine -> divine (3 chaos vs 2 divine before).
      prices = [{1, "chaos"}, {1, "chaos"}, {150, "chaos"}, {1, "divine"}, {1, "divine"}]
      assert trade_display(prices) == "divine"
    end

    defp ninja_display(chaos) do
      {:ok, r} =
        check(sample("sacred_orb.txt"), "auto", %{
          prices: %{"Currency" => [%{name: "Sacred Orb", chaos: chaos}]}
        })

      r.price
    end

    test "poe.ninja: by value, divine from 1 divine up" do
      assert ninja_display(50.0).display == "chaos"
      assert ninja_display(199.0).display == "chaos"
      assert ninja_display(200.0).display == "divine"
      assert ninja_display(9_000.0).display == "divine"
    end

    test "stack: display follows the per-unit price (stack_total in the same currency)" do
      # 2 Sacred Orbs at 150 c: unit 0.75 div -> chaos, though the stack is 1.5 div
      p = ninja_display(150.0)
      assert p.display == "chaos"
      assert p.stack_total == %{chaos: 300.0, divine: 1.5}
    end

    test "no price -> no display (price is null)" do
      assert {:ok, r} = check(sample("rare_belt.txt"), "auto", %{trade_enabled: false})
      assert r.price == nil
    end
  end

  test "PC-9: mode trade prices a poe.ninja kind with the trade API" do
    text = sample("foulborn_headhunter_ultra_rare.txt")

    assert {:ok, r} =
             check(text, "trade", %{prices: %{"UniqueAccessory" => [@headhunter]}})

    assert r.source == "trade_api"
    assert [{:trade_price_check, [_, body, _]}] = trade_calls()
    assert body["query"]["name"] == "Headhunter"
  end

  test "Viscera: one trade search by type, no rarity or stat filters; summary rarity other" do
    assert {:ok, r} =
             check(sample("viscera_poachers_leg.txt"), "auto", %{
               trade: fn _l, _b, _o ->
                 {:ok, PricingScripted.check([{3, "chaos"}, {4, "chaos"}])}
               end
             })

    assert r.status == "priced" and r.source == "trade_api"
    assert r.item.name == "Poacher's Leg"
    assert r.item.rarity == "other"
    assert r.price.median.chaos == 3.5

    assert [{:trade_price_check, ["Covens", body, _]}] = trade_calls()

    assert body == %{
             "query" => %{"status" => %{"option" => "online"}, "type" => "Poacher's Leg"},
             "sort" => %{"price" => "asc"}
           }
  end

  test "PC-2: an unsupported item → unsupported with a message and the league" do
    text = "Item Class: Quest Items\nRarity: Quest\nBook of Skill"
    assert {:ok, r} = check(text)
    assert r.status == "unsupported"
    assert r.league == "Covens"
    assert is_binary(r.message)
  end

  test "no league at all → upstream_unavailable" do
    assert {:error, :upstream_unavailable, _} =
             check(sample("rare_belt.txt"), "auto", %{league: nil, rates: {:error, :no_league}})
  end

  describe "strong_base (PROTOCOL 2026-11-26)" do
    @leviathan %{
      base_type: "Leviathan Gauntlets",
      min_item_level: 85,
      note: "Highest pure Armour"
    }

    test "set for every status with an item when the base qualifies; nil otherwise" do
      # trade_link (kill switch off)
      assert {:ok, %{status: "trade_link", strong_base: @leviathan}} =
               check(gloves(), "auto", %{trade_enabled: false})

      # priced (trade API, strict search found enough)
      trade = ladder(57, :unused, :unused)

      assert {:ok, %{status: "priced", strong_base: @leviathan}} =
               check(gloves(), "auto", %{trade: trade})

      # no_matches (the whole ladder found nothing)
      assert {:ok, %{status: "no_matches", strong_base: @leviathan}} =
               check(gloves(), "auto", %{trade: ladder(0, 0, relaxed_check([], 0))})

      # Heavy Belt needs ilvl 85; the sample is 84.
      assert {:ok, %{status: "trade_link", strong_base: nil}} =
               check(sample("rare_belt.txt"), "auto", %{trade_enabled: false})

      # A unique on poe.ninja, unsupported and not_an_item: the key is there, nil.
      text = sample("foulborn_headhunter_ultra_rare.txt") |> String.replace("Foulborn ", "")

      assert {:ok, %{status: "priced", strong_base: nil}} =
               check(text, "auto", %{prices: %{"UniqueAccessory" => [@headhunter]}})

      quest = "Item Class: Quest Items
Rarity: Quest
Book of Skill"
      assert {:ok, %{status: "unsupported", strong_base: nil}} = check(quest)
      assert {:ok, %{status: "not_an_item", strong_base: nil}} = check("hello")
    end

    test "no extra data-source call; an empty list (missing file) gives nil" do
      assert {:ok, %{strong_base: nil}} =
               check(gloves(), "auto", %{trade_enabled: false}, strong_bases: [])

      without = calls()

      assert {:ok, %{strong_base: @leviathan}} =
               check(gloves(), "auto", %{trade_enabled: false})

      assert calls() == without
    end
  end
end
