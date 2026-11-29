defmodule Quicksilver.Pricing do
  @moduledoc """
  Price checks (PLAN B4; PROTOCOL "Price check"; ADR-004; REQUIREMENTS PC-3,
  PC-4, PC-6..PC-9).

  `check/3` takes clipboard text, `price/3` a parsed item; both return the
  `price.result` payload (`{:ok, payload}`), a protocol error
  (`{:error, code, message}`), or `:cancelled` (a `price.cancel` dropped the
  check; nothing more is sent).

  The pure parts live in `Quicksilver.Pricing.Route` (which source),
  `Quicksilver.Pricing.Ninja` (poe.ninja matching and confidence),
  `Quicksilver.Pricing.TradeQuery` (the trade search body) and
  `Quicksilver.Pricing.Estimate` (conversion, low/median/high). This module
  only sequences the data-source calls, so it blocks (cold caches, the trade
  queue): run it in a task.

  ## Flow

    1. League: the active league; on a cold start the rates call waits for
       one. None at all → `upstream_unavailable`.
    2. Rates: the league's poe.ninja currency rates (for `divine` and to
       convert trade listings).
    3. Route (`Route.route/2`):
       * `{:unsupported, msg}` → `unsupported`.
       * poe.ninja kinds → the first matching line → `priced`. **No trade
         request is made for a match** (PC-3). Low confidence sets
         `can_check_live` when the trade API is enabled (PC-9).
         If the expected type has no data (poe.ninja down, nothing cached, or
         the league not covered) and no other type matched →
         `upstream_unavailable`. If poe.ninja has data but no entry for the
         item → the trade API, as below (ADR-004 "anything poe.ninja has no
         match for").
       * trade → kill switch off → `trade_link` / `trade_api_disabled` with a
         link to the unsent query, **zero trade requests** (PC-8). No rates
         for the league → `trade_link` / `trade_api_unavailable` (listings
         couldn't be converted; nothing is sent). Otherwise **one search +
         one fetch of ≤ 10 listings** (PC-4) → `priced` (low / median / high,
         after dropping listings below a third of the median, `match:
         "close"`) or `no_matches`; listings that exist but can't be converted
         → `trade_link` / `trade_api_unavailable` with the search's link.
         Static trade data is fetched only after the kill-switch, rates and
         cancel gates. Rate-limited beyond the wait the backend accepts,
         unreachable, or a changed response → `trade_link` /
         `trade_api_unavailable`.
       * rare gear (`TradeQuery.strict?/1`) goes down the **strict → core →
         relaxed** ladder (PC-4, 2026-11-24/25), at most **3 searches + 1
         fetch**, below.

  ## The ladder (rare gear)

  Each step runs only when the one before came up short.

    1. **Strict** (`TradeQuery.build/3`): the search alone
       (`trade_price_check` with `count: 0`: a search, no fetch). Total ≥ 2
       → `trade_price_check` again with the same body and `count: 10`. The
       trade client serves the search from its 5-minute search cache (same
       league + body), so only the fetch is sent → `priced`, `match:
       "close"`.
    2. **Core** (`TradeQuery.core/4`: the 2 key stats at 100%, priorities
       from `CorePriorities`), skipped when the item has no priority stat.
       The search alone; total ≥ 1 → the same body again with the fetch
       (cached search) → a floor result with `listing_count` = the core
       total.
    3. **Relaxed** (`TradeQuery.build(..., :relaxed)`), only when core found
       0 or was skipped: search + fetch → a floor result with the relaxed
       total. Nothing → `no_matches` with the strict link.

  A **floor** result is `priced`, `match: "floor"`, `confidence: "low"`,
  `trade_url` = the **strict** search's link (PROTOCOL `match`). A failure
  of any call after the first (lockout, unreachable, ...) → `trade_link`
  with the strict link.

  Every call goes through the same RateLimiter queue (so `price.pending`
  works for every search) under the same `:ref`. The `:before_trade` hook
  runs before each call: `:more` before the strict search and before core,
  `:final` before the check's last call. A `price.cancel` between any two
  calls stops the rest; see `Quicksilver.Gateway.Handlers.Price` "Cancel
  switch".

  Never retried (ADR-004, NFR-API-4): every outcome is final.

  ## Options

    * `:source`: `{module, arg}` implementing `Quicksilver.Pricing.Source`
      (default: the app's `Quicksilver.Integrations`).
    * `:ref`, `:notify`, `:max_wait_s`: passed to the trade price check
      (`:notify` receives the `:trade_queued` messages that become
      `price.pending`).
    * `:before_trade`: `fn league, phase -> :ok | :cancelled end` (or
      `fn league -> ... end`, called only before the first call), the
      gateway's cancel switch. Called right before the first trade call with
      phase `:more` when another trade call may follow (strict, core) or
      `:final` when it is the check's last, and again before every later
      call of the ladder. `:cancelled` stops the check: no further request
      is sent.
    * `:core_priorities`: the core search priorities (default:
      `Quicksilver.Pricing.CorePriorities.get/0`, the priv file).
    * `:strong_bases`: the strong-base list (default:
      `Quicksilver.Pricing.StrongBases.get/0`, the priv file).

  ## Strong bases

  Every `price.result` that has an `item` (`priced`, `no_matches`,
  `trade_link`, `unsupported`) also gets PROTOCOL `strong_base`
  (`StrongBases.lookup/2`; `nil` when the item isn't one). It is a local,
  in-memory lookup on the parsed item: no data-source call, no request.
    * `:timeout`: how long (ms) the rates call may wait on a cold start
      (default 15,000).
  """

  require Logger

  alias Quicksilver.Items.{Item, Parser}
  alias Quicksilver.Pricing.{CorePriorities, Estimate, Ninja, Route, StrongBases, TradeQuery}

  @type outcome :: {:ok, map()} | {:error, atom(), String.t()} | :cancelled

  @fetch_count 10

  @doc "Parses `text` and prices it. Not an item → `not_an_item` (PC-7)."
  @spec check(term(), String.t(), keyword()) :: outcome()
  def check(text, mode \\ "auto", opts \\ []) do
    case Parser.parse(text) do
      {:ok, item} -> price(item, mode, opts)
      {:error, :not_an_item} -> {:ok, not_an_item()}
    end
  end

  @doc "The `price.result` payload for text that isn't an item."
  @spec not_an_item() :: map()
  def not_an_item,
    do: result("not_an_item", nil, nil, message: "That doesn't look like a Path of Exile item.")

  @doc "Prices a parsed item. See the moduledoc."
  @spec price(Item.t(), String.t(), keyword()) :: outcome()
  def price(%Item{} = item, mode \\ "auto", opts \\ []) do
    src = Keyword.get(opts, :source, {Quicksilver.Pricing.Source.Integrations, nil})
    timeout = Keyword.get(opts, :timeout, 15_000)
    summary = Item.summary(item)

    case league_and_rates(src, timeout) do
      {:ok, league, rates} ->
        ctx = %{src: src, item: item, summary: summary, league: league, rates: rates, opts: opts}
        route = Route.route(item, mode)

        Logger.debug(
          "pricing: #{inspect(summary.name)} (#{summary.item_class}) → #{inspect(route)}"
        )

        route
        |> run(ctx)
        |> put_strong_base(item, opts)

      {:error, message} ->
        {:error, :upstream_unavailable, message}
    end
  end

  # PROTOCOL `strong_base`: on every result that has an item.
  defp put_strong_base({:ok, %{item: %{}} = payload}, item, opts) do
    bases = Keyword.get_lazy(opts, :strong_bases, &StrongBases.get/0)
    {:ok, %{payload | strong_base: StrongBases.lookup(item, bases)}}
  end

  defp put_strong_base(outcome, _item, _opts), do: outcome

  # --- League and rates -------------------------------------------------------------

  defp league_and_rates(src, timeout) do
    league = call(src, :current_league, [])

    rates =
      case call(src, :rates, [[timeout: timeout]]) do
        {:ok, r} -> r
        {:error, _} -> nil
      end

    cond do
      league == nil and rates == nil ->
        {:error, "No league is known yet, so there are no prices to check."}

      league == nil ->
        {:ok, rates.league, rates}

      rates != nil and rates.league == league ->
        {:ok, league, rates}

      true ->
        {:ok, league, nil}
    end
  end

  # --- Routes --------------------------------------------------------------------------

  defp run({:unsupported, message}, ctx),
    do: {:ok, result("unsupported", ctx.league, ctx.summary, message: message)}

  defp run(:trade, ctx), do: trade(ctx)

  defp run({:ninja, [primary | _] = kinds}, ctx) do
    case ninja_lookup(kinds, ctx) do
      {:found, line, quality, data} ->
        ninja_result(line, quality, data, ctx)

      {:miss, errors} ->
        case Map.get(errors, primary) do
          nil ->
            Logger.info("pricing: no poe.ninja entry for #{inspect(ctx.summary.name)}; trade API")
            trade(ctx)

          reason ->
            {:error, :upstream_unavailable, ninja_message(reason)}
        end
    end
  end

  # The expected type may wait for a cold cache (item_prices' default
  # timeout); fallback types are read from cache only (`timeout: 0`), so a
  # miss never waits once per exchange type.
  defp ninja_lookup([primary | _] = kinds, ctx) do
    Enum.reduce_while(kinds, {:miss, %{}}, fn kind, {:miss, errors} ->
      opts = [league: ctx.league] ++ Ninja.filters(kind, ctx.item)
      opts = if kind == primary, do: opts, else: Keyword.put(opts, :timeout, 0)

      case call(ctx.src, :item_prices, [Route.ninja_type(kind), opts]) do
        {:ok, data} ->
          case Ninja.match(kind, ctx.item, data.items) do
            {:ok, line, quality} -> {:halt, {:found, line, quality, data}}
            :no_match -> {:cont, {:miss, errors}}
          end

        {:error, :not_tracked} ->
          {:cont, {:miss, errors}}

        {:error, reason} ->
          {:cont, {:miss, Map.put(errors, kind, reason)}}
      end
    end)
  end

  defp ninja_message(:league_not_covered), do: "poe.ninja has no prices for this league."

  defp ninja_message(_),
    do: "poe.ninja can't be reached and there are no saved prices for this item yet."

  defp ninja_result(line, quality, data, ctx) do
    divine_chaos =
      cond do
        ctx.rates != nil -> ctx.rates.divine_chaos
        is_number(data[:divine_chaos]) -> data.divine_chaos
        is_number(line[:divine]) and line.divine > 0 -> line.chaos / line.divine
        true -> nil
      end

    if divine_chaos == nil do
      {:error, :upstream_unavailable, "poe.ninja's currency rates aren't available right now."}
    else
      confidence = Ninja.confidence(line, quality)

      {:ok,
       result("priced", ctx.league, ctx.summary,
         source: "poe_ninja",
         price:
           prices(
             line.chaos,
             nil,
             nil,
             divine_chaos,
             ctx.item,
             Estimate.display_by_value(line.chaos, divine_chaos)
           ),
         confidence: confidence,
         listing_count: Ninja.listing_count(line),
         fetched_at: Quicksilver.Time.iso8601_ms(data.fetched_at),
         stale: data.stale == true,
         can_check_live: confidence == "low" and call(ctx.src, :trade_enabled?, [])
       )}
    end
  end

  # --- Trade API ---------------------------------------------------------------------

  # Gates first (QA m3): kill switch, rates, cancel. Only a check that will
  # really search may fetch static data; with the kill switch off, static
  # data is read from cache only (the trade client sends nothing then).
  defp trade(ctx) do
    cond do
      not call(ctx.src, :trade_enabled?, []) ->
        q = query(ctx)
        trade_link(ctx, q.body, "trade_api_disabled", "The trade API is turned off in settings.")

      ctx.rates == nil ->
        {body, _info} = TradeQuery.build(ctx.item, nil, nil)

        trade_link(
          ctx,
          body,
          "trade_api_unavailable",
          "Currency rates for this league aren't available, so listings can't be compared."
        )

      true ->
        phase = if TradeQuery.strict?(ctx.item), do: :more, else: :final

        case before_trade(ctx, phase, true) do
          :cancelled ->
            :cancelled

          :ok ->
            case query(ctx) do
              %{body: body, stats: nil} when ctx.item.rarity in [:rare, :magic] ->
                trade_link(
                  ctx,
                  body,
                  "trade_api_unavailable",
                  "The trade API can't be reached right now."
                )

              %{body: body, relaxed: nil} ->
                trade_search(ctx, body)

              q ->
                strict_first(ctx, q)
            end
        end
    end
  end

  # The gateway's cancel switch (see the moduledoc). A 1-arity hook only
  # guards the first trade call.
  defp before_trade(ctx, phase, first?) do
    case Keyword.get(ctx.opts, :before_trade) do
      fun when is_function(fun, 2) -> fun.(ctx.league, phase)
      fun when is_function(fun, 1) and first? -> fun.(ctx.league)
      _ -> :ok
    end
  end

  # %{body: the search body (strict for rare gear), core / relaxed: the
  # ladder's other bodies for rare gear (else nil; core also nil when the
  # item has no priority stat), stats: the stats data used (nil if none)}.
  defp query(ctx) do
    item = ctx.item
    stats = if item.rarity in [:rare, :magic], do: static(ctx, :stats)

    items =
      if (item.rarity == :magic and item.base_type == nil) or item.rarity == :gem,
        do: static(ctx, :items)

    {body, info} = TradeQuery.build(item, stats, items)

    if info.unmatched != [] do
      Logger.debug("pricing: mods without a trade stat: #{inspect(info.unmatched)}")
    end

    {core, relaxed} =
      if info.mode == :strict do
        priorities = Keyword.get_lazy(ctx.opts, :core_priorities, &CorePriorities.get/0)

        core =
          case TradeQuery.core(item, stats, items, priorities) do
            {core, core_info} ->
              Logger.debug("pricing: core search on #{inspect(core_info.keys)}")
              core

            nil ->
              nil
          end

        {core, item |> TradeQuery.build(stats, items, :relaxed) |> elem(0)}
      else
        {nil, nil}
      end

    %{body: body, core: core, relaxed: relaxed, stats: stats}
  end

  # One search + fetch: everything but rare gear.
  defp trade_search(ctx, body) do
    case trade_call(ctx, body, @fetch_count) do
      {:ok, check} -> trade_result(check, ctx, "close")
      {:error, reason} -> trade_failure(reason, ctx, body, nil)
    end
  end

  # Rare gear (moduledoc "The ladder"): at most 3 searches + 1 fetch.
  defp strict_first(ctx, %{body: strict} = q) do
    case trade_call(ctx, strict, 0) do
      {:ok, %{total: total} = s} when total >= 2 ->
        fetch_from(ctx, strict, s, &trade_result(&1, ctx, "close"))

      {:ok, s} when q.core != nil ->
        Logger.info("pricing: strict search found #{s.total}; core search")
        core_step(ctx, q, s)

      {:ok, s} ->
        Logger.info("pricing: strict search found #{s.total}; no core stats; relaxed search")
        relaxed_step(ctx, q, s)

      {:error, reason} ->
        trade_failure(reason, ctx, strict, nil)
    end
  end

  defp core_step(ctx, q, strict) do
    with :ok <- before_trade(ctx, :more, false),
         {:ok, c} <- trade_call(ctx, q.core, 0) do
      if c.total >= 1 do
        fetch_from(ctx, q.core, strict, &floor_result(&1, strict, ctx))
      else
        Logger.info("pricing: core search found nothing; relaxed search")
        relaxed_step(ctx, q, strict)
      end
    else
      :cancelled -> :cancelled
      {:error, reason} -> trade_failure(reason, ctx, q.core, strict.trade_url)
    end
  end

  defp relaxed_step(ctx, q, strict) do
    with :ok <- before_trade(ctx, :final, false) do
      case trade_call(ctx, q.relaxed, @fetch_count) do
        {:ok, check} -> floor_result(check, strict, ctx)
        {:error, reason} -> trade_failure(reason, ctx, q.relaxed, strict.trade_url)
      end
    end
  end

  # The last call for a search already made: the same body again, now with
  # the fetch. The search is served from the trade client's search cache, so
  # only the fetch is sent.
  defp fetch_from(ctx, body, strict, on_check) do
    with :ok <- before_trade(ctx, :final, false) do
      case trade_call(ctx, body, @fetch_count) do
        {:ok, check} -> on_check.(check)
        {:error, reason} -> trade_failure(reason, ctx, body, strict.trade_url)
      end
    end
  end

  defp trade_call(ctx, body, count) do
    opts =
      ctx.opts
      |> Keyword.take([:ref, :notify, :max_wait_s])
      |> Keyword.put(:count, count)

    call(ctx.src, :trade_price_check, [ctx.league, body, opts])
  end

  # `url`: the link to use instead of one for `body` (a search already made).
  defp trade_failure(:cancelled, _ctx, _body, _url), do: :cancelled

  defp trade_failure(:disabled, ctx, body, url),
    do:
      trade_link(
        ctx,
        url || body,
        "trade_api_disabled",
        "The trade API is turned off in settings."
      )

  defp trade_failure({:rate_limited, _until}, ctx, body, url) do
    trade_link(
      ctx,
      url || body,
      "trade_api_unavailable",
      "The trade API is rate-limited for longer than Quicksilver waits."
    )
  end

  defp trade_failure({:rejected, status, message}, ctx, body, url) do
    # A query GGG refuses is our bug (DATA_SOURCES: avoid 4xx). Logged, not retried.
    Logger.error(
      "pricing: trade search rejected (#{status}, #{inspect(message)}): #{inspect(body)}"
    )

    trade_link(ctx, url || body, "trade_api_unavailable", "The trade API refused this search.")
  end

  defp trade_failure(reason, ctx, body, url) do
    Logger.warning("pricing: trade price check failed: #{inspect(reason)}")

    trade_link(
      ctx,
      url || body,
      "trade_api_unavailable",
      "The trade API can't be reached right now."
    )
  end

  # The core or relaxed search after a strict one with < 2 results (PROTOCOL
  # `match` "floor"): low confidence, that search's count, the strict link.
  defp floor_result(check, strict, ctx) do
    if check.total == 0 or check.listings == [] do
      {:ok,
       result("no_matches", ctx.league, ctx.summary,
         source: "trade_api",
         trade_url: strict.trade_url,
         listing_count: strict.total
       )}
    else
      case trade_result(%{check | trade_url: strict.trade_url}, ctx, "floor") do
        {:ok, %{status: "priced"} = r} -> {:ok, %{r | confidence: "low"}}
        {:ok, %{status: "no_matches"} = r} -> {:ok, %{r | listing_count: strict.total}}
        other -> other
      end
    end
  end

  defp trade_result(check, ctx, match) do
    rows = ctx.rates.rates

    static =
      if Estimate.unknown_currencies(check.listings, rows) != [], do: static(ctx, :static)

    used = check.listings |> Estimate.converted(rows, static) |> Estimate.trim_outliers()
    values = Enum.map(used, &elem(&1, 0))
    priced? = Enum.any?(check.listings, &match?(%{price: %{}}, &1))

    cond do
      not priced? ->
        {:ok,
         result("no_matches", ctx.league, ctx.summary,
           source: "trade_api",
           trade_url: check.trade_url,
           listing_count: check.total
         )}

      # Listings exist, but none in a currency we can convert (QA m4).
      values == [] ->
        {:ok,
         result("trade_link", ctx.league, ctx.summary,
           trade_url: check.trade_url,
           reason: "trade_api_unavailable",
           message: "The listings are priced in currencies Quicksilver can't convert."
         )}

      true ->
        {low, median, high} = Estimate.spread(values)

        {:ok,
         result("priced", ctx.league, ctx.summary,
           source: "trade_api",
           price:
             prices(
               median,
               low,
               high,
               ctx.rates.divine_chaos,
               ctx.item,
               Estimate.display(used, median, ctx.rates.divine_chaos)
             ),
           confidence: Estimate.trade_confidence(length(values)),
           listing_count: check.total,
           fetched_at: Quicksilver.Time.iso8601_ms(check.fetched_at),
           stale: false,
           trade_url: check.trade_url,
           match: match
         )}
    end
  end

  # `target`: a search body (link to the unsent query) or a site URL already
  # known (a search that was made).
  defp trade_link(ctx, target, reason, message) do
    url =
      case target do
        "https://" <> _ = url -> url
        body -> call(ctx.src, :trade_url, [ctx.league, body])
      end

    {:ok,
     result("trade_link", ctx.league, ctx.summary,
       trade_url: url,
       reason: reason,
       message: message
     )}
  end

  # Static data is served from cache when present; with the kill switch off
  # nothing is sent (`{:error, :disabled}` if nothing is cached).
  defp static(ctx, kind) do
    case call(ctx.src, :trade_static, [kind]) do
      {:ok, groups} -> groups
      {:error, _} -> nil
    end
  end

  # --- Payload ---------------------------------------------------------------------------

  # `display` (PROTOCOL `price.display`): the one currency the client shows;
  # it applies to every value here, stack_total included. Per unit, so a
  # stack's display follows the unit price.
  defp prices(median, low, high, divine_chaos, item, display) do
    stack = item.stack_size

    %{
      display: display,
      median: Estimate.value(median, divine_chaos),
      low: low && Estimate.value(low, divine_chaos),
      high: high && Estimate.value(high, divine_chaos),
      stack_total:
        if(is_integer(stack) and stack > 1, do: Estimate.value(median * stack, divine_chaos))
    }
  end

  defp result(status, league, summary, fields) do
    Map.merge(
      %{
        status: status,
        league: league,
        item: summary,
        source: nil,
        price: nil,
        confidence: nil,
        listing_count: nil,
        fetched_at: nil,
        stale: nil,
        trade_url: nil,
        can_check_live: false,
        reason: nil,
        message: nil,
        # PROTOCOL `match` (2026-11-24): "close" / "floor" for trade API
        # prices, nil for everything else.
        match: nil,
        # PROTOCOL `strong_base` (2026-11-26): set by put_strong_base/3 for
        # results with an item; nil otherwise.
        strong_base: nil
      },
      Map.new(fields)
    )
  end

  defp call({module, arg}, fun, args), do: apply(module, fun, [arg | args])
end
