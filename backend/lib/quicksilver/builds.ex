defmodule Quicksilver.Builds do
  @moduledoc """
  Path of Building builds (PROTOCOL "Builds: Path of Building"): the work
  behind `build.list` and `build.load`. No processes of its own; the gateway
  runs `load/3` in a task.

  Pipeline for a load: get the XML (saved file, or export code → base64 →
  capped zlib inflate, `Quicksilver.Builds.Code`) → hardened XML parse
  (`Quicksilver.Builds.Xml`) → payload (`Quicksilver.Builds.Build`, items via
  `Quicksilver.Builds.PobItem`) with the passive tree names from the
  `Quicksilver.Builds.Source`.

  Errors are `{:error, code, message}` with `code` one of PROTOCOL's
  `build_not_found`, `bad_build`, `unsupported_link`, `upstream_unavailable`.
  """

  require Logger

  alias Quicksilver.Builds.{Build, Code, Folder, Xml}

  @type error ::
          {:error, :build_not_found | :bad_build | :unsupported_link | :upstream_unavailable,
           String.t()}

  @doc "The `build.list.result` payload for `dir` (default: PoB's folder)."
  @spec list(String.t() | nil) :: map()
  def list(dir), do: Folder.list(dir)

  @doc """
  Loads a build. `source` is `"saved"`, `"code"` or `"link"`. Options:
  `:dir` (the saved-builds folder) and `:source` (`{module, arg}` of
  `Quicksilver.Builds.Source`).
  """
  @spec load(String.t(), String.t(), keyword()) :: {:ok, map()} | error()
  def load("saved", id, opts) do
    with {:ok, path} <- Folder.resolve(opts[:dir], id),
         {:ok, xml} <- Folder.read(path),
         {:ok, payload} <- from_xml(xml, opts) do
      {:ok,
       %{payload | name: id |> Path.basename() |> Path.rootname(), export_code: Code.encode(xml)}}
    end
    |> errors()
  end

  def load("code", code, opts) do
    code = String.trim(code)

    with {:ok, xml} <- Code.decode(code),
         {:ok, payload} <- from_xml(xml, opts) do
      {:ok, %{payload | export_code: code}}
    end
    |> errors()
  end

  def load("link", url, opts) do
    {module, arg} = opts[:source]

    case module.fetch_build_code(arg, String.trim(url)) do
      {:ok, code} when is_binary(code) ->
        load("code", code, opts)

      {:error, :unsupported_link} ->
        {:error, :unsupported_link, "Only pobb.in and pastebin.com links can be loaded."}

      {:error, reason} ->
        Logger.info("builds: link fetch failed: #{inspect(reason)}")
        {:error, :upstream_unavailable, "The build link couldn't be fetched."}
    end
  end

  defp from_xml(xml, opts) do
    with {:ok, root} <- Xml.parse(xml) do
      Build.from_xml(root, tree_nodes(opts[:source]))
    end
  end

  defp tree_nodes({module, arg}) do
    case module.tree_nodes(arg) do
      {:ok, %{} = nodes} -> {:ok, nodes}
      other -> {:error, other}
    end
  catch
    :exit, reason -> {:error, {:exit, reason}}
  end

  defp tree_nodes(_), do: {:error, :no_source}

  defp errors({:ok, _} = ok), do: ok
  defp errors({:error, code, _message} = e) when is_atom(code), do: e

  defp errors({:error, :build_not_found}),
    do: {:error, :build_not_found, "That saved build doesn't exist."}

  defp errors({:error, :too_large}),
    do: {:error, :bad_build, "The build is too large."}

  defp errors({:error, :dtd}),
    do: {:error, :bad_build, "The build file isn't a valid Path of Building build."}

  defp errors({:error, reason}) when reason in [:bad_base64, :bad_zlib],
    do: {:error, :bad_build, "That isn't a valid Path of Building code."}

  defp errors({:error, _}),
    do: {:error, :bad_build, "That isn't a valid Path of Building build."}
end
