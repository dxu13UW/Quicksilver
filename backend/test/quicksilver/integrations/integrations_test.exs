defmodule Quicksilver.IntegrationsTest do
  # NFR-MNT-1 (the app's integrations never reach the network in tests),
  # NFR-API-2 (single client path), DASH-1/DASH-2 (API the Dashboard routes use).
  # The application's own integrations subtree in the test env: up, offline,
  # idle, and its public API usable by the gateway (Phase C).
  # Uses the application's named processes, so not async.
  use ExUnit.Case, async: false

  alias Quicksilver.Integrations

  test "the subtree runs under the application, in order, and never fetches in tests" do
    ids =
      Integrations.Supervisor
      |> Supervisor.which_children()
      |> Enum.map(&elem(&1, 0))
      |> Enum.reverse()

    assert ids == [
             Integrations.PubSub,
             Integrations.TaskSupervisor,
             Integrations.RateLimiter,
             Integrations.Leagues,
             Integrations.PoeNinja,
             Integrations.Trade,
             Integrations.Icons,
             Integrations.PassiveTree,
             Integrations.BuildLinks,
             Integrations.Updates
           ]

    refute Integrations.Config.get(:auto_refresh)
    assert Integrations.Config.http_adapter() == Integrations.HTTP.Disabled

    # The icon cache in tests is under the temp dir, never the user's real one.
    dir = Path.expand(Integrations.Config.icons_dir())
    assert String.starts_with?(dir, Path.expand(System.tmp_dir!()))
    refute dir == Path.expand(Path.join(:filename.basedir(:user_data, "Quicksilver"), "icons"))
    assert Integrations.icons() == []

    # Build page sources: offline in tests, tree cache under the temp dir.
    tree_dir = Path.expand(Integrations.Config.tree_dir())
    assert String.starts_with?(tree_dir, Path.expand(System.tmp_dir!()))
    assert Integrations.tree_nodes() == {:error, :offline}
    assert Integrations.fetch_build_code("https://pobb.in/abc") == {:error, :offline}
    assert Integrations.fetch_build_code("https://example.com/abc") == {:error, :unsupported_link}

    # Update checker: idle until the client's first update.check, downloads
    # under the temp dir.
    assert %{state: "disabled", checked_at: nil} = Integrations.Updates.status()
    updates_dir = Path.expand(Integrations.Config.updates_dir())
    assert String.starts_with?(updates_dir, Path.expand(System.tmp_dir!()))
  end

  test "subscribe is idempotent and messages arrive once" do
    :ok = Integrations.subscribe(:league)
    :ok = Integrations.subscribe(:league)
    Integrations.PubSub.broadcast(Integrations.PubSub, :league, :league_changed, "X")
    assert_receive {Integrations, :league_changed, "X"}
    refute_receive {Integrations, :league_changed, "X"}, 50

    :ok = Integrations.unsubscribe(:league)
    Integrations.PubSub.broadcast(Integrations.PubSub, :league, :league_changed, "Y")
    refute_receive {Integrations, :league_changed, "Y"}, 50
  end

  test "item_prices for an untracked type" do
    assert {:error, :not_tracked} = Integrations.item_prices("NotAType")
  end

  # PC-3: every ADR-004 poe.ninja kind has a tracked type; BaseType on demand.
  test "poe_ninja_types lists the tracked types, Currency first" do
    types = Integrations.poe_ninja_types()
    assert hd(types) == %{kind: :exchange, type: "Currency", refresh: :eager}
    by_type = Map.new(types, &{&1.type, &1})

    for t <- ~w(Fragment DivinationCard Essence Fossil Oil),
        do: assert(%{kind: :exchange, refresh: :eager} = by_type[t])

    for t <- ~w(UniqueWeapon UniqueArmour UniqueAccessory UniqueFlask UniqueJewel UniqueMap
                SkillGem Map ClusterJewel),
        do: assert(%{kind: :stash, refresh: :eager} = by_type[t])

    assert %{kind: :stash, refresh: :on_demand} = by_type["BaseType"]
    # Scarabs were removed in 3.30: never requested.
    refute Map.has_key?(by_type, "Scarab")
  end

  # PLAN I3, NFR-API-4: the trade client is part of the subtree and makes no
  # request on its own.
  test "the trade client makes no request on its own; static data isn't fetched at boot" do
    assert :sys.get_state(Integrations.Trade).static == %{}
    assert %{search: %{queued: 0}, fetch: %{queued: 0}} = Integrations.trade_status()
    refute Integrations.cancel_trade(:nothing)
  end
end
