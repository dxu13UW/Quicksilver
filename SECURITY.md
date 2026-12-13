# Security

## Reporting a problem
Please open a GitHub issue at https://github.com/dxu13UW/Quicksilver/issues. If the problem could hurt users before it's fixed, open an issue saying only that you found something and would like a private contact, without the details.

## How Quicksilver is built to stay safe
- **Local only.** The backend listens on `127.0.0.1` on a random port. Each launch makes a new 128-bit secret that the app passes to the backend privately. Connections without the secret are refused, and any connection from a web browser is refused before it starts.
- **Reads nothing from the game.** No memory reading, no packet inspection, no changes to game files. The app reads the clipboard once per price-check key press and the game's `Client.txt` log. See `docs/COMPLIANCE.md`.
- **One action per key press.** Each hotkey sends at most one action to the game, and only while the game is in front.
- **Careful with the network.** Only the backend goes online, only to poe.ninja and Grinding Gear Games' sites, always over verified HTTPS, and within each site's rate limits.
- **Your data stays on your PC.** Settings and saved sessions are in `%APPDATA%\Quicksilver`, logs and the icon cache in `%LOCALAPPDATA%\Quicksilver`. Nothing is uploaded.

## Reviews
- `docs/SECURITY_REVIEW.md`: the review of v0.1.0 and what was fixed in v0.2.0.

## Known limits
- The installer is not code-signed, so Windows SmartScreen warns on first run. Check the download against the SHA-256 checksum on the release page.
- A price check replaces your clipboard with the item's text, because that is how the game hands over item details.
