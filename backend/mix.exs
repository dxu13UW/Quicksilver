defmodule Quicksilver.MixProject do
  use Mix.Project

  # The product version lives in the repo-root VERSION file (one number for
  # backend, client and installer; see CLAUDE.md "Versioning").
  @version "../VERSION" |> Path.expand(__DIR__) |> File.read!() |> String.trim()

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
        steps: [:assemble, &drop_erts_debug_files/1, &drop_unused_executables/1]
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

  # Security review #10: ship only what the backend runs. The client starts
  # erts-*/bin/erl.exe, which loads erlexec.dll and beam.smp.dll; the VM starts
  # inet_gethost.exe for DNS. Everything else in erts-*/bin is a dev tool or a
  # distribution/service helper that is never used here (distribution is off,
  # see rel/env.bat.eex and rel/vm.args.eex) and only adds attack surface.
  @unused_erts_executables ~w(
    ct_run.exe dialyzer.exe epmd.exe erl_call.exe erl_log.exe erlc.exe
    erlsrv.exe escript.exe heart.exe start_erl.exe typer.exe yielding_c_fun.exe
  )

  # releases/COOKIE is only read by bin/quicksilver.bat, and only matters with
  # Erlang distribution, which is off. It was the same value in every install
  # of a build; rel/env.bat.eex now gives the .bat a random per-run cookie, so
  # the file is not shipped.
  defp drop_unused_executables(release) do
    erts_bin = Path.join([release.path, "erts-#{release.erts_version}", "bin"])

    for exe <- @unused_erts_executables, do: File.rm(Path.join(erts_bin, exe))
    File.rm(Path.join([release.path, "releases", "COOKIE"]))

    release
  end

  def application do
    [
      extra_applications: [:logger, :xmerl],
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
