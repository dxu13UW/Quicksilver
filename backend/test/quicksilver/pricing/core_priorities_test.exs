defmodule Quicksilver.Pricing.CorePrioritiesTest do
  # PC-4 core search priorities: priv/pricing/core_priorities.json is data the
  # owner edits; a missing or invalid file falls back to the built-in
  # defaults with a warning and never crashes.
  use ExUnit.Case, async: false

  import ExUnit.CaptureLog

  alias Quicksilver.Pricing.CorePriorities

  @shipped Path.expand("../../../priv/pricing/core_priorities.json", __DIR__)

  defp write!(dir, name, text) do
    path = Path.join(dir, name)
    File.write!(path, text)
    path
  end

  test "the shipped file loads without warnings and equals the built-in defaults" do
    log = capture_log(fn -> assert CorePriorities.load(@shipped) == CorePriorities.defaults() end)
    refute log =~ "pricing:"
  end

  test "the app path points at the shipped file and get/0 returns its priorities" do
    assert File.exists?(CorePriorities.path())

    assert CorePriorities.get()["Gloves"] == [
             :chaos_res,
             :life,
             :attributes,
             :ele_res,
             :es,
             :attack_speed
           ]
  end

  test "parse: classes from the file replace the default; others keep it; _ keys ignored" do
    json = ~s({"_note": "x", "default": {"_c": [], "Gloves": ["life", "dex"], "Bows": ["edps"]}})
    assert {:ok, p, []} = CorePriorities.parse(json)
    assert p["Gloves"] == [:life, :dex]
    assert p["Bows"] == [:edps]
    assert p["Boots"] == CorePriorities.defaults()["Boots"]
    refute Map.has_key?(p, "_c")
    # A weapon class with its own entry doesn't use "Weapons".
    assert CorePriorities.keys_for(p, "Bows") == [:edps]
    assert CorePriorities.keys_for(p, "Claws") == CorePriorities.defaults()["Weapons"]
    assert CorePriorities.keys_for(p, "Maps") == []
  end

  test "parse: unknown stat keys are dropped with a warning; a non-list entry keeps the default" do
    json = ~s({"default": {"Gloves": ["life", "mana_regen", 5, "life"], "Boots": "life"}})
    assert {:ok, p, warnings} = CorePriorities.parse(json)
    assert p["Gloves"] == [:life]
    assert p["Boots"] == CorePriorities.defaults()["Boots"]
    assert Enum.any?(warnings, &(&1 =~ ~s("mana_regen")))
    assert Enum.any?(warnings, &(&1 =~ "Boots: expected a list"))
  end

  @tag :tmp_dir
  test "load: missing file, invalid JSON, wrong shape → built-in defaults and a warning", ctx do
    cases = [
      Path.join(ctx.tmp_dir, "missing.json"),
      write!(ctx.tmp_dir, "broken.json", "{\"default\": [}"),
      write!(ctx.tmp_dir, "shape.json", ~s({"Gloves": ["life"]})),
      write!(ctx.tmp_dir, "list.json", "[1, 2]")
    ]

    for path <- cases do
      log = capture_log(fn -> assert CorePriorities.load(path) == CorePriorities.defaults() end)
      assert log =~ "built-in core priorities", path
    end
  end

  @tag :tmp_dir
  test "load: warnings for dropped keys are logged, the rest is used", ctx do
    path = write!(ctx.tmp_dir, "p.json", ~s({"default": {"Rings": ["nope", "life"]}}))
    log = capture_log(fn -> assert CorePriorities.load(path)["Rings"] == [:life] end)
    assert log =~ "unknown stat key"
  end
end
