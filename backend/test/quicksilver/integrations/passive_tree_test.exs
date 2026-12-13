defmodule Quicksilver.Integrations.PassiveTreeTest do
  # PROTOCOL "Builds: Path of Building" (tree_data); DATA_SOURCES.md "GGG
  # skilltree-export". Recorded fixture only (trimmed to 10 real nodes); the
  # disk cache lives in a per-test temp dir.
  use Quicksilver.IntegrationsCase, async: true
  @moduletag :capture_log
  @moduletag :tmp_dir

  alias Quicksilver.Integrations.{HTTP, PassiveTree}

  @fixture "skilltree_export"
  @tls_alert {:error, {:transport, {:tls_alert, {:unsupported_certificate, ~c"alert"}}}}

  defp start_tree(ctx, routes, opts \\ []) do
    b = start_base(routes, ctx.tmp_dir)
    name = :"tree_#{System.unique_integer([:positive])}"
    dir = Path.join(ctx.tmp_dir, "tree")

    start_supervised!(
      {PassiveTree,
       Keyword.merge([name: name, dir: dir, http: b.http, task_sup: b.task_sup], opts)},
      id: name
    )

    Map.merge(b, %{tree: name, dir: dir})
  end

  defp fixture_body do
    {_, _, body} = FixtureHTTP.load(@fixture)
    body
  end

  defp write_disk(dir, body) do
    File.mkdir_p!(dir)
    path = Path.join(dir, "data.json")
    File.write!(path, Jason.encode!(body))
    path
  end

  test "parse/1 classifies every node kind from the recorded export" do
    assert {:ok, nodes} = PassiveTree.parse(fixture_body())
    assert map_size(nodes) == 9
    refute Enum.any?(Map.keys(nodes), &(not is_integer(&1)))

    assert nodes[58556] == %{name: "Divine Shield", kind: :keystone, ascendancy: nil}

    assert nodes[28609] == %{
             name: "Conjoined Spire",
             kind: :ascendancy_notable,
             ascendancy: "Abyssal"
           }

    assert nodes[35214].kind == :ascendancy_start
    assert nodes[61525] == %{name: "TEMPLAR", kind: :class_start, ascendancy: nil}
    assert nodes[44298].kind == :mastery
    assert nodes[36931].kind == :normal
    assert nodes[52349] == %{name: "The King's Contempt", kind: :normal, ascendancy: "Aul"}
    assert nodes[30872].kind == :notable
    assert nodes[7092].kind == :normal
  end

  test "parse/1 rejects other shapes" do
    assert PassiveTree.parse(%{"nodes" => %{}}) == {:error, :bad_response}
    assert PassiveTree.parse([1, 2]) == {:error, :bad_response}

    assert PassiveTree.parse(%{"nodes" => %{"x" => %{"name" => "No id"}}}) ==
             {:error, :bad_response}
  end

  test "cold start downloads once, saves the file, then serves from memory", ctx do
    b = start_tree(ctx, %{Urls.skilltree_export() => {:fixture, @fixture}})

    assert {:ok, nodes} = PassiveTree.nodes(b.tree)
    assert nodes[58556].name == "Divine Shield"
    assert {:ok, ^nodes} = PassiveTree.nodes(b.tree)
    assert requested_urls(b) == [Urls.skilltree_export()]

    [{"GET", _, headers}] = FixtureHTTP.requests(b.adapter)
    assert {"user-agent", HTTP.user_agent()} in headers

    saved = b.dir |> Path.join("data.json") |> File.read!() |> Jason.decode!()
    assert saved["nodes"]["58556"]["name"] == "Divine Shield"
    assert File.ls!(b.dir) == ["data.json"]
  end

  test "concurrent callers share one download", ctx do
    b = start_tree(ctx, %{Urls.skilltree_export() => {:gate, self(), {:fixture, @fixture}}})

    tasks = for _ <- 1..5, do: Task.async(fn -> PassiveTree.nodes(b.tree) end)
    assert_receive {:fixture_gate, pid, _url}, 2_000
    # Let all five calls reach the server before the answer.
    Process.sleep(50)
    send(pid, :open)

    results = Task.await_many(tasks)
    assert Enum.all?(results, &match?({:ok, %{58556 => _}}, &1))
    assert length(requested_urls(b)) == 1
  end

  test "a TLS refusal on raw.githubusercontent.com falls back to api.github.com", ctx do
    b =
      start_tree(ctx, %{
        Urls.skilltree_export() => @tls_alert,
        Urls.skilltree_export_mirror() => {:fixture, @fixture}
      })

    assert {:ok, %{58556 => _}} = PassiveTree.nodes(b.tree)
    assert requested_urls(b) == [Urls.skilltree_export(), Urls.skilltree_export_mirror()]

    [_, {"GET", _, headers}] = FixtureHTTP.requests(b.adapter)
    assert {"accept", "application/vnd.github.raw+json"} in headers
  end

  test "a fresh disk copy is used without any request", ctx do
    b = start_tree(ctx, %{})
    write_disk(b.dir, fixture_body())

    assert {:ok, %{58556 => %{kind: :keystone}}} = PassiveTree.nodes(b.tree)
    Process.sleep(50)
    assert requested_urls(b) == []
  end

  test "a stale disk copy is served at once; a failed refresh keeps it", ctx do
    # The clock says it is 8 days after the file was written.
    later = System.os_time(:second) + 8 * 86_400

    b =
      start_tree(ctx, %{Urls.skilltree_export() => {:error, :econnrefused}}, now: fn -> later end)

    path = write_disk(b.dir, fixture_body())
    before = File.read!(path)

    assert {:ok, %{58556 => _}} = PassiveTree.nodes(b.tree)
    eventually(fn -> requested_urls(b) == [Urls.skilltree_export()] end)
    # Refresh failed: the copy is still served, and no retry within retry_s.
    Process.sleep(50)
    assert {:ok, %{58556 => _}} = PassiveTree.nodes(b.tree)
    assert length(requested_urls(b)) == 1
    assert File.read!(path) == before
  end

  test "a stale disk copy is replaced by a successful refresh", ctx do
    later = System.os_time(:second) + 8 * 86_400
    body = update_in(fixture_body(), ["nodes", "58556", "name"], fn _ -> "Renamed" end)

    b =
      start_tree(ctx, %{Urls.skilltree_export() => {:fixture, @fixture, body: body}},
        now: fn -> later end
      )

    write_disk(b.dir, fixture_body())
    assert {:ok, %{58556 => %{name: "Divine Shield"}}} = PassiveTree.nodes(b.tree)

    eventually(fn ->
      match?({:ok, %{58556 => %{name: "Renamed"}}}, PassiveTree.nodes(b.tree))
    end)

    saved = b.dir |> Path.join("data.json") |> File.read!() |> Jason.decode!()
    assert saved["nodes"]["58556"]["name"] == "Renamed"
  end

  test "offline with nothing cached: :offline, and no retry storm", ctx do
    b = start_tree(ctx, %{}, http: [adapter: HTTP.Disabled])
    _ = b

    assert PassiveTree.nodes(b.tree) == {:error, :offline}
    assert PassiveTree.nodes(b.tree) == {:error, :offline}
    refute File.exists?(Path.join(b.dir, "data.json"))
  end

  test "network failure: :unavailable, retried only after retry_s", ctx do
    b = start_tree(ctx, %{Urls.skilltree_export() => {:error, :econnrefused}})

    assert PassiveTree.nodes(b.tree) == {:error, :unavailable}
    assert PassiveTree.nodes(b.tree) == {:error, :unavailable}
    assert length(requested_urls(b)) == 1
  end

  test "retries after retry_s has passed", ctx do
    b =
      start_tree(
        ctx,
        %{Urls.skilltree_export() => [{:error, :econnrefused}, {:fixture, @fixture}]},
        retry_s: 0
      )

    assert PassiveTree.nodes(b.tree) == {:error, :unavailable}
    assert {:ok, %{58556 => _}} = PassiveTree.nodes(b.tree)
  end

  test "a response that isn't the export is :bad_response and isn't saved", ctx do
    b =
      start_tree(ctx, %{
        Urls.skilltree_export() => %HTTP.Response{status: 200, headers: [], body: "<html>"}
      })

    assert PassiveTree.nodes(b.tree) == {:error, :bad_response}
    refute File.exists?(Path.join(b.dir, "data.json"))
  end

  test "an unreadable disk copy is replaced by a download", ctx do
    b = start_tree(ctx, %{Urls.skilltree_export() => {:fixture, @fixture}})
    File.mkdir_p!(b.dir)
    File.write!(Path.join(b.dir, "data.json"), "{not json")

    assert {:ok, %{58556 => _}} = PassiveTree.nodes(b.tree)
    assert requested_urls(b) == [Urls.skilltree_export()]
  end

  test "a caller waits at most its timeout", ctx do
    b = start_tree(ctx, %{Urls.skilltree_export() => {:gate, self(), {:fixture, @fixture}}})

    assert PassiveTree.nodes(b.tree, 100) == {:error, :timeout}
    assert_receive {:fixture_gate, pid, _}, 1_000
    send(pid, :open)
    assert {:ok, _} = PassiveTree.nodes(b.tree)
  end
end
