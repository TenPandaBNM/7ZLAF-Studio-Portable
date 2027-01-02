# Installer Builds (`0.0.7.0-b4`)

Starting in `0.0.6.1-beta2-cpp` and finalized in `0.0.6.1` (see [ADR-001](adr/ADR-001-desktop-ui-toolkit.md), [ADR-002](adr/ADR-002-slint-desktop-ui.md)), the primary desktop application is a 100% native C11/C++23 executable (`apps/studio/` over toolkit-free `zlaf_studio_logic` + `zlaf_studio_platform`) linked in-process against `lib7zlaf`. The **sole default ship UI is Slint** (Royalty-Free Desktop 2.0, AboutSlint required; app stays MIT). Ultimate++ is retired; optional dual-track remains `-DZLAF_STUDIO_UI=auto|slint|qt|win32` (`auto` requires Slint). Windows releases are **MSI-only**.

- `CMakeLists.txt`, `cmake/SlintGui.cmake`, `include/`, `src/`, `apps/` — `lib7zlaf`, `zlaf_studio_logic` / `zlaf_studio_platform`, Slint (default) / optional Qt frontends, and `7zlaf-cli`
- `assets/` — Icons (`7zlaf-studio.ico`, `7zlaf-studio-icon.png`, `7zlaf-studio-icon-512.png`), `default-album-art.png`, and `full-changelog.html`
- `third_party/` — Vendored `lfreist/hwinfo` and license notices (including `Slint-Royalty-Free-2.0.txt`)
- `packaging/windows/` — WiX v5 x64 MSI pipeline (`build_msi.ps1`, `build_msi.wxs`, `installer_ui.wxs`, `test_msi.ps1`, `WINDOWS_BUILD.md`) and the `uninstall/` plain-text PowerShell cleanup script (`7ZLAF-Studio-Uninstall.ps1`)
- `packaging/linux/` — Native-Wayland Flatpak packaging (`build_linux_flatpak.sh`, `linux-flatpak.yaml`; Flatpak-only releases from `0.0.7.0-b1`, with `build_linux_appimage.sh` retained in-tree as unshipped) and the `uninstall/` cleanup utility (`7ZLAF-Studio-Uninstall.sh`)
- `scripts/build.py` — Unified CMake + Ninja + `hwinfo` (`--ui auto|slint|qt|win32`) builder and CTest runner

Since `0.0.6.1-beta5`, Windows MSI and Linux Flatpak (plus historical Linux AppImage releases through `0.0.6.2-b5`) package **only** the Slint Studio interface (Royalty-Free Desktop 2.0; no Qt DLLs in the Slint MSI). From `0.0.7.0-b1` onwards, Linux releases are **Flatpak-only** (no `.AppImage` release asset). The legacy Tk/X11 UI, the separate `Qt Preview` shortcut, and Ultimate++ are retired. On Linux, `Add audio files`, `Add folder` and every `Browse...` button use `zenity`, `kdialog`, `yad` or `qarma`; install one of them (most desktops ship one) or type paths into the fields.

---

## Windows MSI (`0.0.7.0-b4`, run from `packaging\windows\`)

1. Install CMake >= 3.22, Ninja, and Visual Studio 2022/2026 C++ build tools + Windows SDK. For `--ui slint`, also install Rust (`rustup`) or a Slint CMake package. Qt 6 MSVC x64 is only needed for `--ui qt`.
2. From the repository root, build and verify:
   ```powershell
   python scripts\build.py --ui slint --test
   # or: python scripts\build.py --test   # auto → slint (requires Rust or installed Slint)
   ```
   This builds `third_party/hwinfo/prebuilt` (if not yet cached), compiles `7zlaf_core.dll`, Studio GUI, and `7zlaf-cli.exe` into `build\`, and runs `test_lib7zlaf`, `test_album_container`, `test_studio_logic`, and `test_7zlaf_studio_gui` via CTest.
3. Install WiX Toolset CLI 5.0.2 with `dotnet tool install --global wix --version 5.0.2`, then run `wix extension add WixToolset.UI.wixext/5.0.2` inside `packaging\windows`.
4. From `packaging\windows\`, run:
   ```powershell
   .\build_msi.ps1
   .\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi
   ```

The `0.0.7.0-b4` MSI defaults to `packaging\windows\dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi`, with display name `7ZLAF Studio 0.0.7.0-b4` and numeric MSI `ProductVersion` `0.7.3` (upgrading `0.7.2` and earlier `0.6.x` releases: `0.0.7.0-b3` used `0.7.2`, `0.0.7.0-b2` used `0.7.1`, `0.0.7.0-b1` used `0.7.0`, `0.0.6.2-b5` used `0.6.23`, `0.0.6.2-b4` used `0.6.22`, `0.0.6.2-b3` used `0.6.21`, `0.0.6.2-b2` used `0.6.20`, `0.0.6.2-b1` used `0.6.19`, `0.0.6.1` used `0.6.18`, `0.0.6.1-beta8` used `0.6.16`, `0.0.6.1-beta7` used `0.6.15`, `0.0.6.1-beta6` used `0.6.14`, `0.0.6.1-beta5` used `0.6.13`, `0.0.6.1-beta4` used `0.6.12`, `0.0.6.1-beta3` used `0.6.11`, `0.0.6.1-beta2-cpp` used `0.6.10`, `0.0.6.1-beta1-cpp` used `0.6.9`, `0.0.6.0-rc1` used `0.6.8`, beta 7 used `0.6.7`, beta 6 used `0.6.6`, beta 5 used `0.6.5`, beta 4 used `0.6.4`, beta 3 used `0.6.3`, the beta 2 media hotfix used `0.6.2`, original beta 2 used `0.6.1`, and beta 1 used `0.6.0`), preserving `UpgradeCode` `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C` and `HKCU\Software\TenPandaBNM\7ZLAFStudio` preferences across upgrades.

### Windows MSI Wizard Pages & Unattended `msiexec` Properties

The interactive wizard walks through `WelcomeDlg` → `InstallDirDlg` → `OutputDirDlg` → `InstallOptionsDlg` → `StudioDefaultsDlg` → `VerifyReadyDlg` → `ExitDialog` (with an optional `"Launch 7ZLAF Studio"` checkbox). Every option is backed by a secure public MSI property and persisted under `HKCU\Software\TenPandaBNM\7ZLAFStudio`:

| MSI Property | Default | Purpose |
|---|---|---|
| `INSTALLFOLDER` | `%LOCALAPPDATA%\Programs\7ZLAF Studio` | Per-user installation directory |
| `OUTPUTFOLDER` | Windows Music folder (`%USERPROFILE%\Music`) | Default rip, conversion, and edited-metadata output folder (input browsing stays in Music) |
| `STARTMENUSHORTCUT` | `1` | Create Start Menu shortcut (`0` disables) |
| `DESKTOPSHORTCUT` | `1` | Create Desktop shortcut (`0` disables) |
| `ASSOCIATE7ZLAF` | `1` | Register per-user `.7ZLAF` file association & `.7zlaf`/`.flac`/`.wav` `OpenWithProgids` under `HKCU\Software\Classes` (`0` disables) |
| `EXPLORERCONTEXTMENU` | `1` | Add per-user `"Open folder in 7ZLAF Studio"` verb to File Explorer directory context menus (`0` disables) |
| `INSTALLCLI` | `1` | Install `7zlaf-cli.exe` command-line encoder/decoder (`0` omits) |
| `ADDCLIPATH` | `0` (opt-in) | Append `[INSTALLFOLDER]` to user `PATH` when `INSTALLCLI=1` (`1` enables; removed cleanly on uninstall) |
| `DEFAULTCOLORTHEME` | `system` | Initial theme (`system`, `dark`, or `light`), seeded only when `settings.json` (migrated from legacy `QSettings`) has no saved theme |
| `DEFAULTENCODERMODE` | `v6_standard` | Initial lossless encoder (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, or `classic`), seeded only when unset |
| `DEFAULTCDAUTOLOAD` | `1` | Initial automatic CD queue load toggle (`1` or `0`; never auto-plays), seeded only when unset |
| `DEFAULTONLINEART` | `1` | Initial automatic HTTPS CD TOC metadata/cover-art lookup (`1` or `0`), seeded only when unset |

See [packaging/windows/WINDOWS_BUILD.md](../packaging/windows/WINDOWS_BUILD.md).

### Downgrading or clearing a broken install (`7ZLAF-Studio-Uninstall.ps1`)

Every 7ZLAF Studio MSI shares one `UpgradeCode`, so Windows Installer blocks installing an **older** MSI while a newer one is registered (*"A newer version of 7ZLAF Studio is already installed."*, `WIX_DOWNGRADE_DETECTED`). A failed or partial uninstall can leave that registration behind even when the app is gone. **Before downgrading, or when an install is blocked by leftovers, run `7ZLAF-Studio-Uninstall.ps1` to fully clear 7ZLAF Studio**, then install the MSI you want.

- Every Windows build ships it solely as a standalone plain-text PowerShell 5.1+ release asset next to the MSI (`7ZLAF-Studio-Uninstall.ps1`) — it is **not** bundled inside the MSI CAB or installed into `%LOCALAPPDATA%\Programs\7ZLAF Studio`.
- It requires no compiled binary or Visual C++ runtime, contains zero obfuscation, `Invoke-Expression`, `EncodedCommand`, `Add-Type`/P/Invoke, or direct `%WINDIR%\Installer` file deletion, and closes running `7ZLAF-Studio` / `7zlaf-cli` processes gracefully via `CloseMainWindow()` + prompt.
- Run it with `powershell -NoProfile -ExecutionPolicy Bypass -File .\7ZLAF-Studio-Uninstall.ps1`. When run interactively without `-Yes`, `-DryRun`, or `-NoUI`, it opens a DOS-style keyboard menu rendered with `[Console]` colours (no `Add-Type`/P/Invoke or ANSI/VT requirement, matching `7zlaf-cli shell` and `7ZLAF-Studio-Uninstall.sh`): `Up`/`Down` move, `Space`/`Enter` select, `1`–`3` toggle purge, all-users, or dry-run test mode, `L` lists exact items, `U` starts uninstall with confirmation, `F1`/`?` shows help, and `Q`/`Esc`/`F10` cancels without changes; UAC elevation is requested only after you confirm. Use `-UI` / `--ui` to force the menu, `-NoUI` / `--no-ui` for plain CLI output with a `[y/N]` prompt, `-DryRun` for a read-only preview without UAC, `-Yes` for unattended runs, `-Purge` to also delete leftover files and saved installer preferences, and `-AllUsers` to clean other accounts' registrations (`--dry-run`, `-y`/`--yes`, `--purge`, `--all-users`, `--version`, `-h`/`--help` aliases are also accepted).
- It uninstalls all registered 7ZLAF Studio MSIs via `msiexec.exe /x`, then removes leftover Windows Installer registration for those products and the MSI `UpgradeCode`. It touches only 7ZLAF Studio entries, identified by `UpgradeCode`, or by product name plus the publisher `TenPandaBNM`.
- Log: `%TEMP%\7zlaf-uninstall.log`. Exit code `0` = clean, `1` = failure, `3010` = clean after a restart.
- It is a cleanup utility, not an installer: Windows releases remain **MSI-only** (never Burn `Setup.exe`).

Details are in [WINDOWS_BUILD.md](../packaging/windows/WINDOWS_BUILD.md#cleanup-utility-7zlaf-studio-uninstallps1).

---

## Linux Build & Flatpak (`0.0.7.0-b4`)

To compile the native C11/C++23 + Slint Linux binaries (`build/7zlaf-studio` and `build/7zlaf-cli`) on x86_64 Linux:
1. Install CMake >= 3.22, Ninja, GCC 14/15 or Clang 18+, Rust (`rustup`) or an installed Slint CMake package, Slint/X11 deps (`libfontconfig1-dev`, `libfreetype-dev`, `libxkbcommon-dev`, `libxkbcommon-x11-dev`, `libxcb-*-dev`, `libx11-dev`), ALSA headers (`libasound2-dev`), and `libcurl` (`libcurl4-openssl-dev`).
2. From the repository root, run:
   ```sh
   python3 scripts/build.py --ui slint --test
   ```

Slint Studio builds target Wayland/X11 via the Slint/winit stack. On a **fresh Linux install** (when `settings.json` has no prior keys and `setup/initial_setup_completed` is unset), first-run setup still configures the default rip/conversion output folder, color theme, V6 encoder mode, CD auto-load and online HTTPS TOC lookup, and optional user `~/.local/share` `.desktop` + `.7ZLAF` MIME integration. Existing installations with saved `QSettings` or `settings.json` keys migrate without overwriting preferences.

From `0.0.7.0-b1` onwards, Linux releases are **Flatpak-only**: each release publishes `packaging/linux/dist/7ZLAF-Studio-0.0.7.0-b4-x86_64.flatpak` and `7ZLAF-Studio-Uninstall.sh` (no `.AppImage` release asset). The `packaging/linux/build_linux_flatpak.sh` script (targeting `org.freedesktop.Platform` `25.08` with the Rust SDK extension, Rust >= 1.95 for Slint; release builds use pre-staged Slint `release/1`; the codec is vendored under `third_party/pandaco-lzma`) packages the native C11/C++23 `build/7zlaf-studio` and `build/7zlaf-cli` binaries along with the project `LICENSE.txt` (MIT), `NOTICE.txt` caveats, and third-party licence notices (`Slint-Royalty-Free-2.0.txt`, `SVGRepo-Orchid-MIT.txt`, `libbamboozmr-MIT.txt`, `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`, `lfreist-hwinfo-MIT.txt`, `PCI-IDS-LICENSE.txt`, and `pci.ids-source.txt`) into `packaging/linux/dist/7ZLAF-Studio-0.0.7.0-b4-x86_64.flatpak`. `packaging/linux/build_linux_appimage.sh` remains in-tree as an unshipped script. Retired `legacy/linux_portable/` and `legacy/archives/` binary trees have been removed from the branch; see [docs/licensing/LICENSE_REVIEW.md](licensing/LICENSE_REVIEW.md).

### Uninstalling or clearing leftovers (`7ZLAF-Studio-Uninstall.sh`)

`7ZLAF-Studio-Uninstall.sh` is the Linux counterpart of `7ZLAF-Studio-Uninstall.ps1`. It removes 7ZLAF Studio from your account whether it came from the Flatpak, an AppImage, or both, and clears the menu entries and file associations that outlive a deleted AppImage.

- From `0.0.7.0-b1` onwards, Linux releases ship it as a standalone release asset next to the Flatpak (`7ZLAF-Studio-Uninstall.sh`). The Flatpak sandbox cannot uninstall itself, so Flatpak users run the release asset. Legacy AppImage cleanup (`--remove-appimages` / `--purge`) is retained for earlier installs (`<= 0.0.6.2-b5` and `v0.0.6.1`, where the script was also bundled inside the AppImage as `--uninstall`).
- Run it as your normal user: `bash 7ZLAF-Studio-Uninstall.sh`. In a terminal (without `--yes`, `--dry-run`, or `--no-ui`), it automatically opens a built-in DOS-style keyboard menu rendered in pure Bash + ANSI (matching `7zlaf-cli shell` and `7ZLAF-Studio-Uninstall.ps1`: blue panels, double-line borders, yellow headings, cyan selection bar, grey status bar, with ASCII fallback and colour disabled when `NO_COLOR` is set or `TERM=dumb`) showing what was found with single-key shortcuts (`1`–`3` to toggle AppImages, saved settings, or dry-run test mode, `A` for all, `R` to reset, `L` to preview the exact file list, `U`/Enter to uninstall, `F1`/`?` help, `Q`/Esc/`F10` to cancel). Use `--ui`/`--tui` to force the menu, `--no-ui`/`--cli` (or `--yes` / `--dry-run`) for plain CLI/scripted use, `--remove-appimages` and/or `--remove-settings` to also delete those, and `--purge` for both.
- Log: `${TMPDIR:-/tmp}/7zlaf-uninstall.log`. Exit code `0` = clean, `1` = failure, `2` = bad arguments or no terminal to confirm on (use `--yes`).

| Package | Removed by default | Removed only with `--purge` (or the specific flag) |
|---|---|---|
| Flatpak | `com.github.TenPandaBNM.ZLAFStudio` and its `.Locale`/`.Debug` extensions from the user and system installations, plus the `zlafstudio-origin` remote a bundle install creates | `~/.var/app/com.github.TenPandaBNM.ZLAFStudio` (`--remove-settings`) |
| AppImage | Menu entries written by first-run setup, AppImageLauncher, Gear Lever or by hand (`~/.local/share/applications`, `~/Desktop`, `~/.config/autostart`, `/usr/local/share/applications`); the `.7ZLAF` MIME package; 7ZLAF Studio icons; 7ZLAF Studio lines in `mimeapps.list` | AppImages those menu entries start (anywhere under your home), `*7zlaf*.AppImage` in `~/Applications`, `~/AppImages`, `~/.local/bin`, `~/bin`, `/opt` and `/usr/local/bin`, and symlinks to them (`--remove-appimages`) |
| Both | — | `~/.config/7zlaf` (`settings.json`), legacy `~/.config/7ZLAF Studio`, and `7zlaf`/`7ZLAF Studio`/`7zlaf-studio`/app-ID folders under `~/.local/share`, `~/.cache` and `~/.local/state` (`--remove-settings`) |

Safety rules:

- Flatpak refs must be exactly `com.github.TenPandaBNM.ZLAFStudio` or one of its `com.github.TenPandaBNM.ZLAFStudio.*` extensions. Shared runtimes such as `org.freedesktop.Platform` are kept; run `flatpak uninstall --unused` yourself if you want them gone. An origin remote is deleted only when no other app was installed from it.
- A menu entry is removed only when it is identified as 7ZLAF Studio: its `Name`, `StartupWMClass` or `Icon` matches, or it launches a `*7zlaf*.AppImage`. A file that merely has "7zlaf" in its name is kept.
- An AppImage is deleted only if it carries the AppImage ELF signature and lives under your home, `/opt` or `/usr/local`. Edited `mimeapps.list` files are backed up to `${TMPDIR:-/tmp}/7zlaf-uninstall-backup.*` first. Music and other output files are never touched.
- The system Flatpak installation and files under `/opt` and `/usr/local` need root. Flatpak asks for your password, or you can run the tool with `sudo`, which still cleans the account that invoked `sudo`.

Removing an AppImage's menu entry also removes the tool's record of where that AppImage lives. To delete a registered AppImage outside the folders listed above (for example `~/Downloads`), use `--purge` in the same run, or delete the file yourself; the tool prints its path under "Kept".
