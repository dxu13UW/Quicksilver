# ADR-003: Distribution
**Status:** Accepted (2026-12-05)

**Plan**
A Windows installer published on GitHub Releases, containing:
- the Qt client plus its runtime
- a self-contained Elixir release (ERTS included, so users don't install Elixir)

**Requirement (added 2026-11-15)**
- Users install through a standard Windows setup wizard. See PLAN.md item F7 for the pages.

**Decisions (2026-12-05, the recommended options; the owner can overrule)**
- **Installer tool: Inno Setup 6.** One script (`installer/quicksilver.iss`) gives the whole wizard, a Start Menu folder, an optional desktop icon, an "Apps & features" uninstaller and a Pascal hook for the "also remove my settings?" question. WiX needs more setup for the same result and produces an MSI, which the course doesn't require.
- **Elixir packaging: standard `mix release`** with ERTS included (B6, `backend/RELEASE.md`). The client starts `erl.exe` from the release directly (not `bin\quicksilver.bat`), so no `cmd.exe` sits between the client and the VM. No single-binary wrapper: the release is just a folder under `{app}\backend`.
- **Code signing: none.** A certificate costs money and takes time to issue. Windows SmartScreen will warn on the first run; the release notes explain "More info → Run anyway".
- **License: MIT** (owner's choice, 2026-12-05). It is the wizard's License page.
- **Visual C++ runtime:** `Quicksilver.exe` (MSVC build) and `erl.exe` need the VC++ 2015–2022 x64 runtime. The installer carries Microsoft's `vc_redist.x64.exe` and runs it only when the registry shows the runtime missing or older than the build tools (14.44).
- **Install scope:** per machine, in `Program Files` (needs admin). User data stays per user: settings and map sessions in `%APPDATA%\Quicksilver`, logs in `%LOCALAPPDATA%\Quicksilver\logs`.

**How to build:** `installer\build_installer.bat` → `dist\Quicksilver-Setup.exe` (git-ignored).
