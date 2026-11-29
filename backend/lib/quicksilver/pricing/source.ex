defmodule Quicksilver.Pricing.Source do
  @moduledoc """
  The data-source calls `Quicksilver.Pricing` makes: `{module, arg}`, every
  callback gets `arg` first. Return values are exactly those of
  `Quicksilver.Integrations`, which production uses
  (`Quicksilver.Pricing.Source.Integrations`). Tests plug in an isolated
  integrations stack, so pricing never touches the app's processes or the
  network in tests.

  Everything here may block (queues, cold caches), so pricing runs in a task.
  """

  @type arg :: term()

  @callback current_league(arg()) :: String.t() | nil
  @callback rates(arg(), keyword()) :: {:ok, map()} | {:error, atom()}
  @callback item_prices(arg(), String.t(), keyword()) :: {:ok, map()} | {:error, atom()}
  @callback trade_enabled?(arg()) :: boolean()
  @callback trade_price_check(arg(), String.t(), map(), keyword()) ::
              {:ok, map()} | {:error, term()}
  @callback trade_static(arg(), :stats | :items | :static) :: {:ok, [map()]} | {:error, atom()}
  @callback trade_url(arg(), String.t(), String.t() | map() | nil) :: String.t()
  @callback cancel_trade(arg(), term()) :: boolean()
end

defmodule Quicksilver.Pricing.Source.Integrations do
  @moduledoc "Production `Quicksilver.Pricing.Source`: the app's `Quicksilver.Integrations`."

  @behaviour Quicksilver.Pricing.Source

  alias Quicksilver.Integrations

  @impl true
  def current_league(_), do: Integrations.current_league()

  @impl true
  def rates(_, opts), do: Integrations.rates(opts)

  @impl true
  def item_prices(_, type, opts), do: Integrations.item_prices(type, opts)

  @impl true
  def trade_enabled?(_), do: Integrations.trade_enabled?()

  @impl true
  def trade_price_check(_, league, query, opts),
    do: Integrations.trade_price_check(league, query, opts)

  @impl true
  def trade_static(_, kind), do: Integrations.trade_static(kind)

  @impl true
  def trade_url(_, league, search), do: Integrations.trade_url(league, search)

  @impl true
  def cancel_trade(_, ref), do: Integrations.cancel_trade(ref)
end
