defmodule Quicksilver.Gateway.BuildTest do
  # PROTOCOL.md "Builds: Path of Building" over the WebSocket: build.list,
  # build.load from saved / code / link, error codes, bad_request, and one
  # load in flight per connection. Tree data and links come from
  # Quicksilver.Test.FakeBuildSource; builds live in the test's tmp dir.
  use ExUnit.Case, async: true
  @moduletag :tmp_dir
  @moduletag :capture_log

  import Quicksilver.GatewayCase

  alias Quicksilver.Builds.Code
  alias Quicksilver.Test.{BuildFixtures, FakeBuildSource, ScriptedSource, WSClient}

  defp start(ctx, source_arg) do
    n = System.unique_integer([:positive])
    pubsub = :"pubsub_#{n}"
    settings = :"settings_#{n}"
    health = :"health_#{n}"
    start_supervised!({Quicksilver.Integrations.PubSub, name: pubsub}, id: pubsub)
    start_supervised!({Quicksilver.Settings, name: settings, dir: ctx.tmp_dir}, id: settings)
    start_supervised!({Quicksilver.Health, name: health}, id: health)

    builds = Path.join(ctx.tmp_dir, "Builds")
    File.mkdir_p!(Path.join(builds, "LEAGUE"))
    File.write!(Path.join([builds, "LEAGUE", "synthetic.xml"]), BuildFixtures.xml())
    File.write!(Path.join(builds, "broken.xml"), "<PathOfBuilding><Build")

    gw =
      start_gateway!(
        health: health,
        settings: settings,
        data_source: {ScriptedSource, %{pubsub: pubsub}},
        build_source: {FakeBuildSource, Map.put(source_arg, :test, self())},
        builds_dir: builds
      )

    {client, _welcome, _health} = handshake!(gw.port, gw.token)
    %{client: client, builds: builds}
  end

  defp request(client, type, id, payload),
    do: :ok = WSClient.send_json(client, %{"type" => type, "id" => id, "payload" => payload})

  defp recv!(client, timeout \\ 3_000) do
    case recv_json!(client, timeout) do
      %{"type" => "health"} -> recv!(client, timeout)
      msg -> msg
    end
  end

  defp load(client, id, source, value),
    do: request(client, "build.load", id, %{"source" => source, "value" => value})

  defp assert_error(client, id, code) do
    assert %{"type" => "error", "id" => ^id, "payload" => %{"code" => ^code, "message" => m}} =
             recv!(client)

    assert is_binary(m) and m != ""
  end

  test "build.list", ctx do
    %{client: c, builds: builds} = start(ctx, %{})
    request(c, "build.list", "c-2", %{})

    assert %{"type" => "build.list.result", "id" => "c-2", "payload" => p} = recv!(c)
    assert p["folder"] == Quicksilver.Builds.Folder.display(builds)
    assert [%{"id" => _}, %{"id" => _}] = p["builds"]

    assert %{
             "name" => "synthetic",
             "folder" => "LEAGUE",
             "class" => "Witch",
             "ascendancy" => "Elementalist",
             "level" => 90,
             "modified" => modified
           } =
             Enum.find(p["builds"], &(&1["id"] == "LEAGUE/synthetic.xml"))

    assert modified =~ ~r/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/
  end

  test "build.load saved: the full payload", ctx do
    %{client: c} = start(ctx, %{tree: {:ok, BuildFixtures.tree()}})
    load(c, "c-3", "saved", "LEAGUE/synthetic.xml")

    assert %{"type" => "build.result", "id" => "c-3", "payload" => p} = recv!(c)

    assert %{
             "name" => "synthetic",
             "class" => "Witch",
             "ascendancy" => "Elementalist",
             "level" => 90,
             "tree_version" => "3_25",
             "tree_data" => "ok",
             "main_skill" => "Arc"
           } = p

    assert [%{"title" => "Levelling & early maps", "points" => 4}, %{"title" => "Tree 1"} = s2] =
             p["stages"]

    assert s2["added"] == %{"points" => 2, "keystones" => [], "notables" => ["Heart of Thunder"]}
    assert s2["ascendancy"] == ["Shaper of Flames"]

    assert [%{"title" => "Endgame", "items" => items}, %{"title" => "Item set 2"}] =
             p["item_sets"]

    assert %{
             "slot" => "Gloves",
             "name" => "Doom Grip",
             "base_type" => "Sorcerer Gloves",
             "rarity" => "rare",
             "item_level" => 84,
             "text" => "Item Class: Gloves\r\n" <> _
           } =
             Enum.find(items, &(&1["slot"] == "Gloves"))

    assert p["notes"] =~ "Fireball & Arc"
    # The export code is the file re-encoded: it decodes to the same XML.
    assert {:ok, xml} = Code.decode(p["export_code"])
    assert xml == BuildFixtures.xml()
  end

  test "build.load code: export_code is the input code; tree data missing", ctx do
    %{client: c} = start(ctx, %{tree: {:error, :offline}})
    code = Code.encode(BuildFixtures.xml())
    load(c, "c-4", "code", "\n  " <> code <> "  \n")

    assert %{"type" => "build.result", "id" => "c-4", "payload" => p} = recv!(c)
    assert p["export_code"] == code
    assert p["name"] == nil
    assert p["tree_data"] == "missing"
    assert Enum.all?(p["stages"], &(&1["keystones"] == [] and &1["notables"] == []))
  end

  test "build.load link: fetched through the source", ctx do
    code = Code.encode(BuildFixtures.xml())
    url = "https://pobb.in/AbC_12-x"

    %{client: c} =
      start(ctx, %{links: %{url => {:ok, code}, "https://pobb.in/gone" => {:error, :not_found}}})

    load(c, "c-5", "link", url)
    assert_receive {:fetch, ^url}

    assert %{"type" => "build.result", "id" => "c-5", "payload" => %{"export_code" => ^code}} =
             recv!(c)

    load(c, "c-6", "link", "https://example.com/x")
    assert_error(c, "c-6", "unsupported_link")

    load(c, "c-7", "link", "https://pobb.in/gone")
    assert_error(c, "c-7", "upstream_unavailable")
  end

  test "error codes for bad builds and hostile input", ctx do
    %{client: c} = start(ctx, %{})

    load(c, "e-1", "saved", "../secret.xml")
    assert_error(c, "e-1", "build_not_found")
    load(c, "e-2", "saved", "C:/Windows/win.ini")
    assert_error(c, "e-2", "build_not_found")
    load(c, "e-3", "saved", "nope.xml")
    assert_error(c, "e-3", "build_not_found")
    load(c, "e-4", "saved", "broken.xml")
    assert_error(c, "e-4", "bad_build")
    load(c, "e-5", "code", "%%% not base64 %%%")
    assert_error(c, "e-5", "bad_build")
    load(c, "e-6", "code", Base.url_encode64(:zlib.compress("<html><body/></html>")))
    assert_error(c, "e-6", "bad_build")

    bomb =
      ~s(<!DOCTYPE l [<!ENTITY a "aaaaaaaaaa"><!ENTITY b "&a;&a;&a;&a;&a;&a;">]><PathOfBuilding><Build/>&b;</PathOfBuilding>)

    load(c, "e-7", "code", Code.encode(bomb))
    assert_error(c, "e-7", "bad_build")

    zeros = :zlib.compress(:binary.copy(<<0>>, 20 * 1024 * 1024))
    load(c, "e-8", "code", Base.url_encode64(zeros))
    assert_error(c, "e-8", "bad_build")

    load(c, "e-9", "code", "")
    assert_error(c, "e-9", "bad_build")
  end

  test "bad_request for a bad payload", ctx do
    %{client: c} = start(ctx, %{})

    for {id, payload} <- [
          {"b-1", %{}},
          {"b-2", %{"source" => "saved"}},
          {"b-3", %{"source" => "file", "value" => "x"}},
          {"b-4", %{"source" => "code", "value" => 12}}
        ] do
      request(c, "build.load", id, payload)
      assert_error(c, id, "bad_request")
    end
  end

  test "a new load supersedes the one in flight", ctx do
    code = Code.encode(BuildFixtures.xml())
    slow = "https://pobb.in/slow"
    %{client: c} = start(ctx, %{delay_ms: 1_000, links: %{slow => {:ok, code}}})

    load(c, "s-1", "link", slow)
    assert_receive {:fetch, ^slow}
    load(c, "s-2", "saved", "LEAGUE/synthetic.xml")

    assert %{"type" => "build.result", "id" => "s-2"} = recv!(c)
    # s-1 was cancelled: nothing more arrives for it.
    refute_frame_except_health(c, 1_300)
  end

  defp refute_frame_except_health(client, ms) do
    receive do
      {:ws, ^client, {:text, text}} ->
        case Jason.decode!(text) do
          %{"type" => "health"} -> refute_frame_except_health(client, ms)
          other -> flunk("unexpected frame #{inspect(other)}")
        end
    after
      ms -> :ok
    end
  end
end
