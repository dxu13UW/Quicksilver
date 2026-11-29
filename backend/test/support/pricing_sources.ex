defmodule Quicksilver.Test.PricingScripted do
  @moduledoc """
  `Quicksilver.Pricing.Source` with scripted answers. Every call is reported
  to `arg.test` as `{:pricing_call, name, args}`, so tests can assert which
  calls (in particular: trade requests) were made.

  `arg` keys (all optional except `:test`):

    * `:league` ("Covens"), `:rates` (`{:ok, rates()}`),
    * `:prices`: `%{poe.ninja type => [lines] | {:error, reason}}`; types not
      listed answer `{:error, :not_tracked}`,
    * `:trade_enabled` (true),
    * `:trade`: `fn league, body, opts -> result end` (default: `listings/0`
      as one search + fetch),
    * `:cancel`: `fn ref -> boolean end` (default false),
    * `:on_rates`: `fn -> any end`, run at the start of `rates/2`.

  Static trade data comes from the recorded fixtures.
  """

  @behaviour Quicksilver.Pricing.Source

  alias Quicksilver.Integrations.{FixtureHTTP, Parser, Urls}

  @fetched_at ~U[2026-11-23 18:00:00.000Z]

  def fetched_at, do: @fetched_at

  @doc "Rates with round numbers: 1 divine = 200 chaos, 1 alch = 0.5 chaos."
  def rates(league \\ "Covens") do
    row = fn id, name, chaos ->
      %{
        id: id,
        name: name,
        chaos: chaos,
        divine: chaos / 200.0,
        change_7d: nil,
        volume_chaos: nil
      }
    end

    %{
      league: league,
      source: "poe_ninja",
      fetched_at: @fetched_at,
      stale: false,
      divine_chaos: 200.0,
      rates: [
        row.("divine", "Divine Orb", 200.0),
        row.("chaos", "Chaos Orb", 1.0),
        row.("alch", "Orb of Alchemy", 0.5)
      ]
    }
  end

  @doc "A trade price check result with the given `[{amount, currency}]` prices."
  def check(prices, total \\ 57) do
    %{
      league: "Covens",
      search_id: "abc",
      total: total,
      inexact: false,
      trade_url: "https://www.pathofexile.com/trade/search/Covens/abc",
      fetched_at: @fetched_at,
      cached: false,
      listings:
        for {{amount, cur}, i} <- Enum.with_index(prices) do
          %{
            id: "l#{i}",
            price: amount && %{amount: amount, currency: cur, type: "~price"},
            indexed_at: nil,
            item: %{}
          }
        end
    }
  end

  @doc "poe.ninja data as `item_prices/2` returns it."
  def prices_data(type, lines, league \\ "Covens"),
    do: %{league: league, type: type, fetched_at: @fetched_at, stale: false, items: lines}

  @impl true
  def current_league(arg), do: report(arg, :current_league, [], Map.get(arg, :league, "Covens"))

  @impl true
  def rates(arg, opts) do
    # `:on_rates` (fn -> any) runs first, e.g. to hold a check before its
    # trade step.
    if fun = Map.get(arg, :on_rates), do: fun.()

    report(
      arg,
      :rates,
      [opts],
      Map.get(arg, :rates, {:ok, rates(Map.get(arg, :league, "Covens"))})
    )
  end

  @impl true
  def item_prices(arg, type, opts) do
    answer =
      case Map.get(Map.get(arg, :prices, %{}), type) do
        nil -> {:error, :not_tracked}
        {:error, _} = e -> e
        lines -> {:ok, prices_data(type, filter(lines, opts))}
      end

    report(arg, :item_prices, [type, opts], answer)
  end

  @impl true
  def trade_enabled?(arg),
    do: report(arg, :trade_enabled?, [], Map.get(arg, :trade_enabled, true))

  @impl true
  def trade_price_check(arg, league, body, opts) do
    send(arg.test, {:pricing_call, :trade_price_check, [league, body, opts]})

    case Map.get(arg, :trade) do
      nil -> {:ok, check([{1, "chaos"}, {2, "chaos"}, {3, "chaos"}])}
      fun -> fun.(league, body, opts)
    end
  end

  @impl true
  def trade_static(arg, kind) do
    {_, _, body} = FixtureHTTP.load("trade_data_#{kind}")
    report(arg, :trade_static, [kind], Parser.trade_data(kind, body))
  end

  @impl true
  def trade_url(_arg, league, id) when is_binary(id), do: Urls.trade_site_search(league, id)
  def trade_url(_arg, league, query), do: Urls.trade_site_query(league, query)

  @impl true
  def cancel_trade(arg, ref) do
    send(arg.test, {:pricing_call, :cancel_trade, [ref]})
    Map.get(arg, :cancel, fn _ -> false end).(ref)
  end

  # Exact-match :name / :base_type filters, as Integrations.item_prices/2 does.
  defp filter(lines, opts) do
    Enum.filter(lines, fn l ->
      Enum.all?(Keyword.take(opts, [:name, :base_type]), fn {k, v} -> Map.get(l, k) == v end)
    end)
  end

  defp report(arg, name, args, answer) do
    send(arg.test, {:pricing_call, name, args})
    answer
  end
end

defmodule Quicksilver.Test.PricingStack do
  @moduledoc """
  `Quicksilver.Pricing.Source` over an isolated integrations stack
  (`Quicksilver.IntegrationsCase.start_base/2` + leagues, poe.ninja, trade):
  the real code paths, on the fixture HTTP adapter.
  """

  @behaviour Quicksilver.Pricing.Source

  alias Quicksilver.Integrations.{Leagues, PoeNinja, Trade, Urls}

  @impl true
  def current_league(b), do: Leagues.current(b.leagues)

  @impl true
  def rates(b, opts), do: PoeNinja.rates(b.ninja, opts)

  @impl true
  def item_prices(b, type, opts), do: PoeNinja.items(b.ninja, type, opts)

  @impl true
  def trade_enabled?(b), do: Trade.enabled?(b.trade)

  @impl true
  def trade_price_check(b, league, body, opts), do: Trade.price_check(b.trade, league, body, opts)

  @impl true
  def trade_static(b, kind), do: Trade.static_data(b.trade, kind)

  @impl true
  def trade_url(_b, league, id) when is_binary(id), do: Urls.trade_site_search(league, id)
  def trade_url(_b, league, query), do: Urls.trade_site_query(league, query)

  @impl true
  def cancel_trade(b, ref), do: Trade.cancel(b.trade, ref)
end
