defmodule Quicksilver.Builds.Folder do
  @moduledoc """
  Path of Building's saved-builds folder: finding it, listing it, and
  resolving a `build.list` id back to a file, strictly inside the folder.

  The folder is `<Documents>\\Path of Building\\Builds` (PoB Community's
  default). Documents is the Windows known folder, read from the registry
  (`HKCU\\...\\Explorer\\User Shell Folders\\Personal`, so a Documents folder
  moved to OneDrive or another drive is found), falling back to
  `%USERPROFILE%\\Documents`. App env `:pob_builds_dir` overrides it (tests).

  Only reads files; never writes or changes anything in PoB's folder.
  """

  @max_depth 3
  @max_builds 500
  # Upper bound on directory entries looked at by one listing, so a huge or
  # odd folder can't make build.list slow.
  @max_scanned 20_000
  @header_bytes 64 * 1024
  @max_file_bytes 8 * 1024 * 1024

  @doc "The saved-builds folder (it may not exist)."
  @spec default_dir() :: String.t() | nil
  def default_dir do
    case Application.get_env(:quicksilver, :pob_builds_dir) do
      dir when is_binary(dir) and dir != "" ->
        dir

      _ ->
        case documents_dir() do
          nil -> nil
          docs -> Path.join([docs, "Path of Building", "Builds"])
        end
    end
  end

  @doc "The Windows Documents folder, or nil."
  @spec documents_dir() :: String.t() | nil
  def documents_dir do
    registry_documents() || profile_documents()
  end

  defp profile_documents do
    case System.get_env("USERPROFILE") do
      p when is_binary(p) and p != "" -> Path.join(normalize(p), "Documents")
      _ -> nil
    end
  end

  defp registry_documents do
    with {:win32, _} <- :os.type(),
         {:ok, reg} <- :win32reg.open([:read]) do
      try do
        user =
          read_reg(
            reg,
            ~c"\\hkey_current_user\\software\\microsoft\\windows\\currentversion\\explorer\\user shell folders"
          )

        shell =
          read_reg(
            reg,
            ~c"\\hkey_current_user\\software\\microsoft\\windows\\currentversion\\explorer\\shell folders"
          )

        (user && expand_env(user)) || shell
      after
        :win32reg.close(reg)
      end
    else
      _ -> nil
    end
  catch
    _, _ -> nil
  end

  defp read_reg(reg, key) do
    with :ok <- :win32reg.change_key(reg, key),
         {:ok, value} <- :win32reg.value(reg, ~c"Personal"),
         path when path != "" <- value |> List.to_string() |> String.trim() do
      normalize(path)
    else
      _ -> nil
    end
  end

  # REG_EXPAND_SZ values hold %VARS%; an unknown variable makes the value useless.
  defp expand_env(path) do
    expanded =
      Regex.replace(~r/%([^%]+)%/, path, fn all, var -> System.get_env(var) || all end)

    if String.contains?(expanded, "%"), do: nil, else: normalize(expanded)
  end

  defp normalize(path), do: String.replace(path, "\\", "/")

  @doc "The folder as shown to the user (native separators on Windows)."
  @spec display(String.t()) :: String.t()
  def display(dir) do
    case :os.type() do
      {:win32, _} -> dir |> Path.expand() |> String.replace("/", "\\")
      _ -> Path.expand(dir)
    end
  end

  # --- Listing ----------------------------------------------------------------------

  @doc """
  The `build.list.result` payload for `dir`: `%{folder, builds}`, newest
  first, at most #{@max_builds}. Symbolic links and junctions are not followed.
  """
  @spec list(String.t() | nil) :: %{folder: String.t() | nil, builds: [map()]}
  def list(dir) do
    if is_binary(dir) and File.dir?(dir) do
      {files, _scanned} = walk(dir, [], 0, {[], 0})

      builds =
        files
        |> Enum.sort_by(fn {_segs, mtime} -> mtime end, :desc)
        |> Enum.take(@max_builds)
        |> Enum.map(fn {segs, mtime} -> entry(dir, segs, mtime) end)

      %{folder: display(dir), builds: builds}
    else
      %{folder: nil, builds: []}
    end
  end

  # `rel` = reversed folder segments below `dir`.
  defp walk(_dir, _rel, _depth, {_files, scanned} = acc) when scanned >= @max_scanned, do: acc

  defp walk(dir, rel, depth, acc) do
    case File.ls(Path.join([dir | Enum.reverse(rel)])) do
      {:ok, names} ->
        names
        |> Enum.sort()
        |> Enum.reduce(acc, fn name, {files, scanned} = acc ->
          if scanned >= @max_scanned do
            acc
          else
            acc = {files, scanned + 1}
            path = Path.join([dir | Enum.reverse([name | rel])])

            case File.lstat(path, time: :posix) do
              {:ok, %File.Stat{type: :regular, mtime: mtime}} ->
                if String.downcase(Path.extname(name)) == ".xml" do
                  {files, n} = acc
                  {[{Enum.reverse([name | rel]), mtime} | files], n}
                else
                  acc
                end

              {:ok, %File.Stat{type: :directory}} when depth < @max_depth ->
                walk(dir, [name | rel], depth + 1, acc)

              _ ->
                acc
            end
          end
        end)

      {:error, _} ->
        acc
    end
  end

  defp entry(dir, segs, mtime) do
    file = List.last(segs)
    header = header(Path.join([dir | segs]))

    %{
      id: Enum.join(segs, "/"),
      name: Path.rootname(file),
      folder: segs |> Enum.drop(-1) |> Enum.join("/"),
      modified: mtime |> DateTime.from_unix!() |> DateTime.to_iso8601(),
      class: header[:class],
      ascendancy: header[:ascendancy],
      level: header[:level]
    }
  end

  @doc false
  # The `<Build ...>` attributes from the start of the file, without parsing
  # the whole document. Any problem gives `%{}` (fields null).
  def header(path) do
    with {:ok, io} <- File.open(path, [:read, :binary]),
         data when is_binary(data) <- read_close(io),
         [_, attrs] <- Regex.run(~r/<Build\s([^>]*)>/, data) do
      map =
        for [_, k, v] <- Regex.scan(~r/([A-Za-z_][\w.-]*)\s*=\s*"([^"]*)"/, attrs),
            into: %{},
            do: {k, unescape(v)}

      %{
        class: blank_nil(map["className"]),
        ascendancy:
          if(map["ascendClassName"] in [nil, "", "None"], do: nil, else: map["ascendClassName"]),
        level:
          case Integer.parse(map["level"] || "") do
            {n, ""} -> n
            _ -> nil
          end
      }
    else
      _ -> %{}
    end
  end

  defp read_close(io) do
    IO.binread(io, @header_bytes)
  after
    File.close(io)
  end

  defp blank_nil(""), do: nil
  defp blank_nil(v), do: v

  defp unescape(v) do
    v
    |> String.replace("&quot;", "\"")
    |> String.replace("&apos;", "'")
    |> String.replace("&lt;", "<")
    |> String.replace("&gt;", ">")
    |> String.replace("&amp;", "&")
  end

  # --- Loading ----------------------------------------------------------------------

  @doc """
  Resolves a `build.list` id to a file strictly inside `dir`. Refused (as
  `:build_not_found`): non-strings, absolute paths, drive letters or any
  `:`, backslashes, `.`/`..`/empty segments, NUL bytes, more than
  #{@max_depth} folders, non-`.xml` names, and paths whose folders or file
  are symbolic links / junctions (checked with lstat on every component),
  or anything that isn't a regular file.
  """
  @spec resolve(String.t() | nil, term()) :: {:ok, String.t()} | {:error, :build_not_found}
  def resolve(dir, id) when is_binary(dir) and is_binary(id) and byte_size(id) <= 1024 do
    segs = String.split(id, "/")

    valid? =
      String.valid?(id) and
        not String.contains?(id, ["\\", ":", <<0>>]) and
        length(segs) <= @max_depth + 1 and
        Enum.all?(segs, &(&1 not in ["", ".", ".."] and String.trim(&1, ". ") != "")) and
        String.downcase(Path.extname(id)) == ".xml"

    with true <- valid?,
         true <- File.dir?(dir),
         :ok <- no_links(dir, segs) do
      {:ok, Path.join([dir | segs])}
    else
      _ -> {:error, :build_not_found}
    end
  end

  def resolve(_dir, _id), do: {:error, :build_not_found}

  defp no_links(dir, segs) do
    {folders, [file]} = Enum.split(segs, -1)

    folders_ok =
      folders
      |> Enum.scan(dir, &Path.join(&2, &1))
      |> Enum.all?(&match?({:ok, %File.Stat{type: :directory}}, File.lstat(&1)))

    path = Path.join([dir | folders] ++ [file])

    if folders_ok and match?({:ok, %File.Stat{type: :regular}}, File.lstat(path)),
      do: :ok,
      else: :error
  end

  @doc "Reads a resolved build file (at most #{@max_file_bytes} bytes)."
  @spec read(String.t()) :: {:ok, binary()} | {:error, :build_not_found | :too_large}
  def read(path) do
    case File.stat(path) do
      {:ok, %File.Stat{size: size}} when size > @max_file_bytes ->
        {:error, :too_large}

      {:ok, _} ->
        # Read at most one byte past the cap, in case the file grew meanwhile.
        with {:ok, io} <- File.open(path, [:read, :binary]),
             data when is_binary(data) <- read_n(io, @max_file_bytes + 1) do
          if byte_size(data) > @max_file_bytes, do: {:error, :too_large}, else: {:ok, data}
        else
          _ -> {:error, :build_not_found}
        end

      {:error, _} ->
        {:error, :build_not_found}
    end
  end

  defp read_n(io, n) do
    case IO.binread(io, n) do
      :eof -> ""
      other -> other
    end
  after
    File.close(io)
  end
end
