defmodule Quicksilver.Builds.CodeTest do
  use ExUnit.Case, async: true

  alias Quicksilver.Builds.Code

  @xml ~s(<?xml version="1.0"?><PathOfBuilding><Build level="1"/></PathOfBuilding>)

  test "round trip: encode is zlib + URL-safe base64, decode gives the XML back" do
    code = Code.encode(@xml)
    refute code =~ ~r/[+\/]/
    assert {:ok, @xml} = Code.decode(code)
    assert :zlib.uncompress(Base.url_decode64!(code)) == @xml
  end

  test "tolerates whitespace, missing padding and the standard alphabet" do
    # Pick XML whose code has padding and both URL-safe characters' cousins.
    code = Code.encode(@xml <> String.duplicate("\xFF\xFE?>", 40))
    unpadded = String.trim_trailing(code, "=")
    chunked = unpadded |> String.graphemes() |> Enum.chunk_every(20) |> Enum.join("\r\n  ")
    standard = code |> String.replace("-", "+") |> String.replace("_", "/")

    for c <- [unpadded, "  " <> chunked <> "\n", standard] do
      assert {:ok, xml} = Code.decode(c)
      assert String.starts_with?(xml, "<?xml")
    end
  end

  test "bad base64, empty and non-zlib data are refused" do
    assert {:error, :bad_base64} = Code.decode("")
    assert {:error, :bad_base64} = Code.decode("   ")
    assert {:error, :bad_base64} = Code.decode("not*base64!")
    assert {:error, :bad_base64} = Code.decode("A")
    assert {:error, :bad_base64} = Code.decode(nil)
    assert {:error, :bad_zlib} = Code.decode(Base.url_encode64("plain text, not zlib"))
    # gzip is not what PoB writes
    assert {:error, :bad_zlib} = Code.decode(Base.url_encode64(:zlib.gzip(@xml)))
  end

  test "truncated zlib is refused" do
    data = :zlib.compress(String.duplicate(@xml, 50))
    cut = binary_part(data, 0, div(byte_size(data), 2))
    assert {:error, :bad_zlib} = Code.decode(Base.url_encode64(cut))
  end

  test "a code over 512 KiB is refused before decoding" do
    assert {:error, :too_large} = Code.decode(String.duplicate("A", 512 * 1024 + 4))
  end

  test "zlib bomb: inflating stops at the cap" do
    # 64 MiB of zeros compresses to ~64 KB.
    z = :zlib.open()
    :ok = :zlib.deflateInit(z, 9)
    chunk = :binary.copy(<<0>>, 1024 * 1024)
    body = for _ <- 1..63, do: :zlib.deflate(z, chunk)
    last = :zlib.deflate(z, chunk, :finish)
    :zlib.deflateEnd(z)
    :zlib.close(z)
    bomb = IO.iodata_to_binary([body, last])
    assert byte_size(bomb) < 512 * 1024

    task =
      Task.async(fn ->
        # Including shared binaries: the capped inflate must stay far below 64 MiB.
        Process.flag(:max_heap_size, %{
          size: div(48 * 1024 * 1024, 8),
          kill: true,
          error_logger: false,
          include_shared_binaries: true
        })

        Code.decode(Base.url_encode64(bomb))
      end)

    assert {:error, :too_large} = Task.await(task, 5_000)
    # And with a small cap.
    assert {:error, :too_large} = Code.inflate_capped(bomb, 1024)
  end
end
