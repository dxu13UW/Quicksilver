# GGG OAuth application: checklist

What to put in the email to GGG asking for an OAuth client for Quicksilver's stash snapshots (PLAN stretch **S2**, OPEN_QUESTIONS #10).

**Write the email yourself.** GGG's developer page says low-effort or LLM-generated requests are rejected. This file lists the facts to include; the wording must be the owner's own.

- **Send to:** `oauth@grindinggear.com`
- **From:** the email on the owner's Path of Exile account.
- **Status:** not pursued (decided 2026-11-29). The owner chose typed-in currency checkpoints (PLAN S1) instead of stash access. Kept for reference in case stash snapshots come back.

## Must include (GGG's developer docs ask for these)

- ☐ **Account name:** the owner's PoE account name, with its `#1234` discriminator.
- ☐ **Application name:** Quicksilver.
- ☐ **What it is:**
  - A free, open-source Path of Exile 1 companion for Windows. Source: https://github.com/dxu13UW/Quicksilver
  - It runs entirely on the user's PC, with no Quicksilver server.
  - It already does price checks (poe.ninja, plus the official trade site on demand under its rate limits) and will add trade-whisper handling from `Client.txt`.
- ☐ **Client type: public.**
  - It's a desktop app, so it can't keep a client secret.
  - It would use the authorization code flow with PKCE.
- ☐ **Grant types:**
  - `authorization_code`, with PKCE.
  - Ask whether `refresh_token` is available to public clients. Without it, the user signs in again when the token expires, which is acceptable.
- ☐ **Scopes, and why each one:**
  - `account:stashes`: read the user's **own** stash tabs, and only those they tick, when they press "Snapshot". The tool prices the items and records the total so they can see how their stash value changes over a play session.
    - Read only.
    - Never fetched on a timer, only on a button press.
  - Nothing else.
    - Mention it only if a feature needs it: `account:leagues`, to list leagues the account can see. The tool already gets public leagues another way.
- ☐ **Redirect URI:**
  - A local loopback address that the app listens on only during sign-in, e.g. `http://127.0.0.1:<port>/oauth/callback`.
  - Check the exact form GGG accepts for public clients on the authorization docs page before sending.

## Worth including (shows it's a careful tool)

- ☐ **Rate limits:**
  - All requests go through one client that obeys the `X-Rate-Limit-*` and `Retry-After` headers. It's the same limiter the app already uses for the trade site.
  - The User-Agent will be `OAuth {clientId}/{version} (contact: ...)`, as GGG's docs require (DATA_SOURCES.md).
- ☐ **Data handling:**
  - Tokens are stored only on the user's PC, in the Windows credential store.
  - Stash data stays on the PC: only item basics, prices and totals are kept.
  - Nothing is sent to anyone other than GGG and the price sources.
- ☐ **Game rules:**
  - No memory reading, no packet inspection, no input automation.
  - At most one game action per key press, from the user (COMPLIANCE.md).
- ☐ **Contact:** an email address or the GitHub repo's issue page, whichever the owner wants public.

## Questions to ask GGG in the same email

- ☐ Is `account:stashes` available to a public client?
  - The docs don't say outright.
  - One SDK says public clients can't get `service:*` scopes, but that is a different group.
- ☐ Is `refresh_token` allowed for public clients?

## After a reply

- Record the answer here and in OPEN_QUESTIONS #10.
- If approved:
  - Put the client id in config. It isn't a secret for a public client.
  - Update DATA_SOURCES.md: the OAuth endpoints, their rate limits, and the User-Agent switching to the `OAuth ...` form.
  - Schedule S2.

Sources:
- https://www.pathofexile.com/developer
- https://www.pathofexile.com/developer/docs/authorization
