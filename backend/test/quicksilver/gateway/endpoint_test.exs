defmodule Quicksilver.Gateway.EndpointTest do
  # CON-4 / NFR-REL-1: a restarted listener keeps the port announced in READY.
  # Not async: the port tests below pick a free port, release it and bind it
  # again; with other async tests opening listeners meanwhile, the OS could
  # hand that port to one of them first.
  use Quicksilver.GatewayCase, async: false

  test "a crashed listener is restarted on the same port", ctx do
    old = Process.whereis(ctx.endpoint)
    port = ctx.port

    ExUnit.CaptureLog.capture_log(fn ->
      Process.exit(old, :kill)
      wait_for_new_pid(ctx.endpoint, old)
    end)

    assert Quicksilver.Gateway.Endpoint.port(ctx.endpoint) == port
    {_client, welcome, _health} = handshake!(port, ctx.token)
    assert welcome["type"] == "welcome"
  end

  test "gateway options default to the PROTOCOL values" do
    opts = Quicksilver.Gateway.Endpoint.gateway_opts([])
    assert opts.hello_timeout_ms == 5_000
    assert opts.health_interval_ms == 5_000
    assert opts.token == nil
  end

  # Security review #7: SO_EXCLUSIVEADDRUSE on Windows; no second bind of our port.
  test "the listener asks for exclusive address use" do
    assert Quicksilver.Gateway.Endpoint.transport_options()[:exclusiveaddruse] == true
  end

  test "a second bind to the listener's port fails (OS-chosen port)", ctx do
    assert_port_taken(ctx.port)
  end

  test "a fixed port works and can't be bound twice", ctx do
    # A free fixed port, like the dev default 47474 (not used here: the owner's
    # dev backend may be running on it).
    {:ok, probe} = :gen_tcp.listen(0, ip: {127, 0, 0, 1})
    {:ok, fixed} = :inet.port(probe)
    :ok = :gen_tcp.close(probe)

    name = :"endpoint_fixed_#{System.unique_integer([:positive])}"

    start_supervised!(
      {Quicksilver.Gateway.Endpoint,
       name: name, port: fixed, token: ctx.token, task_sup: ctx.task_sup},
      id: name
    )

    assert Quicksilver.Gateway.Endpoint.port(name) == fixed
    {_client, welcome, _health} = handshake!(fixed, ctx.token)
    assert welcome["type"] == "welcome"
    assert_port_taken(fixed)
  end

  defp assert_port_taken(port) do
    # Neither a plain gen_tcp socket, with or without SO_REUSEADDR ...
    # Winsock refuses a bind that collides with an SO_EXCLUSIVEADDRUSE owner
    # with WSAEADDRINUSE or WSAEACCES (which one depends on the sockets'
    # options and state, e.g. accepted connections on the port), so both are
    # a refusal. Any success fails the test.
    for opts <- [[reuseaddr: true], []] do
      assert {:error, reason} = :gen_tcp.listen(port, [ip: {127, 0, 0, 1}] ++ opts)
      assert reason in [:eaddrinuse, :eacces], "unexpected bind error #{inspect(reason)}"
    end

    # ... nor a second Quicksilver endpoint can bind it.
    name = :"endpoint_dup_#{System.unique_integer([:positive])}"

    ExUnit.CaptureLog.capture_log(fn ->
      assert {:error, _} =
               start_supervised(
                 {Quicksilver.Gateway.Endpoint, name: name, port: port, token: "x"},
                 id: name
               )
    end)
  end

  defp wait_for_new_pid(name, old, tries \\ 100) do
    case Process.whereis(name) do
      pid when is_pid(pid) and pid != old ->
        :ok

      _ when tries > 0 ->
        Process.sleep(10)
        wait_for_new_pid(name, old, tries - 1)

      _ ->
        flunk("listener was not restarted")
    end
  end
end
