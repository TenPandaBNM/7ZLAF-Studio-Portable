# Windows Build (`0.0.7.0-b2` Native C11/C++23 + Slint)

## Primary Native C++23 Build (`CMakeLists.txt` + `scripts/build.py`)

`0.0.7.0-b2` compiles `7ZLAF Studio` on Windows to native x64 C11/C++23 binaries using MSVC, CMake >= 3.22, and Ninja. The **sole default ship UI is Slint** under Royalty-Free Desktop 2.0 ([ADR-002](../../docs/adr/ADR-002-slint-desktop-ui.md)). `auto` / `--ui slint` require Rust (`rustc`+`cargo`) or a preinstalled Slint CMake package and fail clearly otherwise. Ultimate++ is retired. Optional dual-track `--ui qt` / `--ui win32` remain available. Windows releases stay **MSI-only** (`*-x64.msi`).

1. From the repository root, run:
   ```powershell
   python scripts\build.py --ui slint --test
   # or: python scripts\build.py --test   # auto → slint (requires Rust or installed Slint)
   ```
   Prerequisites for `--ui slint`: Rust (`rustup`) **or** a preinstalled Slint CMake package on `CMAKE_PREFIX_PATH`. `scripts\build.py` auto-discovers Visual Studio / BuildTools, Windows SDK, CMake/Ninja, builds `third_party\hwinfo\prebuilt` if needed, and runs CTest (`test_lib7zlaf`, `test_album_container`, `test_studio_logic`, `test_7zlaf_studio_gui`).
2. Build outputs are written to `build\`:
   - `7ZLAF-Studio.exe` — C++23 Studio shell over toolkit-free `zlaf_studio_logic` (Slint RF)
   - `7zlaf_core.dll` — In-process C11/C++23 codec, WASAPI, Media Foundation, tagger, WinHTTP strict-TLS, `0BSD` `liblzma`, & `MIT` `lfreist/hwinfo`
   - `7zlaf-cli.exe` — Command-line encoder, decoder, tagger & budget inspector
   - `packaging\windows\uninstall\7ZLAF-Studio-Uninstall.ps1` — standalone plain-text PowerShell 5.1+ cleanup utility (see [Cleanup utility](#cleanup-utility-7zlaf-studio-uninstallps1)), validated by `packaging\windows\uninstall\test_uninstall.ps1`
   - Slint builds also stage `slint*.dll` next to the exe and `licenses/Slint-Royalty-Free-2.0.txt` (AboutSlint required in Settings/About)

Keep `7ZLAF-Studio.exe` and `7zlaf_core.dll` together when running portably. Default Slint builds need their runtime DLLs alongside the exe and ship **no** `Qt6*.dll` / `platforms\qwindows.dll`.

> **Runtime Prerequisite:** `7ZLAF-Studio.exe` and `7zlaf_core.dll` require the **Microsoft Visual C++ 2015–2022 Redistributable (x64) 14.44+** (`MSVCP140.dll`, `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`) on clean Windows installations where the VC++ runtime is not already installed. Document that redistributable as a prerequisite for MSI users (download from Microsoft: `https://aka.ms/vs/17/release/vc_redist.x64.exe`).
>
> **GitHub / end-user Windows releases ship the per-user `.msi` only.** Do not build, upload, or recommend the WiX Burn **Setup.exe** bootstrapper (`build_setup.ps1`) unless explicitly requested. `build_setup.ps1` remains in-tree for optional local use when someone asks for Burn chaining of `VC_redist.x64.exe` before the MSI.

---

## MSI Build and Folders (`0.0.7.0-b2`, numeric `ProductVersion` `0.7.1`)

Build `build\7ZLAF-Studio.exe` first with `python scripts\build.py --ui slint --test`. `packaging\windows\build_msi.ps1` stages `packaging\windows\build\msi-stage` with `7ZLAF-Studio.exe`, `7zlaf_core.dll`, `7zlaf-cli.exe`, assets, and license notices (excluding `7ZLAF-Studio-Uninstall.ps1` from `msi-stage` and `build_msi.wxs` so it stays out of `cab1.cab`), while copying `packaging\windows\uninstall\7ZLAF-Studio-Uninstall.ps1` beside the MSI. Slint stages include `slint*.dll` and `Slint-Royalty-Free-2.0.txt`. WiX `MajorUpgrade` removes older `Qt6*.dll` / `platforms\` when upgrading.

With WiX CLI 5.0.2 installed, run from `packaging\windows`:
```powershell
wix extension add WixToolset.UI.wixext/5.0.2
.\build_msi.ps1
.\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.7.0-b2-x64.msi
# Optional Burn bootstrapper (MSI + VC++ redistributable chain) — only when explicitly requested:
# .\build_setup.ps1 -AllowExeBundle
```

Outputs:
- `packaging\windows\dist\7ZLAF-Studio-0.0.7.0-b2-x64.msi` — **release asset** per-user MSI (`ProductName`: `7ZLAF Studio 0.0.7.0-b2`, numeric `ProductVersion`: `0.7.1`, `UpgradeCode`: `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C`)
- `packaging\windows\dist\7ZLAF-Studio-Uninstall.ps1` — standalone optional **release asset** plain-text PowerShell cleanup script, copied beside the MSI by `build_msi.ps1` (excluded from the MSI CAB and install folder)
- `packaging\windows\dist\7ZLAF-Studio-0.0.7.0-b2-x64-Setup.exe` — optional Burn bootstrapper (`UpgradeCode`: `A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473`); **not** uploaded to GitHub releases by default

### MSI UpgradeCode policy

The per-user MSI keeps a **single** product `UpgradeCode` (`6C9F0F19-76AF-4B10-8AE5-14654E2CB56C`) across the `0.0.6.x` and `0.0.7.x` Windows installer lines. Do **not** invent a second MSI `UpgradeCode` for beta builds.

- Numeric MSI `ProductVersion` advances within that shared family (`0.6.0` … `0.6.23` → `0.7.0` → `0.7.1` for `0.0.7.0-b2`, upgrading `0.7.0` and earlier `0.6.x` installs; `0.0.7.0-b1` used `0.7.0`, `0.0.6.2-b5` used `0.6.23`, `0.0.6.2-b4` used `0.6.22`, `0.0.6.2-b3` used `0.6.21`, `0.0.6.2-b2` used `0.6.20`, `0.0.6.2-b1` used `0.6.19`, `0.0.6.1` used `0.6.18`, `0.0.6.1-beta8` used `0.6.16`, `0.0.6.1-beta7` used `0.6.15`, `0.0.6.1-beta6` used `0.6.14`, `0.0.6.1-beta5` used `0.6.13`, `0.0.6.1-beta4` used `0.6.12`, `0.0.6.1-beta3` used `0.6.11`, `0.0.6.1-beta2-cpp` used `0.6.10`). Windows Installer treats a higher `ProductVersion` with the same `UpgradeCode` as an in-place upgrade of older `0.6.x` / `0.7.x` installs (including earlier beta/RC packages).
- Saved `HKCU\Software\TenPandaBNM\7ZLAFStudio` preferences and the per-user install location are preserved across those upgrades because they stay on one upgrade family.
- The Burn `Setup.exe` bootstrapper uses a separate bundle `UpgradeCode` (`A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473`) only for bootstrapper chaining; it is not a second MSI product identity and must not be copied into `build_msi.wxs`.
- Introduce a new MSI `UpgradeCode` only if intentionally shipping a parallel, non-upgrading channel (for example a permanently side-by-side product). That is out of scope for the current beta line.

### Cleanup utility (`7ZLAF-Studio-Uninstall.ps1`)

Windows Installer refuses to install an older 7ZLAF Studio MSI while any newer product with the same `UpgradeCode` is registered (`WIX_DOWNGRADE_DETECTED`, *"A newer version of 7ZLAF Studio is already installed."*). An interrupted or broken uninstall can also leave per-user `Products` / `Features` / `UpgradeCodes` registration behind with no matching install, which blocks downgrades the same way. **Use `7ZLAF-Studio-Uninstall.ps1` to fully clear 7ZLAF Studio before downgrading** (or before reinstalling after a failed uninstall).

It is a standalone plain-text PowerShell 5.1+ script, **not** a compiled executable, installer, or Burn bundle. Windows releases remain strictly **MSI-only** (never `Setup.exe`); the script ships solely as a standalone optional release asset next to the MSI (never inside the MSI CAB or install folder), requires no VC++ runtime, contains zero obfuscation / `Invoke-Expression` / `EncodedCommand` / `Add-Type` / direct `%WINDIR%\Installer` file deletion, and closes running processes gracefully via `CloseMainWindow()` + user prompt.

```powershell
# Run from an ordinary or elevated PowerShell prompt (opens DOS-style menu interactively):
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1            # interactive DOS-style menu (auto in a console)
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -NoUI      # plain CLI output + [y/N] prompt
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -UI        # force interactive DOS-style menu (not with -Yes)
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -DryRun    # read-only preview without UAC
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -Yes       # unattended
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -Purge     # also delete leftover files and HKCU\Software\TenPandaBNM\7ZLAFStudio
powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1 -AllUsers  # also clean other accounts' 7ZLAF Studio registrations
```

(`-Version`, `-Help`, and `--dry-run` / `-y` / `--yes` / `--purge` / `--all-users` / `--ui` / `--no-ui` / `--version` / `-h` / `--help` aliases are also accepted.)

- **Interactive DOS-style menu:** when run interactively without `-Yes`, `-DryRun`, or `-NoUI`, a DOS-style keyboard menu opens automatically (matching `7zlaf-cli shell` and the Linux `7ZLAF-Studio-Uninstall.sh` menu): blue panels, double-line borders (ASCII fallback), yellow headings, cyan selection bar, and a grey F-key status bar rendered solely with `[Console]` colours (zero `Add-Type`/P/Invoke and no ANSI/VT requirement, working in Windows PowerShell 5.1 `conhost` and Windows Terminal alike; honours `NO_COLOR` / `TERM=dumb`). Keys: `Up`/`Down` move, `Space`/`Enter` select, `1`–`3` toggle purge / all-users / test mode, `L` lists exact items, `U` starts uninstall (with confirmation), `F1` or `?` shows help, and `Q`/`Esc`/`F10` cancels without changes.
- **Elevation:** `-DryRun`, `-Version`, and `-Help` run read-only without forcing UAC. In the interactive menu, Administrator elevation is requested only after you confirm; non-`-DryRun` unelevated CLI runs cleanly self-elevate via `Start-Process ... -Verb RunAs -Wait` (catching UAC cancel / non-interactive errors cleanly). Admin rights are needed for `HKLM\...\Installer\UserData` and system-wide registrations.
- **What it removes, in order:** asks running `7ZLAF-Studio` / `7zlaf-cli` processes to close gracefully via `CloseMainWindow()` (3 s wait) and prompts before `Stop-Process` (never `TerminateProcess` P/Invoke); uninstalls any leftover Burn `Setup.exe` bundle (bundle `UpgradeCode` `A7E4C2B1-…`); uninstalls every registered 7ZLAF Studio MSI via standard `msiexec.exe /x <ProductCode> /qn REBOOT=ReallySuppress MSIRESTARTMANAGERCONTROL=Disable` (letting Windows Installer remove its own cached `.msi` cleanly); then scrubs any remaining orphaned registration for those ProductCodes — `HKCU\Software\Microsoft\Installer\{Products,Features,UpgradeCodes}`, `HKLM\SOFTWARE\Classes\Installer\…` (per-machine), `HKLM\…\Installer\Managed\<SID>\…`, `HKLM\…\Installer\UserData\<SID>\Products\<code>`, component references in `UserData\<SID>\Components`, Add/Remove Programs entries, and `Installer\Dependencies` keys — and finally the `UpgradeCodes` key for `6C9F0F19-…`. Leftover Start Menu / Desktop `7ZLAF Studio.lnk` shortcuts (inspected via `WScript.Shell` COM) and empty install folders are removed too.
- **Safety:** products are selected only by the MSI `UpgradeCode`, or by a `ProductName` starting with `7ZLAF Studio` whose publisher is `TenPandaBNM`. Registry values named after other ProductCodes are never touched. By default only the current account and per-machine registrations are cleaned. `-Purge` only deletes folders whose name contains `7ZLAF`. Shortcuts that point at a still-existing `7ZLAF-Studio.exe` outside the install folder (for example a portable copy) are kept.
- **Validation:** `packaging\windows\uninstall\test_uninstall.ps1` validates PowerShell AST parsing, `-Version`, `-Help`, `-DryRun -Yes`, and packed-GUID helpers without modifying system state.
- **Run outside the install folder:** run `7ZLAF-Studio-Uninstall.ps1` from outside the install folder (for example `Downloads`). If started from inside `%LOCALAPPDATA%\Programs\7ZLAF Studio` with `-Purge`, it cleans sibling files and subdirectories while keeping the running script and its directory, and logs a reminder to run from outside the install folder to delete the directory itself.
- **Log and exit codes:** `%TEMP%\7zlaf-uninstall.log` (Windows Installer verbose output goes to `%TEMP%\7zlaf-uninstall-msi.log`). Exit `0` = clean, `1` = failure (including any registration still present after cleanup), `2` = bad arguments or no console for confirmation without `-Yes`, `3010` = cleaned but restart required.

`build_msi.ps1` / `build_setup.ps1` automatically detect portable `.NET` installations (such as `F:\dotnet`) as well as `C:\Program Files\dotnet` when invoking `wix.exe`. `build_setup.ps1` downloads `https://aka.ms/vs/17/release/vc_redist.x64.exe` into `build\redist\` on first run (Microsoft redistributable; not MIT).

The interactive installer includes pages for `INSTALLFOLDER`, `OUTPUTFOLDER`, shortcuts & Windows shell/CLI integration (`InstallOptionsDlg`), initial Studio defaults (`StudioDefaultsDlg`), and an optional `"Launch 7ZLAF Studio"` checkbox on `ExitDialog`. Unattended installation supports all public properties:
```powershell
msiexec /i "7ZLAF-Studio-0.0.7.0-b2-x64.msi" /qn `
  INSTALLFOLDER="C:\Apps\7ZLAF" `
  OUTPUTFOLDER="D:\Audio Output" `
  STARTMENUSHORTCUT=1 DESKTOPSHORTCUT=0 ASSOCIATE7ZLAF=1 EXPLORERCONTEXTMENU=1 `
  INSTALLCLI=1 ADDCLIPATH=1 `
  DEFAULTCOLORTHEME=dark DEFAULTENCODERMODE=v6_high DEFAULTCDAUTOLOAD=1 DEFAULTONLINEART=1
```
