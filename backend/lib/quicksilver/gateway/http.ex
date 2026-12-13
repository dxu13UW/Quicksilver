defmodule Quicksilver.Gateway.HTTP do
  @moduledoc """
  The HTTP entry point. Only `GET /ws` exists: it upgrades to a WebSocket
  handled by `Quicksilver.Gateway.Socket`. Everything else is 404.

  On `GET /ws`, in this order:

    1. A request that carries an `Origin` header (any value, including `null`
       or an empty one) is refused with 403 before the upgrade (PROTOCOL.md
       "Origin check"). Browsers always send `Origin` and the Qt client sends
       none, so this keeps web pages in the user's browser from reaching the
       backend, even in dev mode where there's no token.
    2. A request that isn't a valid WebSocket upgrade is 400.
    3. Otherwise the connection is upgraded.
  """

  @behaviour Plug

  import Plug.Conn
  require Logger

  @impl Plug
  def init(gateway_opts), do: gateway_opts

  @impl Plug
  def call(%Plug.Conn{method: "GET", path_info: ["ws"]} = conn, gateway_opts) do
    case get_req_header(conn, "origin") do
      [] ->
        upgrade(conn, gateway_opts)

      origins ->
        # The Origin value is attacker-controlled: log a bounded form only.
        Logger.info("gateway: rejected /ws request with Origin #{log_safe(origins)}")
        conn |> send_resp(403, "Forbidden") |> halt()
    end
  end

  def call(conn, _opts), do: conn |> send_resp(404, "Not found") |> halt()

  @doc """
  A short, single-line form of an untrusted value for the log (security review
  #2): strings are cut to 40 characters, lists to 5 elements, and `inspect`
  escapes control characters, so a peer can neither fill the disk through the
  log nor forge log lines.
  """
  @spec log_safe(term()) :: String.t()
  def log_safe(value), do: inspect(value, printable_limit: 40, limit: 5)

  defp upgrade(conn, gateway_opts) do
    conn
    |> WebSockAdapter.upgrade(Quicksilver.Gateway.Socket, gateway_opts,
      # No idle timeout: the client may stay silent for hours while the server
      # pushes health. A dead client is detected by the TCP close (loopback only).
      timeout: :infinity,
      max_frame_size: gateway_opts.max_frame_size,
      compress: false,
      validate_utf8: true
    )
    |> halt()
  rescue
    e in WebSockAdapter.UpgradeError ->
      Logger.info("gateway: rejected non-WebSocket request to /ws: #{Exception.message(e)}")
      conn |> send_resp(400, "WebSocket upgrade required") |> halt()
  end
end
