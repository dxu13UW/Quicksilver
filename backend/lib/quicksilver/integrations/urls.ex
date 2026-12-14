defmodule Quicksilver.Integrations.Urls do
  @moduledoc """
  Every external URL the backend calls, in one place (docs/DATA_SOURCES.md).

  poe.ninja moved its PoE 1 API on or before 2026-11-15 (`/api/data/*` now 404).
  When a host moves an endpoint again, this file is the only one to change.
  Query strings are encoded per RFC 3986 (`%20` for spaces, as in
  `Hardcore Covens`).
  """

  @pathofexile "https://www.pathofexile.com"
  @poe_ninja "https://poe.ninja"
  @poe_cdn "https://web.poecdn.com"

  # --- www.pathofexile.com ----------------------------------------------------

  @doc "Trade league list (preferred league source). Filter `realm == \"pc\"`."
  @spec trade_leagues() :: String.t()
  def trade_leagues, do: @pathofexile <> "/api/trade/data/leagues"

  @doc "Trade search (POST, JSON body). Policy `trade-search-request-limit`."
  @spec trade_search(String.t()) :: String.t()
  def trade_search(league), do: @pathofexile <> "/api/trade/search/" <> segment(league)

  @doc "Trade fetch for up to 10 listing ids of search `search_id`. Policy `trade-fetch-request-limit`."
  @spec trade_fetch([String.t()], String.t()) :: String.t()
  def trade_fetch(ids, search_id) do
    @pathofexile <>
      "/api/trade/fetch/" <>
      Enum.map_join(ids, ",", &segment/1) <>
      "?" <> URI.encode_query([{"query", search_id}], :rfc3986)
  end

  @doc "Trade static data: `:stats`, `:items` or `:static`."
  @spec trade_data(:stats | :items | :static) :: String.t()
  def trade_data(kind) when kind in [:stats, :items, :static],
    do: @pathofexile <> "/api/trade/data/" <> Atom.to_string(kind)

  @doc """
  Trade **website** link for a search that was made (opens the same results in
  the browser): `https://www.pathofexile.com/trade/search/<league>/<search id>`.
  Only ever opened by the user (PROTOCOL `trade_url`).
  """
  @spec trade_site_search(String.t(), String.t()) :: String.t()
  def trade_site_search(league, search_id),
    do: @pathofexile <> "/trade/search/" <> segment(league) <> "/" <> segment(search_id)

  @doc """
  Trade **website** link that opens a query that was never sent to the API
  (kill switch off, or the API locked out): the search body as JSON in the
  `q` parameter, `https://www.pathofexile.com/trade/search/<league>?q=<json>`.
  With `nil` it links to the empty search page of the league. The `q`
  parameter is the trade site's own query-in-URL form (unverified that the
  site keeps supporting it; see DATA_SOURCES.md).
  """
  @spec trade_site_query(String.t(), map() | nil) :: String.t()
  def trade_site_query(league, nil), do: @pathofexile <> "/trade/search/" <> segment(league)

  def trade_site_query(league, body) when is_map(body) do
    trade_site_query(league, nil) <>
      "?" <> URI.encode_query([{"q", Jason.encode!(body)}], :rfc3986)
  end

  defp segment(s), do: URI.encode(s, &URI.char_unreserved?/1)

  # --- poe.ninja ----------------------------------------------------------------

  @doc "poe.ninja index state: which leagues poe.ninja has economy data for."
  @spec poe_ninja_index_state() :: String.t()
  def poe_ninja_index_state, do: @poe_ninja <> "/poe1/api/data/index-state"

  @doc "poe.ninja exchange overview (currency, fragments, cards, essences, ...)."
  @spec poe_ninja_exchange_overview(String.t(), String.t()) :: String.t()
  def poe_ninja_exchange_overview(league, type),
    do: @poe_ninja <> "/poe1/api/economy/exchange/current/overview?" <> query(league, type)

  @doc "poe.ninja stash item overview (uniques, gems, maps, bases, ...)."
  @spec poe_ninja_stash_overview(String.t(), String.t()) :: String.t()
  def poe_ninja_stash_overview(league, type),
    do: @poe_ninja <> "/poe1/api/economy/stash/current/item/overview?" <> query(league, type)

  defp query(league, type),
    do: URI.encode_query([{"league", league}, {"type", type}], :rfc3986)

  # --- web.poecdn.com (GGG's CDN: item art) ------------------------------------

  @doc """
  Full URL of an item image that poe.ninja names in its exchange data
  (`items[].image` / `core.items[].image`, e.g.
  `"/gen/image/WzI1.../46a2347805/CurrencyRerollRare.png"`, verified
  2026-12-05 to resolve on `#{@poe_cdn}`).

  A path starting with `/` is resolved against `#{@poe_cdn}`. An absolute
  URL is accepted only if it is `https` on that same host, so a changed or
  odd value never makes us download from somewhere else. Returns nil for
  anything else.
  """
  @spec poe_cdn_image(term()) :: String.t() | nil
  def poe_cdn_image("/" <> _ = path) do
    if String.starts_with?(path, "//"), do: nil, else: checked_cdn(@poe_cdn <> path)
  end

  def poe_cdn_image("https://" <> _ = url), do: checked_cdn(url)
  def poe_cdn_image(_), do: nil

  defp checked_cdn(url) do
    case URI.parse(url) do
      %URI{scheme: "https", host: "web.poecdn.com", userinfo: nil, port: 443, path: "/" <> _} ->
        url

      _ ->
        nil
    end
  end

  @doc """
  The same image on GGG's main host: `https://web.poecdn.com/<path>` →
  `https://www.pathofexile.com/<path>` (verified 2026-12-05: same
  `/gen/image/...` paths, byte-identical PNGs, `cache-control: public,
  max-age=86400`). Used only when the CDN's TLS handshake fails; nil for
  anything that isn't a CDN image URL.
  """
  @spec poe_image_mirror(String.t()) :: String.t() | nil
  def poe_image_mirror(url) when is_binary(url) do
    case poe_cdn_image(url) do
      "https://web.poecdn.com" <> path -> @pathofexile <> path
      nil -> nil
    end
  end

  def poe_image_mirror(_), do: nil

  # --- Path of Building data (build page) ---------------------------------------

  @doc """
  GGG's official passive tree export (`grindinggear/skilltree-export` on
  GitHub, branch `master`). Verified 2026-12-12: 200, `text/plain` JSON
  (~6.7 MB, ~470 KB gzip), `cache-control: max-age=300`, no rate-limit headers.
  """
  @spec skilltree_export() :: String.t()
  def skilltree_export,
    do: "https://raw.githubusercontent.com/grindinggear/skilltree-export/master/data.json"

  @doc """
  The same file through GitHub's REST API (contents endpoint; send
  `accept: application/vnd.github.raw+json` for the raw bytes). Verified
  2026-12-12 to be byte-identical to `skilltree_export/0`. Used only when
  raw.githubusercontent.com's TLS handshake fails: it serves a Let's Encrypt
  `YR2` chain that OTP 27.2 rejects (`key_usage_mismatch`), while
  api.github.com serves a Sectigo chain that OTP accepts.
  """
  @spec skilltree_export_mirror() :: String.t()
  def skilltree_export_mirror,
    do: "https://api.github.com/repos/grindinggear/skilltree-export/contents/data.json?ref=master"

  @doc """
  The raw-code URL for a user-supplied build link, or nil when the link isn't
  one we accept (PROTOCOL "Builds: Path of Building", `link`):

    * `https://pobb.in/<id>` → `https://pobb.in/<id>/raw`
    * `https://pastebin.com/<id>` or `https://pastebin.com/raw/<id>` →
      `https://pastebin.com/raw/<id>`

  `<id>` is `[A-Za-z0-9_-]{1,40}`. Only `https`, only these exact hosts
  (case-insensitive), default port, no user info, query or fragment.
  Surrounding whitespace is ignored.
  """
  @spec build_link_raw(term()) :: {:pobbin | :pastebin, String.t()} | nil
  def build_link_raw(link) when is_binary(link) and byte_size(link) <= 200 do
    case URI.parse(String.trim(link)) do
      %URI{scheme: "https", userinfo: nil, port: 443, query: nil, fragment: nil, host: host} =
          uri
      when is_binary(host) ->
        raw_link(String.downcase(host), uri.path)

      _ ->
        nil
    end
  end

  def build_link_raw(_), do: nil

  defp raw_link("pobb.in", "/" <> id) do
    if build_id?(id), do: {:pobbin, "https://pobb.in/" <> id <> "/raw"}
  end

  defp raw_link("pastebin.com", "/raw/" <> id), do: pastebin(id)
  defp raw_link("pastebin.com", "/" <> id), do: pastebin(id)
  defp raw_link(_host, _path), do: nil

  defp pastebin(id), do: if(build_id?(id), do: {:pastebin, "https://pastebin.com/raw/" <> id})

  defp build_id?(id), do: id =~ ~r/\A[A-Za-z0-9_-]{1,40}\z/

  # --- Quicksilver's own releases (update checker) -----------------------------

  @github_api "https://api.github.com"
  @repo "dxu13UW/Quicksilver"

  @doc """
  GitHub's REST API host. `Quicksilver.Integrations.Updates` takes it as its
  `:api_base` option (tests point it elsewhere; the fixture adapter never
  touches the network either way).
  """
  @spec github_api() :: String.t()
  def github_api, do: @github_api

  @doc """
  Latest published release of Quicksilver (drafts and prereleases are never
  returned). Send `accept: application/vnd.github+json`. Verified 2026-12-13.
  """
  @spec quicksilver_latest_release(String.t()) :: String.t()
  def quicksilver_latest_release(base \\ @github_api),
    do: base <> "/repos/" <> @repo <> "/releases/latest"

  @doc """
  One release asset's bytes through the API (send `accept:
  application/octet-stream`). Answers `302` to `release-assets.githubusercontent.com`
  (verified 2026-12-13), see `release_asset_hosts/0`. Built only from an
  integer id, never from a URL in the response.
  """
  @spec quicksilver_release_asset(pos_integer(), String.t()) :: String.t()
  def quicksilver_release_asset(id, base \\ @github_api) when is_integer(id) and id > 0,
    do: base <> "/repos/" <> @repo <> "/releases/assets/" <> Integer.to_string(id)

  @doc "Every release page starts with this; anything else is refused."
  @spec quicksilver_release_page_prefix() :: String.t()
  def quicksilver_release_page_prefix, do: "https://github.com/" <> @repo <> "/releases/"

  @doc """
  Hosts a release-asset download may be redirected to (https only).
  `release-assets.githubusercontent.com` is where both the API asset endpoint
  and `browser_download_url` redirected on 2026-12-13;
  `objects.githubusercontent.com` is GitHub's older asset host.
  """
  @spec release_asset_hosts() :: [String.t()]
  def release_asset_hosts,
    do: ["release-assets.githubusercontent.com", "objects.githubusercontent.com"]
end
