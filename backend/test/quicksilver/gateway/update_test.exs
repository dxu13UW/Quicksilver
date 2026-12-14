defmodule Quicksilver.Gateway.UpdateTest do
  # PROTOCOL.md "Updates" over the WebSocket: update.check validation, the
  # update.status reply, pushes on status broadcasts (only after
  # update.check), and the exact payload shape. The updater is StubUpdates
  # below on a private PubSub, so the app's updater and the network are never used.
  use ExUnit.Case, async: true
  @moduletag :tmp_dir
  @moduletag :capture_log

  import Quicksilver.GatewayCase

  alias Quicksilver.Gateway.Handlers.Update
  alias Quicksilver.Integrations.PubSub
  alias Quicksilver.Test.{ScriptedSource, WSClient}

  defmodule StubUpdates do
    @moduledoc false
    # `arg`: %{pubsub, agent, test}. The agent holds the status map; check/2
    # reports to the test and can be scripted with :check (fun of enabled).
    @behaviour Quicksilver.Gateway.UpdateSource

    @impl true
    def check(arg, enabled) do
      send(arg.test, {:checked, enabled})
      if fun = arg[:check], do: fun.(enabled)
      :ok
    end

    @impl true
    def status(arg), do: Agent.get(arg.agent, & &1)

    @impl true
    def subscribe(arg), do: PubSub.subscribe(arg.pubsub, :updates)
  end

  @up_to_date %{
    state: :up_to_date,
    current: "0.5.0",
    latest: nil,
    release_url: nil,
    notes: nil,
    installer_path: nil,
    sha256: nil,
    download_error: nil,
    checked_at: ~U[2026-12-13 21:00:00.123456Z]
  }

  @ready %{
    state: :ready,
    current: "0.5.0",
    latest: "0.5.1",
    release_url: "https://github.com/dxu13UW/Quicksilver/releases/tag/v0.5.1",
    notes: "Fixes.",
    installer_path: "C:\\Users\\x\\updates\\Quicksilver-Setup-0.5.1.exe",
    sha256: String.duplicate("ab", 32),
    download_error: nil,
    checked_at: ~U[2026-12-13 21:05:00Z]
  }

  defp start(ctx, extra \\ %{}) do
    n = System.unique_integer([:positive])
    pubsub = :"pubsub_#{n}"
    settings = :"settings_#{n}"
    health = :"health_#{n}"
    start_supervised!({PubSub, name: pubsub}, id: pubsub)
    start_supervised!({Quicksilver.Settings, name: settings, dir: ctx.tmp_dir}, id: settings)
    start_supervised!({Quicksilver.Health, name: health}, id: health)
    agent = start_supervised!({Agent, fn -> @up_to_date end}, id: :"agent_#{n}")

    arg = Map.merge(%{pubsub: pubsub, agent: agent, test: self()}, extra)

    gw =
      start_gateway!(
        health: health,
        settings: settings,
        data_source: {ScriptedSource, %{pubsub: pubsub}},
        update_source: {StubUpdates, arg}
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)
    %{client: client, pubsub: pubsub, agent: agent}
  end

  defp request(client, id, payload),
    do:
      :ok =
        WSClient.send_json(client, %{"type" => "update.check", "id" => id, "payload" => payload})

  defp recv!(client, timeout \\ 2_000) do
    case recv_json!(client, timeout) do
      %{"type" => "health"} -> recv!(client, timeout)
      msg -> msg
    end
  end

  defp refute_non_health(client, ms \\ 150) do
    receive do
      {:ws, ^client, {:text, text}} ->
        case Jason.decode!(text) do
          %{"type" => "health"} -> refute_non_health(client, ms)
          msg -> flunk("unexpected message #{inspect(msg)}")
        end
    after
      ms -> :ok
    end
  end

  defp broadcast(pubsub, status), do: PubSub.broadcast(pubsub, :updates, :update_status, status)

  test "update.check replies update.status with the exact PROTOCOL payload", ctx do
    %{client: c} = start(ctx)
    request(c, "c-2", %{"enabled" => true})
    assert_receive {:checked, true}

    msg = recv!(c)
    assert %{"type" => "update.status", "id" => "c-2", "payload" => p} = assert_envelope(msg)

    assert p == %{
             "state" => "up_to_date",
             "current" => "0.5.0",
             "latest" => nil,
             "release_url" => nil,
             "notes" => nil,
             "installer_path" => nil,
             "sha256" => nil,
             "download_error" => nil,
             "checked_at" => "2026-12-13T21:00:00Z"
           }
  end

  test "enabled: false is passed through", ctx do
    %{client: c, agent: agent} = start(ctx)
    Agent.update(agent, fn _ -> %{state: :disabled, current: "0.5.0"} end)
    request(c, "c-2", %{"enabled" => false})
    assert_receive {:checked, false}

    assert %{"id" => "c-2", "payload" => %{"state" => "disabled", "checked_at" => nil} = p} =
             recv!(c)

    assert map_size(p) == 9
  end

  for {name, payload} <- [
        {"missing enabled", %{}},
        {"string enabled", %{"enabled" => "true"}},
        {"null enabled", %{"enabled" => nil}},
        {"number enabled", %{"enabled" => 1}}
      ] do
    test "bad_request: #{name}", ctx do
      %{client: c} = start(ctx)
      request(c, "c-3", unquote(Macro.escape(payload)))

      assert %{"type" => "error", "id" => "c-3", "payload" => %{"code" => "bad_request"}} =
               recv!(c)

      refute_received {:checked, _}
    end
  end

  test "a bad update.check doesn't subscribe", ctx do
    %{client: c, pubsub: pubsub} = start(ctx)
    request(c, "c-3", %{})
    assert %{"type" => "error"} = recv!(c)
    broadcast(pubsub, @ready)
    refute_non_health(c)
  end

  test "no push before update.check", ctx do
    %{client: c, pubsub: pubsub} = start(ctx)
    broadcast(pubsub, @ready)
    refute_non_health(c)
  end

  test "status broadcasts after update.check are pushed with id null", ctx do
    %{client: c, pubsub: pubsub} = start(ctx)
    request(c, "c-2", %{"enabled" => true})
    assert %{"id" => "c-2"} = recv!(c)

    broadcast(pubsub, %{@up_to_date | state: :checking, checked_at: nil})

    assert %{"type" => "update.status", "id" => nil, "payload" => %{"state" => "checking"}} =
             recv!(c)

    broadcast(pubsub, @ready)
    assert %{"type" => "update.status", "id" => nil, "payload" => p} = recv!(c)

    assert p == %{
             "state" => "ready",
             "current" => "0.5.0",
             "latest" => "0.5.1",
             "release_url" => "https://github.com/dxu13UW/Quicksilver/releases/tag/v0.5.1",
             "notes" => "Fixes.",
             "installer_path" => "C:\\Users\\x\\updates\\Quicksilver-Setup-0.5.1.exe",
             "sha256" => String.duplicate("ab", 32),
             "download_error" => nil,
             "checked_at" => "2026-12-13T21:05:00Z"
           }

    # A second update.check doesn't double the pushes.
    request(c, "c-4", %{"enabled" => true})
    assert %{"id" => "c-4"} = recv!(c)
    broadcast(pubsub, %{@ready | state: :failed, download_error: :offline})

    assert %{"id" => nil, "payload" => %{"state" => "failed", "download_error" => "offline"}} =
             recv!(c)

    refute_non_health(c)
  end

  test "a broadcast during update.check comes after the reply; a duplicate of it is dropped",
       ctx do
    test = self()

    check = fn _enabled ->
      send(test, {:blocked, self()})

      receive do
        :go -> :ok
      end
    end

    %{client: c, pubsub: pubsub, agent: agent} = start(ctx, %{check: check})

    # Newer than the reply: pushed after it.
    request(c, "c-2", %{"enabled" => true})
    assert_receive {:blocked, task}
    broadcast(pubsub, @ready)
    refute_non_health(c)
    send(task, :go)
    assert %{"id" => "c-2", "payload" => %{"state" => "up_to_date"}} = recv!(c)
    assert %{"id" => nil, "payload" => %{"state" => "ready"}} = recv!(c)

    # Same as the reply: only the reply.
    request(c, "c-5", %{"enabled" => true})
    assert_receive {:blocked, task}
    Agent.update(agent, fn _ -> @ready end)
    broadcast(pubsub, @ready)
    send(task, :go)
    assert %{"id" => "c-5", "payload" => %{"state" => "ready"}} = recv!(c)
    refute_non_health(c)
  end

  test "a crashing updater is internal; the connection keeps working", ctx do
    %{client: c, pubsub: pubsub} = start(ctx, %{check: fn _ -> exit(:noproc) end})
    request(c, "c-2", %{"enabled" => true})
    assert %{"type" => "error", "id" => "c-2", "payload" => %{"code" => "internal"}} = recv!(c)

    # Subscribed anyway: later changes still arrive.
    broadcast(pubsub, @ready)
    assert %{"id" => nil, "payload" => %{"state" => "ready"}} = recv!(c)
  end

  describe "payload/1" do
    test "string keys, extra keys dropped, missing keys null" do
      p = Update.payload(%{"state" => "available", "latest" => "0.5.1", "secret" => 1})
      assert map_size(p) == 9
      assert p.state == "available" and p.latest == "0.5.1"
      assert p.download_error == nil and p.installer_path == nil
      refute Map.has_key?(p, :secret)
    end

    test "string checked_at passes through" do
      assert Update.payload(%{checked_at: "2026-12-13T21:00:00Z"}).checked_at ==
               "2026-12-13T21:00:00Z"
    end
  end
end
