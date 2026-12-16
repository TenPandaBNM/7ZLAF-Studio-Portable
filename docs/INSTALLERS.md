# Installer Builds (`0.0.6.1-beta5`)

Starting in `0.0.6.1-beta2-cpp` and enhanced in `0.0.6.1-beta5` (see [ADR-001](adr/ADR-001-desktop-ui-toolkit.md)), the primary desktop application is a 100% native C11/C++23 executable (`apps/studio/` over toolkit-free `zlaf_studio_logic` + `zlaf_studio_platform`, using statically linked `BSD-2-Clause` **Ultimate++ `v2026.1`** on Windows x64 and dynamically linked `LGPL-3.0` **Qt 6 native Wayland** on Linux x86_64) linked in-process against `lib7zlaf` (`7zlaf_core.dll` / `lib7zlaf_core.so` from `include/` and `src/`), with zero Python, PyInstaller, PySide6, NumPy, SciPy, OpenBLAS, GPL Mutagen, PortAudio, or Tcl/Tk runtime dependencies:

- `CMakeLists.txt`, `cmake/UppGui.cmake`, `include/`, `src/`, `apps/` — C11/C++23 `lib7zlaf` core, decoupled `zlaf_studio_logic` + `zlaf_studio_platform`, Windows Ultimate++ & Linux Qt 6 `7ZLAF-Studio` frontends (`-DZLAF_STUDIO_UI=auto|upp|qt|win32`), and `7zlaf-cli`
- `assets/` — Icons (`7zlaf-studio.ico`, `7zlaf-studio-icon.png`, `7zlaf-studio-icon-512.png`), `default-album-art.png`, and `full-changelog.html`
- `third_party/` — Vendored minimal `BSD-2-Clause` Ultimate++ `v2026.1` packages (`third_party/upp/uppsrc/`), pinned MIT `lfreist/hwinfo` 2.0.0 CMake builder (`third_party/hwinfo/`), and third-party license notices (`third_party/licenses/`)
- `packaging/windows/` — WiX v5 x64 MSI pipeline (`build_msi.ps1`, `build_msi.wxs`, `installer_ui.wxs`, `test_msi.ps1`, `WINDOWS_BUILD.md`)
- `packaging/linux/` — Native-Wayland Flatpak & AppImage packaging (`build_linux_flatpak.sh`, `build_linux_appimage.sh`, `linux-flatpak.yaml`)
- `scripts/build.py` — Unified CMake + Ninja + `hwinfo` (`--ui auto|upp|qt|win32`) builder and CTest runner

Following `0.0.6.0-rc1`, Windows MSI, Linux Flatpak, and Linux AppImage installers package **only** the Qt 6 Studio interface (retiring the legacy Tk/X11 UI and the separate `Qt Preview` subfolder/shortcut).

---

## Windows MSI (`0.0.6.1-beta5`, run from `packaging\windows\`)

1. Install CMake >= 3.22, Ninja, and Visual Studio 2022/2026 C++ build tools + Windows SDK (no Qt SDK is required for the default Windows Ultimate++ build; an optional Qt 6 MSVC x64 SDK is only needed when testing `--ui qt`).
2. From the repository root, build and verify the native C11/C++23 + Ultimate++ suite:
   ```powershell
   python scripts\build.py --test
   ```
   This builds `third_party/hwinfo/prebuilt` (if not yet cached), compiles `7zlaf_core.dll`, single-executable Ultimate++ `7ZLAF-Studio.exe`, and `7zlaf-cli.exe` into `build\`, and runs `test_lib7zlaf`, `test_studio_logic`, and `test_7zlaf_studio_gui` via CTest.
3. Install WiX Toolset CLI 5.0.2 with `dotnet tool install --global wix --version 5.0.2`, then run `wix extension add WixToolset.UI.wixext/5.0.2` inside `packaging\windows`.
4. From `packaging\windows\`, run:
   ```powershell
   .\build_msi.ps1
   .\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi
   ```

The `0.0.6.1-beta5` MSI defaults to `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi`, with display name `7ZLAF Studio 0.0.6.1-beta5` and numeric MSI `ProductVersion` `0.6.13` (`0.0.6.1-beta4` used `0.6.12`, `0.0.6.1-beta3` used `0.6.11`, `0.0.6.1-beta2-cpp` used `0.6.10`, `0.0.6.1-beta1-cpp` used `0.6.9`, `0.0.6.0-rc1` used `0.6.8`, beta 7 used `0.6.7`, beta 6 used `0.6.6`, beta 5 used `0.6.5`, beta 4 used `0.6.4`, beta 3 used `0.6.3`, the beta 2 media hotfix used `0.6.2`, original beta 2 used `0.6.1`, and beta 1 used `0.6.0`), preserving `UpgradeCode` `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C` and `HKCU\Software\TenPandaBNM\7ZLAFStudio` preferences across upgrades.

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
| `DEFAULTCOLORTHEME` | `system` | Initial theme (`system`, `dark`, or `light`), seeded only when user `QSettings` has no saved theme |
| `DEFAULTENCODERMODE` | `v6_standard` | Initial lossless encoder (`v6_standard`, `v6_potato`, `v6_high`, `v6_experimental`, or `classic`), seeded only when unset |
| `DEFAULTCDAUTOLOAD` | `1` | Initial automatic CD queue load toggle (`1` or `0`; never auto-plays), seeded only when unset |
| `DEFAULTONLINEART` | `1` | Initial automatic HTTPS CD TOC metadata/cover-art lookup (`1` or `0`), seeded only when unset |

See [packaging/windows/WINDOWS_BUILD.md](../packaging/windows/WINDOWS_BUILD.md).

---

## Linux Build, Flatpak & AppImage (`0.0.6.1-beta5`)

To compile the unified native C11/C++23 + Ultimate++ Linux binaries (`build/7zlaf-studio` and `build/7zlaf-cli`) on x86_64 Linux:
1. Install CMake >= 3.22, Ninja, GCC 14/15 or Clang 18+, GTK3 / X11 / Fontconfig / Freetype headers (`libgtk-3-dev`, `libgdk-pixbuf-2.0-dev`, `libfreetype-dev`, `libfontconfig1-dev`, `libpng-dev`, `zlib1g-dev`, `libx11-dev`, `libxinerama-dev`, `libxrender-dev`, `libxft-dev`, `libxext-dev`), ALSA headers (`libasound2-dev`), and `libcurl` (`libcurl4-openssl-dev`).
2. From the repository root, run:
   ```sh
   python3 scripts/build.py --ui upp --test
   ```

Linux Ultimate++ builds prefer **Wayland** (`flagWAYLAND` / `GDK_BACKEND=wayland,x11`, including `gamescope --expose-wayland`) with automatic X11 fallback. On a **fresh Linux install** (when `settings.json` has no prior keys and `setup/initial_setup_completed` is unset), `7zlaf-studio` opens the one-time **Initial Linux Setup** dialog (`UppFirstRunSetupDialog`, also previewable manually via `--first-run-setup`) to configure the default rip/conversion output folder, color theme, V6 parallel lossless encoder mode, CD auto-load and online HTTPS TOC lookup, and optional user `~/.local/share` `.desktop` + `.7ZLAF` MIME integration. Existing Linux installations with saved `QSettings` (`~/.config/7ZLAF Studio/Qt Preview.conf`) or `settings.json` keys migrate seamlessly and skip the first-run dialog automatically on upgrade without overwriting user preferences.

The `packaging/linux/build_linux_flatpak.sh` (targeting `org.freedesktop.Platform` `24.08`; release builds compile offline inside `org.freedesktop.Sdk//24.08` with pre-staged `xz` `v5.8.5`) and `packaging/linux/build_linux_appimage.sh` scripts package the native C11/C++23 `build/7zlaf-studio` and `build/7zlaf-cli` binaries along with the project `LICENSE.txt` (MIT), `NOTICE.txt` caveats, and complete third-party license notices (`UltimatePP-BSD-2-Clause.txt`, `SVGRepo-Orchid-MIT.txt`, `liblzma-COPYING.0BSD.txt`, `lfreist-hwinfo-MIT.txt`, `PCI-IDS-LICENSE.txt`, and `pci.ids-source.txt`) into `packaging/linux/dist/7ZLAF-Studio-0.0.6.1-beta5-x86_64.flatpak` and `packaging/linux/dist/7ZLAF-Studio-0.0.6.1-beta5-x86_64.AppImage`. Retired `legacy/linux_portable/` and `legacy/archives/` binary trees have been removed from the branch; see [docs/licensing/LICENSE_REVIEW.md](licensing/LICENSE_REVIEW.md).
