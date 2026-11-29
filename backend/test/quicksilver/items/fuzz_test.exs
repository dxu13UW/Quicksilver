defmodule Quicksilver.Items.FuzzTest do
  # PC-7: arbitrary clipboard text must give {:ok, _} or {:error, :not_an_item}
  # and never raise. Property-style without a dependency: seeded random inputs,
  # so a failure prints the seed and reproduces with `mix test --seed N`.
  #
  # Calls Parser.parse_strict/1 (no rescue) so a crash is a test failure rather
  # than being swallowed by parse/1's safety net.
  use ExUnit.Case, async: true

  alias Quicksilver.Items.{Item, Parser}

  @fixtures Path.wildcard(Path.expand("../../fixtures/items/synthetic_*.txt", __DIR__))
  @runs 1_500

  @alphabet String.graphemes(
              "abcXYZ019 :+-%()/,.~{}\n\r\t-—é漢🙂" <>
                "--------\nRarity: Item Class: Sockets: Item Level: Note: (implicit)"
            )

  @tokens [
    "--------",
    "Item Class: Rings",
    "Rarity: Rare",
    "Rarity: Gem",
    "Rarity: Unique",
    "Rarity: Currency",
    "Sockets: R-G-B B",
    "Sockets: ",
    "Sockets: ---",
    "Item Level: ",
    "Item Level: 99999999999999999999",
    "Stack Size: /",
    "Stack Size: 1/0",
    "Quality (: +",
    "Level: (Max)",
    "Map Tier: x",
    "Note: ~price",
    "Note: ~b/o 1/0 chaos",
    "Requirements:",
    "Requires Level , Str",
    "Corrupted",
    "Shaper Item",
    "Unidentified",
    "{ Prefix Modifier }",
    "{",
    "}",
    "(implicit)",
    " (crafted)",
    "Adds 8 Passive Skills (enchant)",
    "Large Cluster Jewel",
    "Blighted ",
    "Anomalous ",
    "",
    " ",
    "\r\n"
  ]

  setup do
    :rand.seed(:exsss, {ExUnit.configuration()[:seed] || 0, 1, 2})
    :ok
  end

  defp assert_safe(text) do
    case Parser.parse_strict(text) do
      {:ok, %Item{} = item} ->
        # The summary must also be safe and JSON-encodable.
        assert is_binary(Jason.encode!(Item.summary(item)))

      {:error, :not_an_item} ->
        :ok

      other ->
        flunk("unexpected result #{inspect(other)} for #{inspect(text)}")
    end
  rescue
    e in ExUnit.AssertionError ->
      reraise e, __STACKTRACE__

    e ->
      flunk("parser raised #{Exception.format(:error, e)} for input #{inspect(text)}")
  end

  test "random bytes" do
    for _ <- 1..@runs do
      assert_safe(:crypto.strong_rand_bytes(:rand.uniform(300)))
    end
  end

  test "random strings from an item-ish alphabet" do
    for _ <- 1..@runs do
      text = for _ <- 1..:rand.uniform(400), into: "", do: Enum.random(@alphabet)
      assert_safe(text)
    end
  end

  test "random token soup behind a valid header" do
    for _ <- 1..@runs do
      body = Enum.map_join(1..:rand.uniform(40), "\n", fn _ -> Enum.random(@tokens) end)

      assert_safe(
        "Item Class: #{Enum.random(~w(Rings Maps Jewels))}\nRarity: Rare\nA\nB\n" <> body
      )

      assert_safe("Rarity: " <> body)
    end
  end

  test "mutated synthetic fixtures (line drops, swaps, insertions, truncation)" do
    texts = Enum.map(@fixtures, &File.read!/1)
    assert texts != []

    for _ <- 1..@runs do
      lines = texts |> Enum.random() |> String.split("\n")
      assert_safe(lines |> mutate(:rand.uniform(6)) |> Enum.join(Enum.random(["\n", "\r\n"])))
    end
  end

  defp mutate(lines, 0), do: lines

  defp mutate(lines, n) do
    i = :rand.uniform(length(lines) + 1) - 1

    lines =
      case :rand.uniform(5) do
        1 -> List.delete_at(lines, i)
        2 -> List.insert_at(lines, i, Enum.random(@tokens))
        3 -> Enum.shuffle(lines)
        4 -> Enum.take(lines, i)
        5 -> List.update_at(lines, i, &String.slice(&1, 0, :rand.uniform(10)))
      end

    mutate(lines, n - 1)
  end
end
