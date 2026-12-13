defmodule Quicksilver.Builds.Code do
  @moduledoc """
  Path of Building export codes ↔ build XML. Pure.

  A PoB export code is the build XML, zlib-compressed (RFC 1950, as PoB's
  `Deflate` writes it) and base64-encoded with the URL-safe alphabet (`-`
  and `_` instead of `+` and `/`).

  Decoding is lenient about the transport (whitespace anywhere, missing `=`
  padding, the standard `+`/`/` alphabet) and strict about size: the code may
  be at most #{512 * 1024} bytes (PROTOCOL `build.load`), and inflating stops
  as soon as the output passes #{8 * 1024 * 1024} bytes, so a zlib bomb costs
  at most that much memory plus one chunk.
  """

  @max_code_bytes 512 * 1024
  @max_xml_bytes 8 * 1024 * 1024

  @doc "Largest accepted code in bytes, after trimming (512 KiB)."
  def max_code_bytes, do: @max_code_bytes

  @doc "Largest inflated XML in bytes (8 MiB)."
  def max_xml_bytes, do: @max_xml_bytes

  @doc """
  Decodes an export code to the build XML (not yet parsed).

  Errors: `:too_large` (code or inflated XML over its cap), `:bad_base64`,
  `:bad_zlib`.
  """
  @spec decode(binary(), non_neg_integer()) ::
          {:ok, binary()} | {:error, :too_large | :bad_base64 | :bad_zlib}
  def decode(code, max_xml \\ @max_xml_bytes)

  def decode(code, max_xml) when is_binary(code) do
    code = String.trim(code)

    cond do
      byte_size(code) > @max_code_bytes -> {:error, :too_large}
      code == "" -> {:error, :bad_base64}
      true -> with {:ok, data} <- base64(code), do: inflate_capped(data, max_xml)
    end
  end

  def decode(_code, _max_xml), do: {:error, :bad_base64}

  @doc "Encodes build XML as a PoB export code (zlib + URL-safe base64, padded like PoB)."
  @spec encode(binary()) :: String.t()
  def encode(xml) when is_binary(xml), do: xml |> :zlib.compress() |> Base.url_encode64()

  defp base64(code) do
    cleaned =
      code
      |> String.replace(~r/\s+/, "")
      |> String.trim_trailing("=")
      |> String.replace("+", "-")
      |> String.replace("/", "_")

    case Base.url_decode64(cleaned, padding: false) do
      {:ok, data} when data != "" -> {:ok, data}
      _ -> {:error, :bad_base64}
    end
  end

  @doc false
  # zlib inflate in bounded chunks (`:zlib.safeInflate/2`), like
  # `Quicksilver.Integrations.HTTP.gunzip_capped/2` but for zlib (window bits
  # 15) and with our own errors. `inflateEnd/1` raises for a truncated stream.
  @spec inflate_capped(binary(), non_neg_integer()) ::
          {:ok, binary()} | {:error, :too_large | :bad_zlib}
  def inflate_capped(data, max) do
    z = :zlib.open()

    try do
      :ok = :zlib.inflateInit(z, 15)
      loop(z, :zlib.safeInflate(z, data), [], 0, max)
    catch
      _kind, _reason -> {:error, :bad_zlib}
    after
      :zlib.close(z)
    end
  end

  defp loop(z, {tag, out}, acc, size, max) do
    size = size + IO.iodata_length(out)

    cond do
      size > max ->
        {:error, :too_large}

      tag == :continue ->
        loop(z, :zlib.safeInflate(z, []), [acc | out], size, max)

      tag == :finished ->
        :ok = :zlib.inflateEnd(z)
        {:ok, IO.iodata_to_binary([acc | out])}
    end
  end
end
