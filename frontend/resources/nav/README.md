# Navigation rail icons

The command center's left rail loads its icons from this folder. Every
`*.png` here is compiled into the app as `:/nav/<file name>` (a CMake glob
with `CONFIGURE_DEPENDS`), so adding icons is: drop the files in, rebuild.

A missing file is fine: the rail draws a text monogram in a rounded square
instead (D, PC, MP, B, T, S, L, ?, St, and « / » for the toggle).

## Files

| File | Used for |
|---|---|
| `nav-dashboard.png` | Dashboard page |
| `nav-price-checks.png` | Price checks page |
| `nav-map-profit.png` | Map profit page |
| `nav-shortcuts.png` | Shortcuts page |
| `nav-backend-log.png` | Backend log page |
| `nav-build.png` | Build page |
| `nav-tree.png` | Passive tree page (work in progress) |
| `nav-help.png` | Help (opens How to use Quicksilver) |
| `nav-settings.png` | Settings (opens the settings folder) |
| `nav-expand.png` | Toggle while collapsed (expands the rail) |
| `nav-collapse.png` | Toggle while expanded (collapses the rail) |

A page's file name is `nav-` + its name in lower case with spaces as
hyphens (so a new page "Loot filter" looks for `nav-loot-filter.png`); the
one exception is "Passive tree", which uses `nav-tree.png`.

## Format

- PNG, 256 × 256 px, square.
- White (`#ffffff`) line art on a transparent background. Only the alpha
  channel is used: the app tints each icon to the text colour, or the accent
  colour for the selected page, so it works in light and dark themes.
- Keep a little padding (about 16 px) around the drawing; the icon is shown
  at 24 × 24 logical px, so simple shapes and lines of about 16 px or more
  at 256 px stay readable.
- Original artwork only (no icons taken from other apps or the game).
