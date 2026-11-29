defmodule Quicksilver.Gateway.PriceHammerTest do
  # TEST_PLAN TP-API-017 (QA Q2): the PC-6 hammer on the backend. Ten rare
  # checks in quick succession, each new one cancelling the previous (as the
  # client does on every hotkey press), through the real trade client and
  # limiter after the search policy has been learned from the headers.
  # Expected: no tier of the learned policy is ever exceeded (NFR-API-1), at
  # most one check waits in the queue at any time, the last check gets its
  # price.result, and every cancelled check gets exactly one of: nothing more
  # (cancelled: true) or its result (cancelled: false).
  use ExUnit.Case, async: true
  @moduletag :tmp_dir
  @moduletag :capture_log

  import Quicksilver.GatewayCase
  import Quicksilver.IntegrationsCase

  alias Quicksilver.Integrations.{FixtureHTTP, Leagues, PoeNinja, Trade, Urls}
  alias Quicksilver.Test.{PricingStack, StackSource, WSClient}

  defmodule TimedHTTP do
    @moduledoc false
    # Wraps the fixture adapter and records when each request was sent.
    @behaviour Quicksilver.Integrations.HTTP

    @impl true
    def request(method, url, headers, body, opts) do
      Agent.update(opts[:log], &[{method, url, System.monotonic_time(:millisecond)} | &1])
      {mod, inner} = opts[:inner]
      mod.request(method, url, headers, body, inner)
    end
  end

  @samples Path.expand("../../../../shared/samples", __DIR__)
  # Example tier, learned from the first response (never hardcoded in the client).
  @max_hits 2
  @period_ms 3_000

  defp belt(life),
    do:
      @samples
      |> Path.join("rare_belt.txt")
      |> File.read!()
      |> String.replace("+136(130-144) to maximum Life", "+#{life}(130-144) to maximum Life")

  defp request(client, type, id, payload),
    do: :ok = WSClient.send_json(client, %{"type" => type, "id" => id, "payload" => payload})

  # Frames (not health) until `done?` holds for the collected list.
  defp collect(client, done?, acc \\ [], deadline \\ nil) do
    deadline = deadline || System.monotonic_time(:millisecond) + 15_000

    if done?.(acc) do
      acc
    else
      left = max(deadline - System.monotonic_time(:millisecond), 0)

      receive do
        {:ws, ^client, {:text, text}} ->
          case Jason.decode!(text) do
            %{"type" => "health"} -> collect(client, done?, acc, deadline)
            msg -> collect(client, done?, acc ++ [msg], deadline)
          end
      after
        left -> flunk("timed out; got #{inspect(Enum.map(acc, &{&1["type"], &1["id"]}))}")
      end
    end
  end

  defp final?(msgs, id),
    do: Enum.any?(msgs, &(&1["id"] == id and &1["type"] in ["price.result", "error"]))

  @tag timeout: 60_000
  test "TP-API-017: 10 checks with cancels: no tier exceeded, only the latest check queued",
       ctx do
    {_, _, search} = FixtureHTTP.load("trade_search_covens")
    ids = Enum.take(search["result"], 10)
    tight = [{"x-rate-limit-ip", "#{@max_hits}:3:60"}, {"x-rate-limit-ip-state", "1:3:0"}]

    routes = %{
      Urls.trade_leagues() => {:fixture, "trade_leagues"},
      Urls.poe_ninja_index_state() => {:fixture, "ninja_index_state"},
      Urls.poe_ninja_exchange_overview("Covens", "Currency") =>
        {:fixture, "ninja_exchange_currency_covens"},
      Urls.trade_search("Covens") => {:fixture, "trade_search_covens", headers: tight},
      Urls.trade_fetch(ids, search["id"]) => {:fixture, "trade_fetch_covens"},
      Urls.trade_data(:stats) => {:fixture, "trade_data_stats"}
    }

    b = start_base(routes, ctx.tmp_dir, margin_ms: 0)
    start_leagues(b)
    {:ok, _} = Leagues.list(b.leagues)
    start_ninja(b, auto_refresh: true, types: [{:exchange, "Currency"}])
    {:ok, _} = PoeNinja.rates(b.ninja)

    {:ok, log} = Agent.start_link(fn -> [] end)
    timed = {TimedHTTP, inner: b.adapter, log: log}
    start_trade(b, http: [adapter: timed, limiter: b.limiter])

    gw =
      start_gateway!(
        health: b.health,
        settings: b.settings,
        data_source: {StackSource, b},
        pricing_source: {PricingStack, b}
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)

    # c-0 teaches the limiter the search policy.
    request(client, "price.request", "c-0", %{"text" => belt(130)})
    collect(client, &final?(&1, "c-0"))

    # The hammer: each press cancels the previous check, then starts a new one.
    # (Distinct items, so no search is served from the 5-minute cache.)
    max_queued =
      Enum.reduce(1..10, 0, fn i, max_queued ->
        if i > 1, do: request(client, "price.cancel", "x-#{i}", %{"request_id" => "c-#{i - 1}"})
        request(client, "price.request", "c-#{i}", %{"text" => belt(130 + i)})
        Process.sleep(60)
        max(max_queued, Trade.status(b.trade).search.queued)
      end)

    # The queue was used, and never held more than the latest check.
    assert max_queued == 1

    msgs = collect(client, &final?(&1, "c-10"))
    # Answers for cancels sent last may still be on their way.
    msgs =
      collect(
        client,
        fn acc ->
          Enum.count(acc, &(&1["type"] == "price.cancelled")) == 9 and
            Enum.all?(acc, fn
              %{
                "type" => "price.cancelled",
                "payload" => %{"cancelled" => false, "request_id" => id}
              } ->
                final?(acc, id)

              _ ->
                true
            end)
        end,
        msgs
      )

    # Every cancelled check: either nothing more (true) or its final reply (false).
    for %{"type" => "price.cancelled", "payload" => %{"request_id" => id, "cancelled" => c}} <-
          msgs do
      finals = Enum.count(msgs, &(&1["id"] == id and &1["type"] in ["price.result", "error"]))
      assert finals == if(c, do: 0, else: 1), "#{id}: cancelled=#{c}, finals=#{finals}"
    end

    assert %{"payload" => %{"status" => "priced"}} =
             Enum.find(msgs, &(&1["id"] == "c-10" and &1["type"] == "price.result"))

    # No tier exceeded: in any period window at most @max_hits searches.
    times =
      for {"POST", url, t} <- Enum.reverse(Agent.get(log, & &1)),
          url == Urls.trade_search("Covens"),
          do: t

    assert length(times) >= 2

    for {t, i} <- Enum.with_index(times) do
      in_window = Enum.count(Enum.drop(times, i), &(&1 - t < @period_ms))
      assert in_window <= @max_hits, "#{in_window} searches within #{@period_ms} ms"
    end

    # Fewer searches than checks: the cancels kept queued checks from sending.
    assert length(times) < 11
  end
end
