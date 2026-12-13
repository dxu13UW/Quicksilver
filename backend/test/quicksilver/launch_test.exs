defmodule Quicksilver.LaunchTest do
  # PROTOCOL.md "Launch and lifetime"; CON-1.
  use ExUnit.Case, async: true

  import ExUnit.CaptureIO
  alias Quicksilver.Launch

  test "ready line is exactly the PROTOCOL format" do
    assert Launch.ready_line(53123) == ~s(QUICKSILVER_READY {"port":53123,"protocol_version":1})
  end

  test "announce prints one line to the device" do
    out = capture_io(fn -> Launch.announce(4242) end)
    assert out == ~s(QUICKSILVER_READY {"port":4242,"protocol_version":1}\n)
  end

  test "env: defaults to port 47474" do
    assert {:ok, %{port: 47474, token: "t", exit_on_stdin_eof: true}} =
             Launch.parse_env(%{"QUICKSILVER_TOKEN" => "t"})

    assert {:ok, %{port: 47474}} =
             Launch.parse_env(%{"QUICKSILVER_PORT" => "", "QUICKSILVER_TOKEN" => "t"})
  end

  # Security review #1: the token check must not fail open.
  test "env: a missing or empty token refuses to start" do
    for env <- [%{}, %{"QUICKSILVER_TOKEN" => ""}, %{"QUICKSILVER_TOKEN" => "  "}],
        permitted <- [false, true] do
      assert {:error, msg} = Launch.parse_env(env, permitted)
      assert msg =~ "QUICKSILVER_TOKEN is not set"
      assert msg =~ "QUICKSILVER_ALLOW_NO_TOKEN=1"
    end
  end

  test "env: QUICKSILVER_ALLOW_NO_TOKEN=1 runs without a token where permitted (dev)" do
    for token <- [nil, "", " "] do
      env =
        %{"QUICKSILVER_ALLOW_NO_TOKEN" => "1"}
        |> then(&if(token, do: Map.put(&1, "QUICKSILVER_TOKEN", token), else: &1))

      assert {:ok, %{token: nil}} = Launch.parse_env(env, true)
    end

    # Only the exact value "1" opts in.
    for value <- ["0", "true", "yes", ""] do
      assert {:error, _} = Launch.parse_env(%{"QUICKSILVER_ALLOW_NO_TOKEN" => value}, true)
    end
  end

  test "env: the opt-in is ignored where not permitted (prod / release)" do
    assert {:error, msg} = Launch.parse_env(%{"QUICKSILVER_ALLOW_NO_TOKEN" => "1"}, false)
    assert msg =~ "ignores"
    # The default is not permitted.
    assert {:error, _} = Launch.parse_env(%{"QUICKSILVER_ALLOW_NO_TOKEN" => "1"})
  end

  test "env: a real token wins over the opt-in" do
    assert {:ok, %{token: "abc"}} =
             Launch.parse_env(
               %{"QUICKSILVER_TOKEN" => " abc ", "QUICKSILVER_ALLOW_NO_TOKEN" => "1"},
               false
             )
  end

  test "config: the opt-in is permitted in dev/test config but not in config.exs (prod)" do
    assert Application.get_env(:quicksilver, :allow_no_token_opt_in) == true

    base = Config.Reader.read!(Path.expand("../../config/config.exs", __DIR__), env: :prod)
    assert base[:quicksilver][:allow_no_token_opt_in] == false
  end

  test "env: port 0 and explicit values" do
    assert {:ok, %{port: 0, token: "abc"}} =
             Launch.parse_env(%{"QUICKSILVER_PORT" => "0", "QUICKSILVER_TOKEN" => "abc"})

    assert {:ok, %{port: 50000}} =
             Launch.parse_env(%{"QUICKSILVER_PORT" => " 50000 ", "QUICKSILVER_TOKEN" => "t"})
  end

  test "env: invalid ports are errors" do
    for bad <- ["-1", "65536", "abc", "12x", "1.5"] do
      assert {:error, msg} =
               Launch.parse_env(%{"QUICKSILVER_PORT" => bad, "QUICKSILVER_TOKEN" => "t"})

      assert msg =~ "QUICKSILVER_PORT"
    end
  end

  test "env: stdin watch can be turned off for development" do
    assert {:ok, %{exit_on_stdin_eof: false}} =
             Launch.parse_env(%{
               "QUICKSILVER_EXIT_ON_STDIN_EOF" => "0",
               "QUICKSILVER_TOKEN" => "t"
             })
  end
end
