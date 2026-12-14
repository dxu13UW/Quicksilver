defmodule Quicksilver.Builds.XmlTest do
  use ExUnit.Case, async: false

  alias Quicksilver.Builds.Xml

  test "parses elements, attributes, text and predefined / numeric entities" do
    xml =
      ~s(<?xml version="1.0" encoding="UTF-8"?>\n<A x="1 &amp; 2"><B y="&lt;b&gt;"/>\n  <C>t &amp; u &#65;&#x42; ü</C><!-- c --></A>)

    assert {:ok, {"A", %{"x" => "1 & 2"}, [b, c]}} = Xml.parse(xml)
    assert b == {"B", %{"y" => "<b>"}, []}
    assert Xml.text(c) == "t & u AB ü"
    assert Xml.attr(Xml.child({"A", %{}, [b, c]}, "B"), "y") == "<b>"
  end

  test "malformed documents are errors, never exceptions" do
    for bad <- ["", "<A>", "<A></B>", "not xml", "<A x=1/>", <<0xFF, 0xFE, 0>>, "<A/><B/>"] do
      assert {:error, _} = Xml.parse(bad), "expected an error for #{inspect(bad)}"
    end

    assert {:error, :bad_xml} = Xml.parse(nil)
  end

  test "billion laughs (entity bomb) is refused" do
    lol =
      ~s(<?xml version="1.0"?>\n<!DOCTYPE lolz [\n <!ENTITY lol "lol">\n) <>
        Enum.map_join(1..9, "\n", fn i ->
          prev = if i == 1, do: "lol", else: "lol#{i - 1}"
          ~s( <!ENTITY lol#{i} ") <> String.duplicate("&#{prev};", 10) <> ~s(">)
        end) <> "\n]>\n<lolz>&lol9;</lolz>"

    assert {:error, :dtd} = Xml.parse(lol)
  end

  test "external entities (XXE) are refused and nothing is read", %{} do
    path = Path.join(System.tmp_dir!(), "qs_xxe_#{System.unique_integer([:positive])}.txt")
    File.write!(path, "SECRET")
    on_exit(fn -> File.rm(path) end)

    xxe =
      ~s(<?xml version="1.0"?><!DOCTYPE r [<!ENTITY x SYSTEM "file:///#{path}">]><r>&x;</r>)

    assert {:error, :dtd} = Xml.parse(xxe)
    assert {:error, :dtd} = Xml.parse(~s(<!DOCTYPE r SYSTEM "#{path}"><r/>))
  end

  test "the parser itself refuses entity declarations (defence in depth)" do
    # Bypass the DOCTYPE pre-check to show the SAX options alone hold.
    xml = ~s(<!DOCTYPE r [<!ENTITY a "b">]><r>&a;</r>)

    result = :xmerl_sax_parser.stream(xml, [:disallow_entities, :skip_external_dtd])
    refute match?({:ok, _, _}, result)
  end

  # Other async tests load modules meanwhile, so allow some slack: 10,000
  # distinct names would add 10,000 atoms with xmerl_scan.
  test "element names don't create atoms" do
    names = Enum.map_join(1..5000, fn i -> "<qs_never_atom_#{i}_x a#{i}=\"1\"/>" end)
    xml = "<root>" <> names <> "</root>"
    before = :erlang.system_info(:atom_count)
    assert {:ok, {"root", _, kids}} = Xml.parse(xml)
    assert length(kids) == 5000
    assert :erlang.system_info(:atom_count) - before < 1000
  end

  test "documents over 8 MiB are refused" do
    big = "<a>" <> String.duplicate("x", 8 * 1024 * 1024) <> "</a>"
    assert {:error, :too_large} = Xml.parse(big)
  end
end
