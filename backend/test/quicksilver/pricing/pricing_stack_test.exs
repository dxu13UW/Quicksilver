defmodule Quicksilver.PricingStackTest do
  # The real integrations stack (Leagues, PoeNinja, Trade, RateLimiter) on the
  # fixture HTTP adapter: what actually goes over HTTP for a price check.
  # PC-3 (no trade request for a poe.ninja match), PC-4 (exactly one search +
  # one fetch), PC-8 (kill switch: zero trade requests), NFR-API-4.
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :tmp_dir
  @moduletag :capture_log

  alias Quicksilver.Integrations.{Leagues, PoeNinja}
  alias Quicksilver.Pricing
  alias Quicksilver.Test.PricingStack

  @samples Path.expand("../../../../shared/samples", __DIR__)

  setup ctx do
    {_, _, search} = FixtureHTTP.load("trade_search_covens")
    ids = Enum.take(search["result"], 10)

    routes = %{
      Urls.trade_leagues() => {:fixture, "trade_leagues"},
      Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
      Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
        {:fixture, "ninja_exchange_currency_covens"},
      Urls.poe_ninja_stash_overview("Covens", "UniqueAccessory") =>
        {:fixture, "ninja_stash_uniqueaccessory_covens"},
      Urls.trade_search("Covens") => {:fixture, "trade_search_covens"},
      Urls.trade_fetch(ids, search["id"]) => {:fixture, "trade_fetch_covens"},
      Urls.trade_data(:stats) => {:fixture, "trade_data_stats"},
      Urls.trade_data(:items) => {:fixture, "trade_data_items"},
      Urls.trade_data(:static) => {:fixture, "trade_data_static"}
    }

    b = start_base(routes, ctx.tmp_dir, margin_ms: 0)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, auto_refresh: true)
    {:ok, _} = PoeNinja.rates(b.ninja)
    eventually(fn -> match?({:ok, _}, PoeNinja.items(b.ninja, "UniqueAccessory")) end)
    start_trade(b)
    %{b: b, search_id: search["id"]}
  end

  defp price(b, file, mode \\ "auto") do
    Pricing.check(File.read!(Path.join(@samples, file)), mode, source: {PricingStack, b})
  end

  defp trade_requests(b) do
    for {method, url, _} <- FixtureHTTP.requests(b.adapter),
        String.contains?(url, "/api/trade/search/") or String.contains?(url, "/api/trade/fetch/"),
        do: {method, url}
  end

  # Every trade API URL (search, fetch, static data) except the league list,
  # which the dashboard fetches anyway.
  defp trade_api_urls(b) do
    for url <- requested_urls(b),
        String.contains?(url, "/api/trade/"),
        not String.ends_with?(url, "/api/trade/data/leagues"),
        do: url
  end

  test "PC-4: a rare makes exactly one search and one fetch, priced from the listings",
       %{b: b} = ctx do
    assert {:ok, r} = price(b, "rare_belt.txt")

    assert [{"POST", search_url}, {"GET", fetch_url}] = trade_requests(b)
    assert search_url == Urls.trade_search("Covens")
    assert fetch_url =~ "/api/trade/fetch/"

    # The body sent is the one built from the parsed mods.
    [body] = for b <- FixtureHTTP.request_bodies(b.adapter), b != nil, do: b
    assert body["query"]["type"] == "Heavy Belt"
    # Pseudo totals (life incl. Strength, elemental resistance); filler dropped.
    assert [%{"type" => "and", "filters" => filters}] = body["query"]["stats"]

    assert Enum.map(filters, & &1["id"]) == [
             "pseudo.pseudo_total_life",
             "pseudo.pseudo_total_elemental_resistance"
           ]

    # 10 listings at 1 alch each, converted with the league's poe.ninja rate.
    assert r.status == "priced"
    assert r.source == "trade_api"
    assert r.price.low == r.price.high
    assert r.price.median.chaos > 0
    assert r.listing_count == 10_000
    assert r.confidence == "high"
    assert r.trade_url == "https://www.pathofexile.com/trade/search/Covens/" <> ctx.search_id
    # Rare gear: the strict search found >= 2; its second call (with the
    # fetch) was served from the search cache, so still one POST.
    assert r.match == "close"
  end

  # The recorded search with `total` results (ids trimmed to match).
  defp search_with(id, total) do
    fn body ->
      %{body | "id" => id, "total" => total, "result" => Enum.take(body["result"], total)}
    end
  end

  test "PC-4 ladder: strict < 2 → core ≥ 1 → floor from core (2 searches, 1 fetch)",
       %{b: b} = ctx do
    # Strict finds 1 listing; core the recorded 10,000 (ids as recorded, so
    # the fetch route matches).
    FixtureHTTP.put_routes(b.adapter, %{
      Urls.trade_search("Covens") => [
        {:fixture, "trade_search_covens", body: search_with("strict1", 1)},
        {:fixture, "trade_search_covens"}
      ]
    })

    assert {:ok, r} = price(b, "rare_gloves_fractured_eater.txt")

    # The core search's fetch call was served from the search cache: 2 POSTs.
    assert [{"POST", _}, {"POST", _}, {"GET", fetch_url}] = trade_requests(b)
    assert fetch_url =~ "query=" <> ctx.search_id

    [strict_body, core_body] = for b <- FixtureHTTP.request_bodies(b.adapter), b != nil, do: b
    assert strict_body["query"]["filters"]["armour_filters"]["filters"]["ar"] == %{"min" => 999}
    assert [%{"type" => "and"}] = strict_body["query"]["stats"]
    # Core: the gloves' first 2 priority stats this trimmed stats fixture has
    # (no chaos total in it: life, then elemental resistance), at 100%; no
    # armour filter.
    refute Map.has_key?(core_body["query"]["filters"], "armour_filters")

    assert core_body["query"]["stats"] == [
             %{
               "type" => "and",
               "filters" => [
                 %{"id" => "pseudo.pseudo_total_life", "value" => %{"min" => 123}},
                 %{"id" => "pseudo.pseudo_total_elemental_resistance", "value" => %{"min" => 34}}
               ]
             }
           ]

    assert r.status == "priced"
    assert r.match == "floor"
    assert r.confidence == "low"
    assert r.listing_count == 10_000
    assert r.trade_url == "https://www.pathofexile.com/trade/search/Covens/strict1"
  end

  test "PC-4 ladder: strict < 2 → core 0 → relaxed (3 searches, 1 fetch)", %{b: b} = ctx do
    FixtureHTTP.put_routes(b.adapter, %{
      Urls.trade_search("Covens") => [
        {:fixture, "trade_search_covens", body: search_with("strict1", 1)},
        {:fixture, "trade_search_covens", body: search_with("core0", 0)},
        {:fixture, "trade_search_covens"}
      ]
    })

    assert {:ok, r} = price(b, "rare_gloves_fractured_eater.txt")

    assert [{"POST", _}, {"POST", _}, {"POST", _}, {"GET", fetch_url}] = trade_requests(b)
    assert fetch_url =~ "query=" <> ctx.search_id

    [_strict, _core, relaxed] = for b <- FixtureHTTP.request_bodies(b.adapter), b != nil, do: b
    refute Map.has_key?(relaxed["query"]["filters"], "armour_filters")
    assert [%{"filters" => filters}] = relaxed["query"]["stats"]
    assert Enum.map(filters, & &1["value"]["min"]) == [98, 27]

    assert r.match == "floor"
    assert r.listing_count == 10_000
    assert r.trade_url == "https://www.pathofexile.com/trade/search/Covens/strict1"
  end

  test "PC-3: a unique poe.ninja prices makes no trade request", %{b: b} do
    assert {:ok, r} = price(b, "foulborn_headhunter_ultra_rare.txt")
    assert r.source == "poe_ninja"
    assert r.item.name == "Foulborn Headhunter"
    assert trade_requests(b) == []
    assert trade_api_urls(b) == []
  end

  test "PC-8: kill switch off → trade_link, zero trade API requests of any kind", %{b: b} do
    :ok = Quicksilver.Settings.put(b.settings, "trade_api_enabled", false)

    assert {:ok, r} = price(b, "rare_belt.txt")
    assert r.status == "trade_link"
    assert r.reason == "trade_api_disabled"
    assert r.trade_url =~ "/trade/search/Covens?q="
    assert trade_api_urls(b) == []
  end
end
