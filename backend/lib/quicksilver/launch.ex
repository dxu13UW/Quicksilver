defmodule Quicksilver.Launch do
  @moduledoc """
  Launch-time configuration and the readiness line (PROTOCOL.md "Launch and lifetime").

  Environment variables, read once at boot:

    * `QUICKSILVER_PORT`: TCP port to bind on `127.0.0.1`. Unset or empty means
      47474. `0` means the OS picks a free port (what the production client uses).
    * `QUICKSILVER_TOKEN`: the per-launch token the client must present in `hello`.
      Required: unset or empty refuses to start (security review #1), unless the
      development opt-in below is set.
    * `QUICKSILVER_ALLOW_NO_TOKEN=1`: development opt-in that lets the backend run
      with no token (the hello token check is off; a warning is logged). It only
      works where app env `:allow_no_token_opt_in` is `true` (`config/dev.exs`,
      `config/test.exs`). A `mix release` is built with `MIX_ENV=prod`, where it is
      `false`, so in the shipped backend the variable is refused, not obeyed.
    * `QUICKSILVER_EXIT_ON_STDIN_EOF`: development convenience, not part of the
      protocol. Set to `0` to keep running when stdin closes, e.g. when started in
      the background with stdin at `/dev/null`. The client never sets it.

  When the listener is up, `announce/2` writes exactly one line to stdout:

      QUICKSILVER_READY {"port":53123,"protocol_version":1}
  """

  @default_port 47474

  @type t :: %{port: :inet.port_number(), token: String.t() | nil, exit_on_stdin_eof: boolean()}

  @doc "The development default port."
  @spec default_port() :: :inet.port_number()
  def default_port, do: @default_port

  @doc """
  Resolves launch configuration.

  With app env `read_launch_env: true` (the default) the values come from the OS
  environment. Tests set it to `false` and use the app env keys `:port`, `:token`
  and `:exit_on_stdin_eof` instead, so a stray exported variable can't break them.

  On an invalid `QUICKSILVER_PORT` or a missing token (without the permitted
  dev opt-in) it writes one readable line to stderr and halts the VM with exit
  status 1: failing to boot is better than silently binding a different port than
  asked, or serving without authentication. (A plain raise would bury the reason
  in an application-start crash report.)
  """
  @spec config!() :: t()
  def config! do
    app = Application.get_all_env(:quicksilver)

    if Keyword.get(app, :read_launch_env, true) do
      case parse_env(System.get_env(), Keyword.get(app, :allow_no_token_opt_in, false)) do
        {:ok, config} ->
          config

        {:error, message} ->
          IO.puts(:stderr, "quicksilver: cannot start: " <> message)
          System.halt(1)
      end
    else
      %{
        port: Keyword.get(app, :port, @default_port),
        token: Keyword.get(app, :token),
        exit_on_stdin_eof: Keyword.get(app, :exit_on_stdin_eof, true)
      }
    end
  end

  @doc """
  Pure parser for the launch environment variables. See the module doc.

  `opt_in_permitted?` says whether `QUICKSILVER_ALLOW_NO_TOKEN=1` may be honoured
  (app env `:allow_no_token_opt_in`; `false` in a release).
  """
  @spec parse_env(%{optional(String.t()) => String.t()}, boolean()) ::
          {:ok, t()} | {:error, String.t()}
  def parse_env(env, opt_in_permitted? \\ false) when is_map(env) do
    with {:ok, port} <- parse_port(Map.get(env, "QUICKSILVER_PORT")),
         {:ok, token} <- parse_token(Map.get(env, "QUICKSILVER_TOKEN"), env, opt_in_permitted?) do
      {:ok,
       %{
         port: port,
         token: token,
         exit_on_stdin_eof: Map.get(env, "QUICKSILVER_EXIT_ON_STDIN_EOF") not in ["0", "false"]
       }}
    end
  end

  defp parse_port(nil), do: {:ok, @default_port}

  defp parse_port(value) do
    case String.trim(value) do
      "" ->
        {:ok, @default_port}

      trimmed ->
        case Integer.parse(trimmed) do
          {port, ""} when port in 0..65_535 ->
            {:ok, port}

          _ ->
            {:error,
             "QUICKSILVER_PORT must be an integer from 0 to 65535, got: #{inspect(value)}"}
        end
    end
  end

  defp parse_token(value, env, opt_in_permitted?) do
    case String.trim(value || "") do
      "" -> no_token(Map.get(env, "QUICKSILVER_ALLOW_NO_TOKEN"), opt_in_permitted?)
      token -> {:ok, token}
    end
  end

  defp no_token("1", true), do: {:ok, nil}

  defp no_token("1", false) do
    {:error,
     "QUICKSILVER_TOKEN is not set, and QUICKSILVER_ALLOW_NO_TOKEN is a development " <>
       "option that this build ignores. Start Quicksilver from Quicksilver.exe, " <>
       "which sets the token."}
  end

  defp no_token(_, _) do
    {:error,
     "QUICKSILVER_TOKEN is not set or empty, so clients could not be authenticated. " <>
       "Start Quicksilver from Quicksilver.exe, which sets the token. " <>
       "For development only, set QUICKSILVER_ALLOW_NO_TOKEN=1 to run without one."}
  end

  @doc "The readiness line for `port`, without a trailing newline."
  @spec ready_line(:inet.port_number()) :: String.t()
  def ready_line(port) when is_integer(port) do
    # Built by hand rather than with Jason so the key order is exactly the one in
    # PROTOCOL.md; the client may match on the literal prefix.
    ~s(QUICKSILVER_READY {"port":#{port},"protocol_version":#{Quicksilver.protocol_version()}})
  end

  @doc """
  Writes the readiness line to `device` (stdout by default). Called exactly once,
  by `Quicksilver.Application.start/2`, after the listener is bound.
  """
  @spec announce(:inet.port_number(), IO.device()) :: :ok
  def announce(port, device \\ :stdio) do
    IO.puts(device, ready_line(port))
  end
end
