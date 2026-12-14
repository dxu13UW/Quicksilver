defmodule Quicksilver.Integrations.Config do
  @moduledoc """
  Settings for the integrations subtree.

  Read from `config :quicksilver, Quicksilver.Integrations, [...]`, over these
  defaults:

  | key | default | meaning |
  |---|---|---|
  | `:http_adapter` | `HTTP.MintAdapter` (`HTTP.Disabled` in the test env) | transport, see `Quicksilver.Integrations.HTTP` |
  | `:auto_refresh` | `true` (`false` in the test env) | fetch at startup and on the refresh schedule |
  | `:icons_dir` | `nil` = `%LOCALAPPDATA%\\Quicksilver\\icons` (`:filename.basedir(:user_data, "Quicksilver")` + `icons`; a folder under the system temp dir in the test env) | currency icon cache, see `Quicksilver.Integrations.Icons`; `QUICKSILVER_ICONS_DIR` overrides it (dev smoke runs) |
  | `:tree_dir` | `nil` = `%LOCALAPPDATA%\\Quicksilver\\tree` (test env: under the system temp dir) | passive tree data (`data.json`), see `Quicksilver.Integrations.PassiveTree`; `QUICKSILVER_TREE_DIR` overrides it |
  | `:updates_dir` | `nil` = `%LOCALAPPDATA%\\Quicksilver\\updates` (test env: under the system temp dir) | downloaded update installers, see `Quicksilver.Integrations.Updates`; `QUICKSILVER_UPDATES_DIR` overrides it |
  | `:update_downloader` | `HTTP.Curl` (`HTTP.Download.Mint` in the test env) | how update installers are downloaded, see `Quicksilver.Integrations.HTTP.Download` |
  | `:poe_ninja_types` | 28 eager types + `BaseType` on demand (`@defaults` below) | poe.ninja overviews for the current league: `{kind, type}` (kept fresh from the start) or `{kind, type, :on_demand}` (fetched on first use, then kept fresh while used). `Currency` must be in the list: it feeds `rates.update`. |

  TTLs are documented in DATA_SOURCES.md "Caching policy" and set in
  `Quicksilver.Integrations.Leagues` / `Quicksilver.Integrations.PoeNinja`
  (each takes them as start options too).

  **Test env.** The defaults differ in the test env (decided at compile time,
  because `config/` belongs to the backend lane) so that `mix test` can never
  reach the network and the application's own integrations processes stay
  `idle`. Tests start private instances with a fixture adapter.

  **`QUICKSILVER_OFFLINE=1`** (dev/test only) forces `HTTP.Disabled` and
  `auto_refresh: false` in any env, e.g. for end-to-end tests that boot
  `mix run`.
  """

  alias Quicksilver.Integrations.HTTP

  @test_env Mix.env() == :test

  @defaults [
    http_adapter: if(@test_env, do: HTTP.Disabled, else: HTTP.MintAdapter),
    auto_refresh: not @test_env,
    icons_dir: nil,
    tree_dir: nil,
    updates_dir: nil,
    update_downloader: if(@test_env, do: HTTP.Download.Mint, else: HTTP.Curl),
    poe_ninja_types: [
      # Exchange overview (verified 2026-11-23; DATA_SOURCES.md "poe.ninja").
      {:exchange, "Currency"},
      {:exchange, "Fragment"},
      {:exchange, "DivinationCard"},
      {:exchange, "Essence"},
      {:exchange, "Fossil"},
      {:exchange, "Resonator"},
      {:exchange, "Oil"},
      {:exchange, "DeliriumOrb"},
      {:exchange, "Omen"},
      {:exchange, "Tattoo"},
      {:exchange, "Artifact"},
      {:exchange, "Runegraft"},
      {:exchange, "AllflameEmber"},
      # No "Scarab": scarabs were removed from the game in 3.30 (and poe.ninja's
      # Scarab overview was already empty on 2026-11-23), so it isn't requested.
      # Stash item overview.
      {:stash, "UniqueWeapon"},
      {:stash, "UniqueArmour"},
      {:stash, "UniqueAccessory"},
      {:stash, "UniqueFlask"},
      {:stash, "UniqueJewel"},
      {:stash, "UniqueMap"},
      {:stash, "UniqueRelic"},
      {:stash, "UniqueTincture"},
      {:stash, "SkillGem"},
      {:stash, "ClusterJewel"},
      {:stash, "Map"},
      {:stash, "BlightedMap"},
      {:stash, "BlightRavagedMap"},
      {:stash, "Invitation"},
      # ~1 MB gzip / 8.7 MB JSON and rarely needed: only while in use.
      {:stash, "BaseType", :on_demand}
    ]
  ]

  @doc "All settings, merged and with the offline override applied."
  @spec all() :: keyword()
  def all do
    config =
      Keyword.merge(@defaults, Application.get_env(:quicksilver, Quicksilver.Integrations, []))

    if offline?(),
      do: Keyword.merge(config, http_adapter: HTTP.Disabled, auto_refresh: false),
      else: config
  end

  @doc "One setting."
  @spec get(atom()) :: term()
  def get(key), do: Keyword.fetch!(all(), key)

  @doc "The configured HTTP adapter."
  @spec http_adapter() :: HTTP.adapter()
  def http_adapter, do: get(:http_adapter)

  @doc """
  The currency icon cache directory: `QUICKSILVER_ICONS_DIR` if set, else the
  `:icons_dir` setting, else `%LOCALAPPDATA%\\Quicksilver\\icons` on Windows
  (`:filename.basedir(:user_data, "Quicksilver")`, verified to resolve to
  `C:/Users/<user>/AppData/Local/Quicksilver`). In the test env the default is
  under the system temp dir, so tests never read or write the real cache.
  """
  @spec icons_dir() :: Path.t()
  def icons_dir do
    case System.get_env("QUICKSILVER_ICONS_DIR") do
      dir when is_binary(dir) and dir != "" -> dir
      _ -> get(:icons_dir) || default_icons_dir()
    end
  end

  if @test_env do
    defp default_icons_dir,
      do: Path.join([System.tmp_dir!(), "quicksilver-test", "icons"])
  else
    defp default_icons_dir,
      do: Path.join(:filename.basedir(:user_data, "Quicksilver"), "icons")
  end

  @doc """
  The passive tree data directory (`data.json` lives there):
  `QUICKSILVER_TREE_DIR` if set, else the `:tree_dir` setting, else
  `%LOCALAPPDATA%\\Quicksilver\\tree` on Windows. In the test env the default is
  under the system temp dir.
  """
  @spec tree_dir() :: Path.t()
  def tree_dir do
    case System.get_env("QUICKSILVER_TREE_DIR") do
      dir when is_binary(dir) and dir != "" -> dir
      _ -> get(:tree_dir) || default_dir("tree")
    end
  end

  @doc """
  Where update installers are downloaded: `QUICKSILVER_UPDATES_DIR` if set,
  else the `:updates_dir` setting, else `%LOCALAPPDATA%\\Quicksilver\\updates`
  on Windows (PROTOCOL "Updates"). In the test env the default is under the
  system temp dir.
  """
  @spec updates_dir() :: Path.t()
  def updates_dir do
    case System.get_env("QUICKSILVER_UPDATES_DIR") do
      dir when is_binary(dir) and dir != "" -> dir
      _ -> get(:updates_dir) || default_dir("updates")
    end
  end

  if @test_env do
    defp default_dir(name), do: Path.join([System.tmp_dir!(), "quicksilver-test", name])
  else
    defp default_dir(name), do: Path.join(:filename.basedir(:user_data, "Quicksilver"), name)
  end

  @doc "True when `QUICKSILVER_OFFLINE` is `1` or `true`."
  @spec offline?() :: boolean()
  def offline?, do: System.get_env("QUICKSILVER_OFFLINE") in ["1", "true"]
end
