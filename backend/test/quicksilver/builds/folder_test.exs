defmodule Quicksilver.Builds.FolderTest do
  use ExUnit.Case, async: true
  @moduletag :tmp_dir

  alias Quicksilver.Builds.Folder

  defp write!(dir, rel, content, mtime) do
    path = Path.join(dir, rel)
    File.mkdir_p!(Path.dirname(path))
    File.write!(path, content)
    File.touch!(path, mtime)
    path
  end

  defp header(attrs),
    do: ~s(<?xml version="1.0"?>\n<PathOfBuilding>\n\t<Build #{attrs}>\n</Build></PathOfBuilding>)

  test "lists .xml builds newest first with their Build attributes", %{tmp_dir: dir} do
    write!(
      dir,
      "old.xml",
      header(~s(level="10" className="Duelist" ascendClassName="None")),
      1_700_000_000
    )

    write!(
      dir,
      "LEAGUE/hexblast.xml",
      header(~s(className="Shadow" level="94" ascendClassName="Trickster")),
      1_800_000_000
    )

    write!(dir, "a/b/c/deep.XML", header(~s(level="1")), 1_750_000_000)
    write!(dir, "a/b/c/d/too_deep.xml", header(~s(level="1")), 1_760_000_000)
    write!(dir, "notes.txt", "x", 1_790_000_000)
    write!(dir, "broken.xml", "garbage", 1_600_000_000)

    assert %{folder: folder, builds: builds} = Folder.list(dir)
    assert folder == Folder.display(dir)

    assert Enum.map(builds, & &1.id) == [
             "LEAGUE/hexblast.xml",
             "a/b/c/deep.XML",
             "old.xml",
             "broken.xml"
           ]

    assert hd(builds) == %{
             id: "LEAGUE/hexblast.xml",
             name: "hexblast",
             folder: "LEAGUE",
             modified: "2027-01-15T08:00:00Z",
             class: "Shadow",
             ascendancy: "Trickster",
             level: 94
           }

    assert %{name: "old", folder: "", class: "Duelist", ascendancy: nil, level: 10} =
             Enum.find(builds, &(&1.id == "old.xml"))

    assert %{class: nil, ascendancy: nil, level: nil} =
             Enum.find(builds, &(&1.id == "broken.xml"))
  end

  test "a missing folder gives folder null and no builds", %{tmp_dir: dir} do
    assert Folder.list(Path.join(dir, "nope")) == %{folder: nil, builds: []}
    assert Folder.list(nil) == %{folder: nil, builds: []}
  end

  test "at most 500 builds, the newest", %{tmp_dir: dir} do
    for i <- 1..505, do: write!(dir, "b#{i}.xml", "", 1_700_000_000 + i)
    builds = Folder.list(dir).builds
    assert length(builds) == 500
    assert hd(builds).id == "b505.xml"
    refute Enum.any?(builds, &(&1.id in ["b1.xml", "b5.xml"]))
  end

  test "resolve accepts ids inside the folder only", %{tmp_dir: dir} do
    write!(dir, "LEAGUE/hexblast.xml", "x", 1_800_000_000)
    write!(dir, "top.xml", "x", 1_800_000_000)
    File.write!(Path.join(Path.dirname(dir), "outside.xml"), "secret")

    assert {:ok, path} = Folder.resolve(dir, "LEAGUE/hexblast.xml")
    assert path == Path.join([dir, "LEAGUE", "hexblast.xml"])
    assert {:ok, _} = Folder.resolve(dir, "top.xml")

    hostile = [
      "../outside.xml",
      "LEAGUE/../top.xml",
      "LEAGUE/../../outside.xml",
      "./top.xml",
      "/top.xml",
      Path.join(dir, "top.xml"),
      "C:/Windows/win.ini",
      "C:top.xml",
      "\\\\server\\share\\x.xml",
      "LEAGUE\\hexblast.xml",
      "..\\outside.xml",
      "top.xml:stream",
      "top.xml\0.xml",
      "LEAGUE//hexblast.xml",
      "LEAGUE",
      "missing.xml",
      "notes.txt",
      "",
      "a/b/c/d/e.xml",
      "....xml/..",
      String.duplicate("a/", 600) <> "x.xml"
    ]

    for id <- hostile do
      assert {:error, :build_not_found} = Folder.resolve(dir, id), "accepted #{inspect(id)}"
    end

    assert {:error, :build_not_found} = Folder.resolve(dir, nil)
    assert {:error, :build_not_found} = Folder.resolve(dir, 42)
    assert {:error, :build_not_found} = Folder.resolve(nil, "top.xml")
  end

  test "links (symlinks / junctions) out of the folder are refused", %{tmp_dir: tmp} do
    dir = Path.join(tmp, "Builds")
    outside = Path.join(tmp, "outside")
    write!(outside, "secret.xml", header(~s(level="1")), 1_800_000_000)
    File.mkdir_p!(dir)

    linked? =
      case :os.type() do
        {:win32, _} ->
          # A junction needs no privileges on Windows.
          {_, code} =
            System.cmd("cmd", ["/c", "mklink", "/J", win(Path.join(dir, "link")), win(outside)],
              stderr_to_stdout: true
            )

          code == 0

        _ ->
          File.ln_s(outside, Path.join(dir, "link")) == :ok
      end

    # Junctions need no privileges, so on Windows this must really run.
    if match?({:win32, _}, :os.type()), do: assert(linked?)

    if linked? do
      assert File.exists?(Path.join([dir, "link", "secret.xml"]))
      assert {:error, :build_not_found} = Folder.resolve(dir, "link/secret.xml")
      assert Folder.list(dir).builds == []
    end
  end

  defp win(path), do: String.replace(path, "/", "\\")

  test "read refuses files over 8 MiB", %{tmp_dir: dir} do
    path = Path.join(dir, "big.xml")
    File.write!(path, :binary.copy("x", 8 * 1024 * 1024 + 1))
    assert {:error, :too_large} = Folder.read(path)
    File.write!(path, "<a/>")
    assert {:ok, "<a/>"} = Folder.read(path)
    assert {:error, :build_not_found} = Folder.read(Path.join(dir, "gone.xml"))
  end

  test "default folder: app env override, else Documents\\Path of Building\\Builds" do
    docs = Folder.documents_dir()
    assert is_binary(docs)

    # async-safe: read without changing app env when it's unset
    case Application.get_env(:quicksilver, :pob_builds_dir) do
      nil -> assert Folder.default_dir() == Path.join([docs, "Path of Building", "Builds"])
      dir -> assert Folder.default_dir() == dir
    end
  end
end
