defmodule Quicksilver.MixProject do
  use Mix.Project

  @version "0.1.0"

  def project do
    [
      app: :quicksilver,
      version: @version,
      elixir: "~> 1.18",
      elixirc_paths: elixirc_paths(Mix.env()),
      start_permanent: Mix.env() == :prod,
      deps: deps(),
      releases: releases()
    ]
  end

  # B6: a self-contained release (ERTS included) that runs on a PC without
  # Elixir or Erlang, from any folder (including paths with spaces such as
  # C:\Program Files\Quicksilver\backend). Build with
  # `MIX_ENV=prod mix release`; see RELEASE.md for the launch command the client
  # uses. VM flags and env: rel/vm.args.eex, rel/env.bat.eex.
  defp releases do
    [
      quicksilver: [
        include_executables_for: [:windows],
        include_erts: true,
        applications: [quicksilver: :permanent],
        strip_beams: true,
        steps: [:assemble, &drop_erts_debug_files/1]
      ]
    ]
  end

  # The Windows ERTS ships debug symbols (*.pdb) and a debug emulator
  # (beam.debug.smp.dll, only used with `-emu_type debug`): about 27 MB the
  # installed app never loads.
  defp drop_erts_debug_files(release) do
    erts_bin = Path.join([release.path, "erts-#{release.erts_version}", "bin"])

    for file <-
          Path.wildcard(Path.join(erts_bin, "*.pdb")) ++
            [Path.join(erts_bin, "beam.debug.smp.dll")] do
      File.rm(file)
    end

    release
  end

  def application do
    [
      extra_applications: [:logger],
      mod: {Quicksilver.Application, []}
    ]
  end

  defp elixirc_paths(:test), do: ["lib", "test/support"]
  defp elixirc_paths(_), do: ["lib"]

  # External API access is owned by the integrations lane (CLAUDE.md rule 3,
  # docs/DATA_SOURCES.md). Its only HTTP client is `mint`, used solely by
  # `Quicksilver.Integrations.HTTP`; never call it from anywhere else.
  defp deps do
    [
      {:bandit, "~> 1.6"},
      {:websock_adapter, "~> 0.5"},
      {:jason, "~> 1.4"},
      # HTTP client for Quicksilver.Integrations (TLS via OTP's cacerts_get/0).
      {:mint, "~> 1.6"},
      # Test-only WebSocket client used to drive the gateway in tests.
      {:mint_web_socket, "~> 1.0", only: :test}
    ]
  end
end
