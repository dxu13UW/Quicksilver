defmodule Quicksilver.Pricing.Estimate do
  @moduledoc """
  Pure price arithmetic for `price.result` (PROTOCOL "Price check").

    * `value/2`: `{"chaos", "divine"}` from a chaos amount and the league's
      `divine_chaos` (the same rate as `rates.update`).
    * `listings/3`: trade listings → chaos per listing. A listing's
      `currency` id is looked up among the poe.ninja rate rows by `id`
      (`"chaos"` is 1, and the trade ids of the common orbs equal poe.ninja's,
      verified 2026-11-23: `alch`, `divine`, `exalted`, ...), then by name via
      the trade static `Currency` entries (`id` → `text`). Listings without a
      price, or whose currency can't be converted, are skipped.
    * `trim_outliers/1`: drops prices below a third of the median.
    * `display/3`, `display_by_value/2`: PROTOCOL `price.display`, the one
      currency the client shows (majority of the used trade listings; poe.ninja
      and ties by value: divine from 1 divine up).
    * `spread/1`: low / median / high of the converted prices.
    * `trade_confidence/1`: from the number of converted listings (we fetch at
      most 10): **≥ 8 high, 4–7 medium, < 4 low**. A floor price (core or relaxed
      search after a strict one with < 2 results, PROTOCOL `match: "floor"`)
      is always low; `Quicksilver.Pricing` sets that (the core search too).
  """

  @doc "A price value in both currencies (chaos 2 decimals, divine 4)."
  @spec value(number(), number()) :: %{chaos: float(), divine: float()}
  def value(chaos, divine_chaos)
      when is_number(chaos) and is_number(divine_chaos) and divine_chaos > 0 do
    %{chaos: Float.round(chaos * 1.0, 2), divine: Float.round(chaos / divine_chaos, 4)}
  end

  @doc "Chaos value of each listing that can be converted, in listing order."
  @spec listings([map()], [map()], [map()] | nil) :: [float()]
  def listings(listings, rate_rows, static_groups \\ nil),
    do: listings |> converted(rate_rows, static_groups) |> Enum.map(&elem(&1, 0))

  @doc """
  Like `listings/3`, but keeps each listing's currency id:
  `[{chaos, currency}]`, in listing order.
  """
  @spec converted([map()], [map()], [map()] | nil) :: [{float(), String.t()}]
  def converted(listings, rate_rows, static_groups \\ nil) do
    by_id = Map.new(rate_rows, &{&1.id, &1.chaos})
    by_name = Map.new(rate_rows, &{&1.name, &1.chaos})

    names =
      for g <- static_groups || [],
          e <- g.entries,
          is_binary(e.text),
          into: %{},
          do: {e.id, e.text}

    for %{price: %{amount: amount, currency: cur}} <- listings,
        is_number(amount) and amount > 0,
        rate = rate(cur, by_id, by_name, names),
        rate != nil,
        do: {amount * rate * 1.0, cur}
  end

  defp rate("chaos", _by_id, _by_name, _names), do: 1.0

  defp rate(cur, by_id, by_name, names) do
    Map.get(by_id, cur) || Map.get(by_name, Map.get(names, cur))
  end

  @doc "Currency ids among `listings` that `rate_rows` can't convert by id."
  @spec unknown_currencies([map()], [map()]) :: [String.t()]
  def unknown_currencies(listings, rate_rows) do
    ids = MapSet.new(rate_rows, & &1.id)

    for %{price: %{currency: cur}} <- listings,
        cur != "chaos" and not MapSet.member?(ids, cur),
        uniq: true,
        do: cur
  end

  @doc """
  Drops listings below a third of the median (QA m4): the cheapest trade
  listings are often bait or mispriced and would drag `low` and the median
  down. An empty list stays empty.
  """
  @spec trim_outliers([number()]) :: [number()]
  def trim_outliers([]), do: []

  def trim_outliers([{_, _} | _] = converted) do
    {_low, median, _high} = converted |> Enum.map(&elem(&1, 0)) |> spread()
    Enum.filter(converted, &(elem(&1, 0) >= median / 3))
  end

  def trim_outliers(values) do
    {_low, median, _high} = spread(values)
    Enum.filter(values, &(&1 >= median / 3))
  end

  @doc """
  PROTOCOL `price.display` for a trade estimate: the currency most of the
  used listings (after `trim_outliers/1`) were priced in. A listing in
  `divine` counts as divine, any other currency as chaos. A tie goes by value
  (`display_by_value/2`).
  """
  @spec display([{number(), String.t()}], number(), number()) :: String.t()
  def display(used, median_chaos, divine_chaos) do
    divine = Enum.count(used, fn {_, cur} -> cur == "divine" end)
    chaos = length(used) - divine

    cond do
      divine > chaos -> "divine"
      chaos > divine -> "chaos"
      true -> display_by_value(median_chaos, divine_chaos)
    end
  end

  @doc "`\"divine\"` when the value is at least 1 divine, else `\"chaos\"`."
  @spec display_by_value(number(), number()) :: String.t()
  def display_by_value(median_chaos, divine_chaos) do
    if value(median_chaos, divine_chaos).divine >= 1, do: "divine", else: "chaos"
  end

  @doc "`{low, median, high}` of a non-empty list of chaos values."
  @spec spread([number()]) :: {float(), float(), float()}
  def spread([_ | _] = values) do
    sorted = Enum.sort(values)
    n = length(sorted)

    median =
      if rem(n, 2) == 1,
        do: Enum.at(sorted, div(n, 2)),
        else: (Enum.at(sorted, div(n, 2) - 1) + Enum.at(sorted, div(n, 2))) / 2

    {hd(sorted) * 1.0, median * 1.0, List.last(sorted) * 1.0}
  end

  @doc "Confidence of a trade estimate from the number of converted listings."
  @spec trade_confidence(non_neg_integer()) :: String.t()
  def trade_confidence(n) when n >= 8, do: "high"
  def trade_confidence(n) when n >= 4, do: "medium"
  def trade_confidence(_), do: "low"
end
