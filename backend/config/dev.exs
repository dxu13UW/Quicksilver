import Config

# `mix run --no-halt` by hand may opt out of the token with
# QUICKSILVER_ALLOW_NO_TOKEN=1 (see Quicksilver.Launch). Never set in prod.
config :quicksilver, allow_no_token_opt_in: true
