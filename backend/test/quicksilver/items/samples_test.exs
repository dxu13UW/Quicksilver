defmodule Quicksilver.Items.SamplesTest do
  # PC-2 acceptance: "100% of the fixtures in shared/samples/ parse to the
  # expected result". Every shared/samples/*.txt (REAL Ctrl+C texts) gets a
  # test; expected values live in test/fixtures/items/samples_expected.exs.
  # While the folder is empty only the bookkeeping test runs.
  use ExUnit.Case, async: true

  # QUICKSILVER_SAMPLES_DIR points the test at another folder (to try the
  # mechanism, or a private collection) without touching shared/samples/.
  @samples_dir System.get_env(
                 "QUICKSILVER_SAMPLES_DIR",
                 Path.expand("../../../../shared/samples", __DIR__)
               )
  @expected_file Path.expand("../../fixtures/items/samples_expected.exs", __DIR__)
  @external_resource @expected_file
  @samples @samples_dir |> Path.join("*.txt") |> Path.wildcard() |> Enum.sort()
  @expected @expected_file |> Code.eval_file() |> elem(0)

  test "every expectation names an existing sample" do
    names = Enum.map(@samples, &Path.basename/1)
    assert is_map(@expected)
    assert Map.keys(@expected) -- names == []
  end

  # QA m7: a new sample must come with its expected values.
  test "every sample has an expectation" do
    names = Enum.map(@samples, &Path.basename/1)

    assert names -- Map.keys(@expected) == [],
           "add these to test/fixtures/items/samples_expected.exs"
  end

  for path <- @samples do
    name = Path.basename(path)

    @tag sample: name
    test "PC-2 sample #{name}" do
      path = unquote(path)
      expected = Map.fetch!(@expected, unquote(name))
      result = Quicksilver.Items.Parser.parse(File.read!(path))

      case expected do
        :not_an_item ->
          assert result == {:error, :not_an_item}

        %{} ->
          assert {:ok, %Quicksilver.Items.Item{} = item} = result
          check(item, expected)
      end
    end
  end

  # Public only so the module compiles without warnings while there are no samples.
  @doc false
  def check(item, expected) do
    for {key, want} <- expected do
      case key do
        :mods_include ->
          have = Enum.map(item.mods, &{&1.kind, &1.text})
          for pair <- want, do: assert(pair in have, "missing mod #{inspect(pair)}")

        _ ->
          assert subset?(want, Map.fetch!(item, key)),
                 "#{key}: expected #{inspect(want)}, got #{inspect(Map.fetch!(item, key))}"
      end
    end
  end

  @doc false
  def subset?(%{} = want, %{} = have) when not is_struct(want),
    do: Enum.all?(want, fn {k, v} -> Map.has_key?(have, k) and subset?(v, Map.get(have, k)) end)

  def subset?(want, have), do: want == have
end
