defmodule Quicksilver.Integrations do
  @moduledoc """
  Public API of the data sources (integrations lane), for the gateway's
  Dashboard routes (PROTOCOL.md "Dashboard"). Everything here talks to the
  processes under `Quicksilver.Integrations.Supervisor`; nothing blocks on the
  network unless no data is cached yet.

  ## Leagues (`leagues.list`, `league.set`)

      {:ok, [%{id: "Covens", text: "Covens"}, ...]} = Integrations.list_leagues()
      "Covens" = Integrations.current_league()          # or nil
      :ok = Integrations.set_league("Standard")
      {:error, :unknown_league} = Integrations.set_league("Foo")

  ## Rates (`rates.subscribe`, `rates.update`)

      {:ok, rates} = Integrations.rates()
      # rates = %{league:, source: "poe_ninja", fetched_at: DateTime, stale:,
      #           divine_chaos:, rates: [%{id:, name:, chaos:, divine:, change_7d:, volume_chaos:}]}

  On a cold start `rates/1` waits (up to `:timeout`, default 15 s) for a
  league to be chosen and its rates fetched; `:no_league` means the timeout
  passed with no league at all. `current_league/0` never blocks.

  The map has exactly the `rates.update` payload fields; only `fetched_at` is a
  `DateTime` (format it with `Quicksilver.Time.iso8601_ms/1`).

  ## poe.ninja prices (`price.request`, B4; ADR-004, PC-3)

      {:ok, p} = Integrations.item_prices("UniqueAccessory", name: "Headhunter")
      # p = %{league:, type:, kind: :exchange | :stash, source: "poe_ninja",
      #       fetched_at: DateTime, stale:, divine_chaos: float | nil, items: [line]}
      [%{type: "Currency", kind: :exchange, refresh: :eager}, ...] =
        Integrations.poe_ninja_types()

  Options: `:league` (default current), `:name` / `:base_type` (exact-match
  filters; use them, `SkillGem` has ~7,400 lines and `BaseType` ~18,700),
  `:timeout` (default 5 000 ms; only used while nothing is cached yet for the
  current league, e.g. right after start or on the first `BaseType` check;
  `0` = never wait). Errors: `:not_tracked`, `:no_league`,
  `:league_not_covered`, `:unavailable` (map to `upstream_unavailable`).
  `divine_chaos` is the league's Currency rate (the one in `rates.update`);
  compute `divine = chaos / divine_chaos` with it (PROTOCOL `price`).
  `stale: true` = refresh failed, cached data served (PROTOCOL `stale`).

  **Stash lines** (uniques, gems, maps, clusters, bases; DATA_SOURCES.md):

  | field | meaning |
  |---|---|
  | `name` | Uniques: unique name (mutated ones start with `"Foulborn "`). Gems: gem name (transfigured `"Arc of Oscillating"`; Vaal transfigured `"Vaal Ice Shot (Ice Shot of Penetration)"` with `base_type: "Vaal Ice Shot"`). Maps: `"Map (Tier 16)"`, `"Blighted Map (Tier 5)"`, `"Baran Vaal Temple Map"`. Clusters: the enchant text (`"Minions deal 10% increased Damage"`). Bases: the base (`"Unset Ring"`). |
  | `base_type` | uniques: base item; clusters: `"Large Cluster Jewel"` etc.; unique maps: `"Map (Tier 14)"`; nil for most gems, maps, bases |
  | `variant` | unique roll variants (`"5 Flasks"`), gems `"21/23c"` (level/quality, `c` = corrupted), maps `"Gen-24"` / `"Atlas"`, clusters `"12 passives"`, bases the influences `"Shaper/Hunter"`; nil when none |
  | `links` | 5 or 6 on the 5L/6L lines of uniques, else nil (the nil line is the 0-4 link price) |
  | `item_type` | `"Belt"`, `"Claw"`, `"Body Armour"`, `"Utility Flask"`, `"Cluster Jewel"`, ... (nil for gems, maps) |
  | `frame_type` | poe.ninja's numeric `itemClass` (3 unique, 4 gem; 0-2 = rarity for maps and bases) |
  | `gem_level`, `gem_quality`, `gem_kind` | gems only. `gem_quality` is 0 when poe.ninja omits it; `gem_kind` is `"transfigured"`, `"exceptional"`, `"trarthus"` or nil |
  | `corrupted` | boolean, all types |
  | `foulborn` | mutated unique |
  | `mutated_modifiers` | texts of the line's mutated modifiers, `[]` when none. **This is what tells Foulborn lines of the same unique apart** (e.g. Foulborn Headhunter: Soul Eater ~32k c vs Culling Strike ~113k c). `variant` is only a short label for them. |
  | `mutated_optional` | the subset poe.ninja flags `optional`: either/or alternatives, with ranges in the text (Foulborn Anathema: "Curse Skills have (1-34)% increased/reduced Skill Effect Duration"). The item has **one** of them. The other mutated mods are all required. |
  | `map_tier` | from `"(Tier N)"` in name or base type (maps, blighted maps, unique maps); nil otherwise (e.g. Vaal Temple Map) |
  | `level_required` | raw `levelRequired` |
  | `ilvl` | `BaseType` (82..86, 86 = 86+) and `ClusterJewel` (50/68/75/84) only: poe.ninja's item-level bucket |
  | `influences` | `BaseType` only: `["Shaper", "Hunter"]`, `[]` for none |
  | `cluster_passives` | `ClusterJewel` only |
  | `chaos`, `divine` | poe.ninja `chaosValue` / `divineValue` (`divine` may be nil) |
  | `listing_count` | poe.ninja `listingCount` (PC-9 confidence) |
  | `id`, `details_id` | poe.ninja ids |

  **Exchange lines** (currency-like types): `id` (poe.ninja id, e.g.
  `"divine"`), `name`, `chaos`, `divine`, `volume_chaos` (traded volume in
  chaos; the exchange has no listing count, so `listing_count` is nil),
  `change_7d`, `category` (`"Currency"`, `"Catalysts"`, `"Fragments"`, ...),
  `details_id`. Names are unique across all exchange types (checked
  2026-11-23).

  **Item kind → type** (ADR-004 routing):

  | item | type |
  |---|---|
  | Currency, catalysts, Foulborn currency | `"Currency"` |
  | Fragments, splinters, emblems, crests, Maven's Writ, ... | `"Fragment"` |
  | Divination cards | `"DivinationCard"` |
  | Essences | `"Essence"` |
  | Fossils / resonators | `"Fossil"` / `"Resonator"` |
  | Oils | `"Oil"` |
  | Delirium orbs | `"DeliriumOrb"` |
  | Omens / tattoos | `"Omen"` / `"Tattoo"` |
  | Expedition artifacts | `"Artifact"` |
  | Runegrafts | `"Runegraft"` |
  | Allflame embers | `"AllflameEmber"` |
  | Unique weapons / armour (incl. shields, quivers) / amulets, rings, belts / flasks / jewels / relics / tinctures / maps | `"UniqueWeapon"` / `"UniqueArmour"` / `"UniqueAccessory"` / `"UniqueFlask"` / `"UniqueJewel"` / `"UniqueRelic"` / `"UniqueTincture"` / `"UniqueMap"` |
  | Skill and support gems | `"SkillGem"` |
  | Maps / blighted / blight-ravaged | `"Map"` / `"BlightedMap"` / `"BlightRavagedMap"` |
  | Exarch / Eater invitations | `"Invitation"` |
  | Cluster jewels (non-unique) | `"ClusterJewel"` |
  | Bases (normal/magic/rare, ilvl 82+, influenced or not) | `"BaseType"` (on demand: the first request waits for a ~1 MB download) |

  For a currency-like item whose type the item class doesn't tell, look its
  name up in the exchange types in the order above. An item that matches no
  line goes to the trade API (ADR-004).

  ## Currency icons (`icons.update`; PLAN Stretch "Currency icons")

      [%{id: "chaos", name: "Chaos Orb",
         path: "C:\\\\Users\\\\me\\\\AppData\\\\Local\\\\Quicksilver\\\\icons\\\\chaos.png"}, ...] =
        Integrations.icons()

  Icons already on disk, sorted by name: `id` is the `rates.update` row id
  (`"chaos"` is included once downloaded, though it has no rates row), `name`
  the display name, `path` an absolute native path to a PNG. Only entries whose
  file exists are returned; `[]` before anything is downloaded. Never blocks
  on the network. Downloads happen by themselves after each rates refresh
  (`Quicksilver.Integrations.Icons`); a failed download just leaves the icon
  out, and there is no error to report.

  ## Path of Building build page (PROTOCOL "Builds: Path of Building")

      {:ok, %{12345 => %{name: "Elemental Overload", kind: :keystone, ascendancy: nil}, ...}} =
        Integrations.tree_nodes()
      {:ok, "eNrt..."} = Integrations.fetch_build_code("https://pobb.in/AbC_12-x")

  `tree_nodes/0`: node id (integer, the PoB/tree `skill` id) → `%{name, kind,
  ascendancy}`. `kind` is `:keystone`, `:notable`, `:ascendancy_notable`,
  `:ascendancy_start`, `:class_start`, `:mastery` or `:normal`; `ascendancy`
  is the ascendancy name or nil. From GGG's skilltree-export, cached on disk
  for 7 days (`Quicksilver.Integrations.PassiveTree`). Fast once loaded; the
  first call may read the disk copy or download it (at most ~35 s). Errors:
  `:offline` (no network, nothing cached), `:unavailable`, `:bad_response`,
  `:timeout` → PROTOCOL `tree_data: "missing"`.

  `fetch_build_code/1`: only `https://pobb.in/<id>`, `https://pastebin.com/<id>`
  and `https://pastebin.com/raw/<id>` (`Quicksilver.Integrations.BuildLinks`).
  Returns the code with whitespace removed. Cached 24 h per link. Errors:
  `:unsupported_link` (nothing sent) → `unsupported_link`; `:not_found`,
  `:too_large`, `:bad_response`, `:rate_limited`, `:unavailable`, `:offline`,
  `:timeout` → `upstream_unavailable`.

  ## Subscriptions

      :ok = Integrations.subscribe(:rates)
      :ok = Integrations.subscribe(:league)
      :ok = Integrations.subscribe(:icons)

  The calling process then receives:

    * `{Quicksilver.Integrations, :rates, rates}` when the current league's
      rates are refreshed, and right after a league change if rates for the
      new league are cached (otherwise after they are fetched);
    * `{Quicksilver.Integrations, :league_changed, league_id}` on every
      successful `set_league/1` (even to the same league) and whenever the
      backend picks a league itself (default or fallback);
    * `{Quicksilver.Integrations, :icons, icons}` (the full `icons/0` list)
      once per download round that saved new icons (or renamed one). Not sent
      when nothing changed; read `icons/0` for the current list on subscribe.

  Subscriptions end with `unsubscribe/1` or when the process exits.

  ## Trade API (pricing, B4; PLAN I3, ADR-004)

  Requests happen only because a user asked (price-check hotkey or "check live
  listings"); nothing is retried, polled or prefetched. Calls run **in the
  calling process** and block while queued, so run each price check in its own
  task. Details: `Quicksilver.Integrations.Trade`.

      true = Integrations.trade_enabled?()            # kill switch (settings)

      {:ok, check} = Integrations.trade_price_check("Covens", %{"query" => q},
                       ref: {self(), "c-12"}, notify: socket_pid)
      # check = %{league:, search_id:, total:, inexact:, trade_url:, fetched_at:,
      #           cached:, listings: [listing]}
      # listing = %{id:, price: %{amount: 1, currency: "alch", type: "~price"} | nil,
      #             indexed_at: DateTime | nil,
      #             item: %{name:, type_line:, base_type:, rarity: "rare", ilvl:,
      #                     identified:, corrupted:}}

      true | false = Integrations.cancel_trade({self(), "c-12"})

      {:ok, s} = Integrations.trade_search(league, body, opts)   # one search
      {:ok, listings} = Integrations.trade_fetch(ids, s.id, opts) # <= 10 ids

      {:ok, groups} = Integrations.trade_static(:stats)  # or :items, :static
      Integrations.trade_url(league, search_id)   # site link for a search made
      Integrations.trade_url(league, body)        # site link for an unsent query
      Integrations.trade_status()                 # limiter state of both policies

  Listings keep the raw `amount` + `currency` id (convert with poe.ninja rates).
  **Seller account and character names, whisper text and stash positions are
  never returned** (other players' personal data; not needed for pricing).

  **Options** for `trade_price_check/3`, `trade_search/3`, `trade_fetch/3`:

    * `:ref` - any term naming this price check, unique across connections
      (e.g. `{socket_pid, request_id}`). It tags notifications and is the key
      for `cancel_trade/1`. `trade_price_check/3` makes one up if missing.
    * `:notify` - a pid. While a request waits behind a rate limit it gets
      `{Quicksilver.Integrations, :trade_queued, %{ref:, request: :search | :fetch,
      position: pos_integer(), wait_s: float() | nil, policy:, restricted_until:}}`
      when it is queued and again when its position changes or its estimate
      moves by 1 s or more (at most once per second). This maps directly to
      `price.pending` (`wait_s`, `position`). No message means it was sent
      at once.
    * `:max_wait_s` - longest acceptable wait (default 60; `:infinity`). A
      request estimated to wait longer is not sent and returns
      `{:error, {:rate_limited, until}}`.
    * `:count` (`trade_price_check/3` only) - listings to fetch, at most 10
      (default 10). One search plus at most one fetch per check (PC-4).

  **Cancellation** (`price.cancel`): `cancel_trade(ref)` returns `true` when
  the check's remaining requests were dropped before being sent (a queued
  search/fetch is removed; a fetch still to come is skipped); the price-check
  call then returns `{:error, :cancelled}` (or, if it was already past its
  last request, its result, which B4 discards). `false` when the check is
  unknown, finished, or its fetch was already sent.

  **Errors** (`t:Quicksilver.Integrations.Trade.error/0`):

  | error | meaning | suggested B4 handling |
  |---|---|---|
  | `:disabled` | kill switch off, nothing sent | `trade_link`, `trade_api_disabled` |
  | `{:rate_limited, until}` | locked out (429 or restriction) or the queue wait exceeds `:max_wait_s`; `until` is a `DateTime` or nil | `trade_link`, `trade_api_unavailable` |
  | `:unavailable` | network error, 5xx, offline | `trade_link`, `trade_api_unavailable` |
  | `:bad_response` | response shape changed | `trade_link`, `trade_api_unavailable` |
  | `{:rejected, status, message}` | GGG refused the query (4xx, e.g. unknown stat id); `message` from GGG or nil | B4 bug; `trade_link` |
  | `:cancelled` | dropped by `cancel_trade/1` | send nothing more |
  | `:too_many_ids` | more than 10 ids to `trade_fetch/3` | caller bug |

  `trade_static/2` returns `{:ok, groups}` or `{:error, :disabled | :unavailable
  | :bad_response}` (group shapes: `Quicksilver.Integrations.Parser.trade_data/2`).

  ## Error mapping suggested for the gateway

  | this API | PROTOCOL error code |
  |---|---|
  | `{:error, :unknown_league}` | `unknown_league` |
  | `{:error, :unavailable}`, `:no_league`, `:league_not_covered` | `upstream_unavailable` |
  | `{:error, {:settings, _}}` | `internal` |
  """

  alias Quicksilver.Integrations.{
    BuildLinks,
    Icons,
    Leagues,
    Parser,
    PassiveTree,
    PoeNinja,
    PubSub,
    Trade,
    Urls
  }

  @doc "PC leagues in source order. See `Quicksilver.Integrations.Leagues.list/2`."
  @spec list_leagues(timeout()) ::
          {:ok, [%{id: String.t(), text: String.t()}]} | {:error, :unavailable}
  def list_leagues(timeout \\ 15_000), do: Leagues.list(Leagues, timeout)

  @doc "The current league id, or nil if none is known yet."
  @spec current_league() :: String.t() | nil
  def current_league, do: Leagues.current(Leagues)

  @doc "Selects and saves a league. See `Quicksilver.Integrations.Leagues.set_current/2`."
  @spec set_league(String.t()) ::
          :ok | {:error, :unknown_league | :unavailable | {:settings, term()}}
  def set_league(league_id), do: Leagues.set_current(Leagues, league_id)

  @doc "Cached currency rates for the current league. See `Quicksilver.Integrations.PoeNinja.rates/2`."
  @spec rates(keyword()) ::
          {:ok, PoeNinja.rates()} | {:error, :no_league | :league_not_covered | :unavailable}
  def rates(opts \\ []), do: PoeNinja.rates(PoeNinja, opts)

  @doc "Cached prices for a tracked poe.ninja type (see the moduledoc and `Quicksilver.Integrations.PoeNinja.items/3`)."
  @spec item_prices(String.t(), keyword()) :: {:ok, map()} | {:error, atom()}
  def item_prices(type, opts \\ []), do: PoeNinja.items(PoeNinja, type, opts)

  @doc "The tracked poe.ninja types: `[%{kind: :exchange | :stash, type:, refresh: :eager | :on_demand}]`."
  @spec poe_ninja_types() :: [PoeNinja.tracked()]
  def poe_ninja_types, do: PoeNinja.types(PoeNinja)

  @doc "Cached currency icons whose file exists (see the moduledoc). Never blocks on the network."
  @spec icons() :: [Icons.icon()]
  def icons, do: Icons.list(Icons)

  @doc "Passive tree node lookup (see the moduledoc and `Quicksilver.Integrations.PassiveTree`)."
  @spec tree_nodes() :: {:ok, PassiveTree.nodes()} | {:error, PassiveTree.error()}
  def tree_nodes, do: PassiveTree.nodes(PassiveTree)

  @doc "PoB export code behind a pobb.in / pastebin.com link (see the moduledoc)."
  @spec fetch_build_code(String.t()) :: {:ok, String.t()} | {:error, BuildLinks.error()}
  def fetch_build_code(url), do: BuildLinks.fetch(BuildLinks, url)

  @topics [:rates, :league, :icons]

  @doc "Subscribes the calling process to `:rates`, `:league` or `:icons`. Idempotent."
  @spec subscribe(PubSub.topic()) :: :ok
  def subscribe(topic) when topic in @topics, do: PubSub.subscribe(PubSub, topic)

  @doc "Unsubscribes the calling process from `topic`."
  @spec unsubscribe(PubSub.topic()) :: :ok
  def unsubscribe(topic) when topic in @topics, do: PubSub.unsubscribe(PubSub, topic)

  # --- Trade API ----------------------------------------------------------------

  @doc "False when the `trade_api_enabled` kill switch is off."
  @spec trade_enabled?() :: boolean()
  def trade_enabled?, do: Trade.enabled?(Trade)

  @doc "One trade search, then one fetch of the first `:count` (<= 10) listings. See the moduledoc."
  @spec trade_price_check(String.t(), map(), keyword()) ::
          {:ok, Trade.price_check_result()} | {:error, Trade.error()}
  def trade_price_check(league, query, opts \\ []),
    do: Trade.price_check(Trade, league, query, opts)

  @doc "One trade search (cached 5 min per league + body). See the moduledoc."
  @spec trade_search(String.t(), map(), keyword()) ::
          {:ok, Trade.search_result()} | {:error, Trade.error()}
  def trade_search(league, query, opts \\ []), do: Trade.search(Trade, league, query, opts)

  @doc "Fetches up to 10 listings of a search (cached 5 min per id). See the moduledoc."
  @spec trade_fetch([String.t()], String.t(), keyword()) ::
          {:ok, [Parser.trade_listing()]} | {:error, Trade.error()}
  def trade_fetch(ids, search_id, opts \\ []), do: Trade.fetch(Trade, ids, search_id, opts)

  @doc "Drops the not-yet-sent trade requests of price check `ref`. True if anything was dropped."
  @spec cancel_trade(term()) :: boolean()
  def cancel_trade(ref), do: Trade.cancel(Trade, ref)

  @doc "Trade static data (`:stats`, `:items`, `:static`), fetched on first need, cached 24 h."
  @spec trade_static(:stats | :items | :static, timeout()) ::
          {:ok, [map()]} | {:error, :disabled | :unavailable | :bad_response}
  def trade_static(kind, timeout \\ 30_000), do: Trade.static_data(Trade, kind, timeout)

  @doc """
  Trade website link: for a search id (a search that was made) or for a search
  body that was never sent (kill switch off / locked out; `nil` = the league's
  empty search page).
  """
  @spec trade_url(String.t(), String.t() | map() | nil) :: String.t()
  def trade_url(league, search_id) when is_binary(search_id),
    do: Urls.trade_site_search(league, search_id)

  def trade_url(league, query), do: Urls.trade_site_query(league, query)

  @doc "Kill switch plus limiter state (`policy`, `queued`, `in_flight`, `restricted_until`, `wait_ms`) of search and fetch."
  @spec trade_status() :: %{enabled: boolean(), search: map(), fetch: map()}
  def trade_status, do: Trade.status(Trade)
end
