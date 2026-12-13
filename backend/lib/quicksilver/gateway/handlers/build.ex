defmodule Quicksilver.Gateway.Handlers.Build do
  @moduledoc """
  PROTOCOL.md "Builds: Path of Building": `build.list` → `build.list.result`,
  `build.load` → `build.result` or `error`. The work is `Quicksilver.Builds`.

    * `build.list {}`: lists PoB's saved-builds folder (`conn.opts.builds_dir`,
      default `Quicksilver.Builds.Folder.default_dir/0`) in a task (disk I/O
      on a big folder must not hold up the connection).
    * `build.load {source, value}`: `source` must be `"saved"`, `"code"` or
      `"link"` and `value` a string, else `bad_request`. The load runs in a
      task under the gateway's task supervisor (it may read 8 MiB, inflate,
      parse, wait for tree data or a link fetch). Errors: `build_not_found`,
      `bad_build`, `unsupported_link`, `upstream_unavailable`; a crash is
      `internal`.
    * **One load in flight per connection**: a new `build.load` kills the
      previous load's task; the superseded request gets no reply (the client
      has moved on to the new one). Tracked in `conn.assigns.build_load`
      (`%{id, token}`); a result whose token isn't the current one is
      dropped.

  The load task runs with a `max_heap_size` cap so a hostile build can't
  take the VM's memory: the task is killed (→ `internal`) instead.
  """

  @behaviour Quicksilver.Gateway.Handler

  require Logger

  alias Quicksilver.Builds
  alias Quicksilver.Gateway.Connection

  @sources ["saved", "code", "link"]
  # Words (8 bytes each): 512 MiB for one load, far above a real build
  # (an 8 MiB document parses in well under 100 MiB).
  @max_heap_words div(512 * 1024 * 1024, 8)

  @impl true
  def handle_message("build.list", _payload, conn) do
    dir = builds_dir(conn)
    {:async, fn -> Builds.list(dir) end, conn}
  end

  def handle_message("build.load", %{"source" => source, "value" => value}, conn)
      when source in @sources and is_binary(value) do
    conn = supersede(conn)
    token = make_ref()
    opts = [dir: builds_dir(conn), source: conn.opts.build_source]

    job = fn ->
      Process.flag(:max_heap_size, %{size: @max_heap_words, kill: true, error_logger: true})
      {token, run(source, value, opts)}
    end

    assigns = Map.put(conn.assigns, :build_load, %{id: conn.request_id, token: token})
    {:async, job, %{conn | assigns: assigns}}
  end

  def handle_message("build.load", _payload, conn),
    do:
      {:error, :bad_request,
       ~s[build.load needs "source" ("saved", "code" or "link") and a string "value".], conn}

  defp run(source, value, opts) do
    Builds.load(source, value, opts)
  rescue
    exception ->
      Logger.error(
        "gateway: build load crashed: " <> Exception.format(:error, exception, __STACKTRACE__)
      )

      {:error, :internal, "Something went wrong in the backend."}
  end

  # Kills the previous load of this connection, if it is still running.
  defp supersede(conn) do
    for {_ref, {pid, __MODULE__, "build.load", _id}} <- conn.tasks do
      Process.exit(pid, :kill)
    end

    conn
  end

  defp builds_dir(%Connection{opts: opts}) do
    case Map.get(opts, :builds_dir) do
      nil -> Builds.Folder.default_dir()
      dir -> dir
    end
  end

  # --- Task results ------------------------------------------------------------------

  @impl true
  def handle_async("build.list", {:ok, payload}, conn),
    do: {:reply, "build.list.result", payload, conn}

  def handle_async("build.list", {:exit, reason}, conn) do
    Logger.error("gateway: build.list task died: #{inspect(reason)}")
    {:error, :internal, "Something went wrong in the backend.", conn}
  end

  def handle_async("build.load", {:ok, {token, outcome}}, conn) do
    case current(conn) do
      %{token: ^token} ->
        conn = clear(conn)

        case outcome do
          {:ok, payload} -> {:reply, "build.result", payload, conn}
          {:error, code, message} -> {:error, code, message, conn}
        end

      _superseded ->
        {:noreply, conn}
    end
  end

  def handle_async("build.load", {:exit, reason}, conn) do
    still_running? =
      Enum.any?(conn.tasks, &match?({_ref, {_pid, __MODULE__, "build.load", _id}}, &1))

    case current(conn) do
      # The current load died (crash or heap cap); a killed superseded load
      # leaves the newer one running and gets no reply.
      %{id: id} when not still_running? and id == conn.request_id ->
        Logger.error("gateway: build.load task died: #{inspect(reason)}")
        {:error, :internal, "Something went wrong in the backend.", clear(conn)}

      _ ->
        {:noreply, conn}
    end
  end

  defp current(conn), do: Map.get(conn.assigns, :build_load)
  defp clear(conn), do: %{conn | assigns: Map.delete(conn.assigns, :build_load)}
end
