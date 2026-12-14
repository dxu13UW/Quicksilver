defmodule Quicksilver.Integrations.UpdatesTest do
  use Quicksilver.IntegrationsCase, async: true

  alias Quicksilver.Integrations.{HTTP, Icons, PubSub, Updates}
  alias Quicksilver.Integrations.HTTP.Curl

  @moduletag :tmp_dir
  @moduletag :capture_log

  # Recorded 2026-12-13 (github_release_latest.json): v0.4.0, asset ids below.
  @installer_id 873_905_940
  @sha_id 873_905_939
  @asset_host "https://release-assets.githubusercontent.com"
  @installer_bytes :binary.copy("MZ fake installer ", 1000)
  @current "0.4.1"

  defp sha(bin), do: :crypto.hash(:sha256, bin) |> Base.encode16(case: :lower)
  defp sha_line(bin), do: sha(bin) <> "  Quicksilver-Setup.exe\r\n"

  defp latest(fun), do: {:fixture, "github_release_latest", body: fun}
  defp tag(t), do: latest(&Map.put(&1, "tag_name", t))

  defp redirect(to), do: %HTTP.Response{status: 302, headers: [{"location", to}], body: ""}
  defp ok(body), do: %HTTP.Response{status: 200, headers: [], body: body}

  defp routes(latest_spec, opts \\ []) do
    sha_body = Keyword.get(opts, :sha_body, sha_line(@installer_bytes))
    installer = Keyword.get(opts, :installer, ok(@installer_bytes))

    %{
      Urls.quicksilver_latest_release() => latest_spec,
      Urls.quicksilver_release_asset(@sha_id) => redirect(@asset_host <> "/sha?sig=1"),
      (@asset_host <> "/sha?sig=1") => ok(sha_body),
      Urls.quicksilver_release_asset(@installer_id) => redirect(@asset_host <> "/exe?sig=2"),
      (@asset_host <> "/exe?sig=2") => installer
    }
  end

  defp start(routes, dir, opts \\ []) do
    base = start_base(routes, dir)
    PubSub.subscribe(base.pubsub, :updates)
    updates_dir = Path.join(dir, "updates")

    server =
      start_supervised!(
        {Updates,
         Keyword.merge(
           [
             name: :"updates_#{System.unique_integer([:positive])}",
             pubsub: base.pubsub,
             task_sup: base.task_sup,
             http: base.http,
             dir: updates_dir,
             current_version: @current
           ],
           opts
         )}
      )

    {base, server, updates_dir}
  end

  defp await(state) do
    assert_receive {Quicksilver.Integrations, :update_status, %{state: ^state} = s}, 2_000
    s
  end

  defp installer_path(dir, v), do: Path.join(dir, "Quicksilver-Setup-#{v}.exe")

  test "a newer release is announced, downloaded through the redirect, verified and ready",
       %{tmp_dir: tmp} do
    {base, server, dir} = start(routes(tag("v0.5.0")), tmp)

    assert %{state: "checking", current: @current} = Updates.check(server, true)
    assert %{state: "checking"} = await("checking")

    available = await("available")
    assert available.latest == "0.5.0"
    assert available.release_url == "https://github.com/dxu13UW/Quicksilver/releases/tag/v0.4.0"
    assert is_binary(available.notes) and String.length(available.notes) <= 4000
    assert available.installer_path == nil and available.download_error == nil

    ready = await("ready")
    path = installer_path(dir, "0.5.0")
    assert ready.installer_path == Icons.native_path(path)
    assert ready.sha256 == sha(@installer_bytes)
    assert ready.download_error == nil
    assert {:ok, _, _} = DateTime.from_iso8601(ready.checked_at)

    assert Map.keys(ready) |> Enum.sort() ==
             ~w(checked_at current download_error installer_path latest notes release_url sha256 state)a

    assert File.read!(path) == @installer_bytes
    refute File.exists?(path <> ".part")
    assert Updates.status(server) == ready

    reqs = FixtureHTTP.requests(base.adapter)

    assert Enum.map(reqs, &elem(&1, 1)) == [
             Urls.quicksilver_latest_release(),
             Urls.quicksilver_release_asset(@sha_id),
             @asset_host <> "/sha?sig=1",
             Urls.quicksilver_release_asset(@installer_id),
             @asset_host <> "/exe?sig=2"
           ]

    for {_m, _url, headers} <- reqs do
      assert {"user-agent", HTTP.user_agent()} in headers
    end

    [{_, _, h0}, {_, _, h1} | _] = reqs
    assert {"accept", "application/vnd.github+json"} in h0
    assert {"accept", "application/octet-stream"} in h1
  end

  test "notes are cut to 4000 characters", %{tmp_dir: tmp} do
    long = String.duplicate("é", 5000)

    {_base, server, _dir} =
      start(routes(latest(&Map.merge(&1, %{"tag_name" => "v1.0.0", "body" => long}))), tmp)

    Updates.check(server, true)
    assert %{notes: notes} = await("available")
    assert String.length(notes) == 4000
  end

  for {name, t} <- [equal: "v0.4.1", older: "v0.3.9", older_major: "0.4.0"] do
    test "#{name} tag #{t} is up to date, with one request", %{tmp_dir: tmp} do
      {base, server, _dir} = start(routes(tag(unquote(t))), tmp)
      Updates.check(server, true)
      s = await("up_to_date")
      assert s.latest == nil and s.download_error == nil and is_binary(s.checked_at)
      assert requested_urls(base) == [Urls.quicksilver_latest_release()]
    end
  end

  for t <- [
        "v1.2",
        "latest",
        "v01.2.3",
        "1.2.3-beta",
        "vv1.2.3",
        "v1.2.3 ",
        "1.2.3.4",
        "v9999999999.0.0"
      ] do
    test "garbage tag #{inspect(t)} is no update", %{tmp_dir: tmp} do
      {base, server, _dir} = start(routes(tag(unquote(t))), tmp)
      Updates.check(server, true)
      await("up_to_date")
      assert requested_urls(base) == [Urls.quicksilver_latest_release()]
    end
  end

  test "parse_version/1 and parse_sha_file/1" do
    assert Updates.parse_version("v0.5.1") == {:ok, {0, 5, 1}}
    assert Updates.parse_version("10.0.0") == {:ok, {10, 0, 0}}
    assert Updates.parse_version(nil) == :error
    assert Updates.parse_version("v0.5") == :error

    h = String.duplicate("aB", 32)
    lower = String.downcase(h)
    assert Updates.parse_sha_file(h <> "  Quicksilver-Setup.exe\r\n") == {:ok, lower}
    assert Updates.parse_sha_file(h <> " Quicksilver-Setup.exe") == {:ok, lower}
    assert Updates.parse_sha_file(h <> " *Quicksilver-Setup.exe\n") == {:ok, lower}
    assert Updates.parse_sha_file(h <> "  Other.exe") == :error
    assert Updates.parse_sha_file(h <> "  Quicksilver-Setup.exe\nmore") == :error
    assert Updates.parse_sha_file("abc  Quicksilver-Setup.exe") == :error
    assert Updates.parse_sha_file("<html>") == :error
  end

  test "a missing asset is bad_release and nothing is downloaded", %{tmp_dir: tmp} do
    drop_sha = fn b ->
      b
      |> Map.put("tag_name", "v0.5.0")
      |> Map.update!("assets", fn as -> Enum.reject(as, &(&1["name"] =~ "sha256")) end)
    end

    {base, server, _dir} = start(routes(latest(drop_sha)), tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release"} = await("failed")
    assert requested_urls(base) == [Urls.quicksilver_latest_release()]
  end

  test "a release page outside the repo is bad_release", %{tmp_dir: tmp} do
    bad = fn b ->
      Map.merge(b, %{"tag_name" => "v0.5.0", "html_url" => "https://evil.example/releases/"})
    end

    {_base, server, _dir} = start(routes(latest(bad)), tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release", latest: nil} = await("failed")
  end

  test "a bad .sha256 file is bad_release and the installer isn't requested", %{tmp_dir: tmp} do
    {base, server, dir} = start(routes(tag("v0.5.0"), sha_body: "<html>nope</html>"), tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release", latest: "0.5.0"} = await("failed")
    refute Urls.quicksilver_release_asset(@installer_id) in requested_urls(base)
    assert File.ls(dir) in [{:ok, []}, {:error, :enoent}]
  end

  test "a hash mismatch deletes the download", %{tmp_dir: tmp} do
    {_base, server, dir} = start(routes(tag("v0.5.0"), sha_body: sha_line("other bytes")), tmp)
    Updates.check(server, true)
    assert %{download_error: "hash_mismatch", installer_path: nil, sha256: nil} = await("failed")
    assert File.ls!(dir) == []
  end

  test "an installer the release lists as too large is never downloaded", %{tmp_dir: tmp} do
    {base, server, _dir} = start(routes(tag("v0.5.0")), tmp, max_bytes: 1_000_000)
    Updates.check(server, true)
    assert %{download_error: "too_large"} = await("failed")
    assert requested_urls(base) == [Urls.quicksilver_latest_release()]
  end

  test "a download over the cap is stopped and deleted", %{tmp_dir: tmp} do
    small_size = fn b ->
      b
      |> Map.put("tag_name", "v0.5.0")
      |> Map.update!("assets", fn as -> Enum.map(as, &Map.put(&1, "size", 10)) end)
    end

    {_base, server, dir} = start(routes(latest(small_size)), tmp, max_bytes: 100)
    Updates.check(server, true)
    assert %{download_error: "too_large"} = await("failed")
    assert File.ls!(dir) == []
  end

  test "a redirect to another host is refused and never followed", %{tmp_dir: tmp} do
    r =
      routes(tag("v0.5.0"))
      |> Map.put(Urls.quicksilver_release_asset(@sha_id), redirect("https://evil.example/sha"))

    {base, server, _dir} = start(r, tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release"} = await("failed")
    refute "https://evil.example/sha" in requested_urls(base)
  end

  test "a plain-http redirect on the right host is refused too", %{tmp_dir: tmp} do
    r =
      routes(tag("v0.5.0"))
      |> Map.put(
        Urls.quicksilver_release_asset(@sha_id),
        redirect("http://release-assets.githubusercontent.com/sha")
      )

    {_base, server, _dir} = start(r, tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release"} = await("failed")
  end

  test "a refused TLS chain on the asset host is available + tls, remembered for the release",
       %{tmp_dir: tmp} do
    alert =
      {:error, {:transport, {:tls_alert, {:unsupported_certificate, ~c"key_usage_mismatch"}}}}

    r = routes(tag("v0.5.0")) |> Map.put(@asset_host <> "/sha?sig=1", alert)
    {base, server, _dir} = start(r, tmp, min_gap_ms: 0)

    Updates.check(server, true)
    assert %{download_error: nil} = await("available")
    assert %{download_error: "tls", latest: "0.5.0", installer_path: nil} = await("available")
    assert length(requested_urls(base)) == 3

    # The next check only asks for the release: the refusal is remembered.
    Updates.check(server, true)
    await("checking")
    assert %{download_error: "tls"} = await("available")
    assert length(requested_urls(base)) == 4
  end

  test "disabled: no requests, before the first check and after check(false)", %{tmp_dir: tmp} do
    {base, server, _dir} = start(routes(tag("v0.5.0")), tmp, interval_ms: 20)
    Process.sleep(60)
    assert requested_urls(base) == []
    assert %{state: "disabled", current: @current, checked_at: nil} = Updates.status(server)

    assert %{state: "disabled"} = Updates.check(server, false)
    Process.sleep(60)
    assert requested_urls(base) == []
  end

  test "check(false) stops the hourly checks", %{tmp_dir: tmp} do
    {base, server, _dir} = start(routes(tag("v0.4.1")), tmp, interval_ms: 30)
    Updates.check(server, true)
    await("up_to_date")
    Updates.check(server, false)
    await("disabled")
    n = length(requested_urls(base))
    Process.sleep(100)
    assert length(requested_urls(base)) == n
  end

  test "manual checks run at most once a minute", %{tmp_dir: tmp} do
    {base, server, _dir} = start(routes(tag("v0.4.1")), tmp)
    Updates.check(server, true)
    await("up_to_date")
    assert %{state: "up_to_date"} = Updates.check(server, true)
    Updates.check(server, false)
    # Re-enabled within the minute: the last result again, no request.
    assert %{state: "up_to_date"} = Updates.check(server, true)
    Process.sleep(30)
    assert requested_urls(base) == [Urls.quicksilver_latest_release()]
  end

  test "checks repeat every interval", %{tmp_dir: tmp} do
    {base, server, _dir} = start(routes(tag("v0.4.1")), tmp, interval_ms: 20)
    Updates.check(server, true)
    eventually(fn -> length(requested_urls(base)) >= 3 end)
    # Background checks don't flash "checking".
    assert %{state: "up_to_date"} = Updates.status(server)
  end

  test "cleanup removes old installers and stray .part files, nothing else", %{tmp_dir: tmp} do
    {_base, server, dir} = start(routes(tag("v0.5.0")), tmp)
    File.mkdir_p!(dir)

    for f <-
          ~w(Quicksilver-Setup-0.3.0.exe Quicksilver-Setup-0.4.1.exe Quicksilver-Setup-0.4.9.exe
             Quicksilver-Setup-0.4.9.exe.part Quicksilver-Setup-0.6.0.exe notes.txt
             Quicksilver-Setup-0.3.0.exe.bak),
        do: File.write!(Path.join(dir, f), "x")

    Updates.check(server, true)
    await("ready")

    assert Enum.sort(File.ls!(dir)) ==
             ~w(Quicksilver-Setup-0.3.0.exe.bak Quicksilver-Setup-0.5.0.exe
                Quicksilver-Setup-0.6.0.exe notes.txt)
  end

  test "a verified file already there is reused without downloading", %{tmp_dir: tmp} do
    {base, server, dir} = start(routes(tag("v0.5.0")), tmp, min_gap_ms: 0)
    File.mkdir_p!(dir)
    File.write!(installer_path(dir, "0.5.0"), @installer_bytes)

    Updates.check(server, true)
    assert %{sha256: sha} = await("ready")
    assert sha == sha(@installer_bytes)
    refute Urls.quicksilver_release_asset(@installer_id) in requested_urls(base)
    n = length(requested_urls(base))

    # Next check: the release only; the file is re-hashed, not re-fetched.
    Updates.check(server, true)
    await("checking")
    await("ready")
    assert length(requested_urls(base)) == n + 1

    # A changed file is not trusted: hashed against the .sha256 again, downloaded again.
    File.write!(installer_path(dir, "0.5.0"), "tampered")
    Updates.check(server, true)
    await("checking")
    await("ready")
    assert File.read!(installer_path(dir, "0.5.0")) == @installer_bytes
    assert Urls.quicksilver_release_asset(@installer_id) in requested_urls(base)
  end

  test "network errors are offline, 404 is no release", %{tmp_dir: tmp} do
    r = routes([{:error, :econnrefused}, %HTTP.Response{status: 404, body: "{}"}])
    {_base, server, _dir} = start(r, tmp, min_gap_ms: 0)
    Updates.check(server, true)
    assert %{download_error: "offline"} = await("failed")
    Updates.check(server, true)
    await("checking")
    assert %{download_error: nil} = await("up_to_date")
  end

  test "an exhausted GitHub rate limit waits for the header's reset", %{tmp_dir: tmp} do
    now = ~U[2026-12-13 21:00:00Z]
    reset = DateTime.to_unix(now) + 600

    limited = %HTTP.Response{
      status: 403,
      headers: [{"x-ratelimit-remaining", "0"}, {"x-ratelimit-reset", Integer.to_string(reset)}],
      body: "{}"
    }

    {base, server, _dir} = start(routes(limited), tmp, min_gap_ms: 0, now: fn -> now end)
    Updates.check(server, true)
    assert %{download_error: "rate_limited"} = await("failed")

    # Before the reset nothing is sent.
    Updates.check(server, true)
    await("checking")
    assert %{download_error: "rate_limited"} = await("failed")
    assert length(requested_urls(base)) == 1
  end

  test "a download failing mid-way leaves no .part and stays available", %{tmp_dir: tmp} do
    r = routes(tag("v0.5.0"), installer: {:error, :closed})
    {_base, server, dir} = start(r, tmp)
    Updates.check(server, true)
    assert %{download_error: nil} = await("available")
    assert %{download_error: "offline", latest: "0.5.0"} = await("available")
    assert File.ls!(dir) == []
  end

  test "an asset endpoint that answers without a redirect is refused", %{tmp_dir: tmp} do
    r = routes(tag("v0.5.0")) |> Map.put(Urls.quicksilver_release_asset(@sha_id), ok("x"))
    {base, server, _dir} = start(r, tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release"} = await("failed")
    refute (@asset_host <> "/sha?sig=1") in requested_urls(base)
  end

  test "a redirect from the asset host itself is not followed", %{tmp_dir: tmp} do
    r =
      routes(tag("v0.5.0"))
      |> Map.put(@asset_host <> "/exe?sig=2", redirect(@asset_host <> "/elsewhere"))

    {base, server, dir} = start(r, tmp)
    Updates.check(server, true)
    assert %{download_error: "bad_release"} = await("failed")
    refute (@asset_host <> "/elsewhere") in requested_urls(base)
    assert File.ls!(dir) == []
  end

  test "without curl.exe the update stays available with the tls fallback", %{tmp_dir: tmp} do
    missing = Path.join(tmp, "no-such-curl.exe")

    {base, server, _dir} =
      start(routes(tag("v0.5.0")), tmp, downloader: {Curl, curl_path: missing})

    Updates.check(server, true)
    assert %{download_error: nil} = await("available")
    assert %{download_error: "tls", latest: "0.5.0"} = await("available")
    # Only the API's redirect was asked for; nothing reached the asset host.
    assert requested_urls(base) == [
             Urls.quicksilver_latest_release(),
             Urls.quicksilver_release_asset(@sha_id)
           ]
  end

  describe "HTTP.Curl" do
    test "the executable is the absolute System32 path, never PATH" do
      path = Curl.default_path()
      assert Path.type(path) == :absolute
      assert path |> String.downcase() |> String.ends_with?("system32/curl.exe")
    end

    test "arguments: no config file, https only, no redirects, caps, our User-Agent" do
      url = @asset_host <> "/exe?sig=a&b=%2F"
      args = Curl.args(url, "C:/x/f.part", max_bytes: 200, total_timeout_ms: 600_000)

      assert hd(args) == "-q"
      assert List.last(args) == url
      refute "-L" in args or "--location" in args

      for {flag, v} <- [
            {"--proto", "=https"},
            {"--max-redirs", "0"},
            {"--max-filesize", "200"},
            {"--max-time", "600"},
            {"-A", HTTP.user_agent()},
            {"-o", "C:/x/f.part"}
          ] do
        assert Enum.at(args, Enum.find_index(args, &(&1 == flag)) + 1) == v
      end

      assert "--tlsv1.2" in args and "-f" in args
    end

    test "exit codes and statuses map to update errors" do
      assert Curl.classify(0, 200, "") == :ok
      assert Curl.classify(0, 302, "") == {:error, :bad_release}
      assert Curl.classify(6, nil, "") == {:error, :offline}
      assert Curl.classify(7, nil, "") == {:error, :offline}
      assert Curl.classify(28, nil, "") == {:error, :offline}
      assert Curl.classify(35, nil, "") == {:error, :tls}
      assert Curl.classify(60, nil, "") == {:error, :tls}
      assert Curl.classify(63, nil, "") == {:error, :too_large}
      assert Curl.classify(22, 404, "") == {:error, :bad_release}
      assert Curl.classify(22, 403, "") == {:error, :rate_limited}
      assert Curl.classify(99, nil, "") == {:error, :offline}
    end
  end
end
