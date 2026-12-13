defmodule Quicksilver.Builds.Xml do
  @moduledoc """
  A small, hardened XML reader for Path of Building documents. Pure.

  Built on OTP's `xmerl_sax_parser` (not `xmerl_scan`), because:

    * the SAX parser reports element and attribute names as strings, while
      `xmerl_scan` turns every name into an atom: a hostile document with many
      distinct names would fill the VM's atom table (atoms are never freed);
    * it can refuse entity declarations (`disallow_entities`) and skip any
      external DTD (`skip_external_dtd`), so no entity is ever expanded
      (no "billion laughs") and no file or URL is ever fetched (no XXE).

  On top of that, any document containing `<!DOCTYPE` or `<!ENTITY` is
  refused before the parser sees it: PoB never writes a DTD, so there is
  nothing to lose. Input over #{8 * 1024 * 1024} bytes is refused too.

  The result is a plain tree: `{name, attrs, children}` with `name` a binary,
  `attrs` a map of binary → binary, and `children` a list of elements and
  text binaries, in document order. Whitespace-only text between elements
  is dropped.
  """

  @max_bytes 8 * 1024 * 1024

  @type element :: {String.t(), %{String.t() => String.t()}, [element() | String.t()]}

  @doc "Largest accepted document in bytes (8 MiB)."
  def max_bytes, do: @max_bytes

  @doc "Parses `xml`. Never raises."
  @spec parse(binary()) :: {:ok, element()} | {:error, :bad_xml | :too_large | :dtd}
  def parse(xml) when is_binary(xml) and byte_size(xml) > @max_bytes, do: {:error, :too_large}

  def parse(xml) when is_binary(xml) do
    if :binary.match(xml, ["<!DOCTYPE", "<!ENTITY", "<!doctype", "<!entity"]) != :nomatch do
      {:error, :dtd}
    else
      sax(xml)
    end
  end

  def parse(_), do: {:error, :bad_xml}

  defp sax(xml) do
    opts = [
      :disallow_entities,
      :skip_external_dtd,
      event_fun: &event/3,
      event_state: [{:root, []}]
    ]

    case :xmerl_sax_parser.stream(xml, opts) do
      # `rest` is what follows the root element: only whitespace is allowed.
      {:ok, [{:root, [root]}], rest} -> if blank?(rest), do: {:ok, root}, else: {:error, :bad_xml}
      _ -> {:error, :bad_xml}
    end
  catch
    _kind, _reason -> {:error, :bad_xml}
  end

  defp blank?(rest) when is_binary(rest), do: String.trim(rest) == ""
  defp blank?(rest) when is_list(rest), do: rest |> IO.iodata_to_binary() |> blank?()
  defp blank?(_), do: false

  # The state is a stack of open elements: [{name, attrs, reversed children} | parents].
  defp event({:startElement, _uri, _local, {prefix, local}, attrs}, _loc, stack) do
    [{qname(prefix, local), attributes(attrs), []} | stack]
  end

  defp event({:endElement, _uri, _local, _qname}, _loc, [{name, attrs, kids}, parent | rest]) do
    [add(parent, {name, attrs, Enum.reverse(kids)}) | rest]
  end

  defp event({:characters, chars}, _loc, [top | rest]) do
    text = :unicode.characters_to_binary(chars)

    if String.trim(text) == "" and not text_parent?(top),
      do: [top | rest],
      else: [add(top, text) | rest]
  end

  defp event({:ignorableWhitespace, _}, _loc, stack), do: stack
  defp event(_event, _loc, stack), do: stack

  # Text directly under the root marker can't happen in valid XML; keep it
  # simple: whitespace is only kept inside elements that already hold text.
  defp text_parent?({:root, _}), do: false
  defp text_parent?({_name, _attrs, kids}), do: Enum.any?(kids, &is_binary/1)

  defp add({:root, kids}, child), do: {:root, [child | kids]}

  # Merge adjacent text chunks (the parser may split long text).
  defp add({name, attrs, [prev | kids]}, text) when is_binary(text) and is_binary(prev),
    do: {name, attrs, [prev <> text | kids]}

  defp add({name, attrs, kids}, child), do: {name, attrs, [child | kids]}

  defp qname([], local), do: :unicode.characters_to_binary(local)
  defp qname(prefix, local), do: :unicode.characters_to_binary([prefix, ?:, local])

  defp attributes(attrs) do
    Map.new(attrs, fn {_uri, _prefix, name, value} ->
      {:unicode.characters_to_binary(name), :unicode.characters_to_binary(value)}
    end)
  end

  # --- Tree helpers -----------------------------------------------------------------

  @doc "Child elements of `element` named `name`, in order."
  @spec children(element(), String.t()) :: [element()]
  def children({_n, _a, kids}, name), do: for({^name, _, _} = e <- kids, do: e)

  @doc "The first child element named `name`, or nil."
  @spec child(element(), String.t()) :: element() | nil
  def child(element, name), do: element |> children(name) |> List.first()

  @doc "All text directly inside `element`, joined."
  @spec text(element()) :: String.t()
  def text({_n, _a, kids}), do: kids |> Enum.filter(&is_binary/1) |> Enum.join()

  @doc "Attribute `key` of `element`, or nil."
  @spec attr(element() | nil, String.t()) :: String.t() | nil
  def attr(nil, _key), do: nil
  def attr({_n, attrs, _kids}, key), do: Map.get(attrs, key)
end
