defmodule Quicksilver.Gateway.LogHygieneTest do
  # Security review #2: values an unauthenticated peer controls (the type of a
  # pre-hello message, the Origin header) reach the log only in a bounded,
  # single-line form, so a local process can't fill the disk or forge lines.
  #
  # Not async: raises the Socket/HTTP module log level to :info (the test config
  # level is :warning) and restores it afterwards.
  use Quicksilver.GatewayCase, async: false

  import ExUnit.CaptureLog
  alias Quicksilver.Gateway.{HTTP, Socket}

  setup do
    for mod <- [Socket, HTTP], do: Logger.put_module_level(mod, :info)
    on_exit(fn -> for mod <- [Socket, HTTP], do: Logger.delete_module_level(mod) end)
  end

  test "log_safe bounds strings and lists and escapes control characters" do
    long = String.duplicate("A", 100_000)
    out = HTTP.log_safe(long)
    assert String.length(out) < 60
    assert out =~ "..."

    assert HTTP.log_safe("evil\n[error] forged line") == ~s("evil\\n[error] forged line")
    assert HTTP.log_safe(Enum.to_list(1..1000)) == "[1, 2, 3, 4, 5, ...]"
    assert String.length(HTTP.log_safe(List.duplicate(long, 1000))) < 400
    assert HTTP.log_safe(<<0xFF, 0xFE>> <> long) |> String.length() < 60
  end

  test "a huge pre-hello type is logged truncated", ctx do
    type = "x" <> String.duplicate("A", 500_000) <> "\nforged"

    log =
      capture_log([level: :info], fn ->
        client = connect!(ctx.port)
        WSClient.send_json(client, %{"type" => type, "id" => "c-1", "payload" => %{}})
        assert recv_json!(client)["payload"]["code"] == "unauthorized"
        assert assert_closed!(client) == 1008
      end)

    assert log =~ "sent before hello"
    assert byte_size(log) < 1_000
    refute log =~ "forged"
  end

  test "a long Origin header is logged truncated", ctx do
    origin = "http://" <> String.duplicate("a", 5_000) <> ".example"

    log =
      capture_log([level: :info], fn ->
        assert {:error, %Mint.WebSocket.UpgradeFailureError{status_code: 403}} =
                 WSClient.connect(ctx.port, "/ws", [{"origin", origin}])
      end)

    assert log =~ "rejected /ws request with Origin"
    assert byte_size(log) < 1_000
    refute log =~ ".example"
  end
end
