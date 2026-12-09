# Installer Builds (`0.0.6.1-beta1-cpp`)

Starting in `0.0.6.1-beta1-cpp` (branch `7ZLAF-in-C-Major`), the primary desktop application is a 100% native C11/C++23 + Qt 6 Widgets executable (`apps/studio/`) linked in-process against `lib7zlaf` (`7zlaf_core.dll` / `lib7zlaf_core.so` from `include/` and `src/`), with zero Python, PyInstaller, PySide6, NumPy, SciPy, OpenBLAS, GPL Mutagen, PortAudio, or Tcl/Tk runtime dependencies:

- `CMakeLists.txt`, `include/`, `src/`, `apps/` — C11/C++23 `lib7zlaf` core, `7ZLAF-Studio` Qt 6 UI, and `7zlaf-cli`
- `assets/` — Icons (`7zlaf-studio.ico`, `7zlaf-studio-icon.png`), `default-album-art.png`, and `full-changelog.html`
- `third_party/` — Pinned MIT `lfreist/hwinfo` 2.0.0 CMake builder (`third_party/hwinfo/`) and `0BSD` `liblzma` license notice (`third_party/licenses/`)
- `packaging/windows/` — WiX v5 x64 MSI pipeline (`build_msi.ps1`, `build_msi.wxs`, `installer_ui.wxs`, `test_msi.ps1`, `WINDOWS_BUILD.md`)
- `packaging/linux/` — Native-Wayland Flatpak & AppImage packaging (`build_linux_flatpak.sh`, `build_linux_appimage.sh`, `linux-flatpak.yaml`)
- `scripts/build.py` — Unified CMake + Ninja + `hwinfo` + `windeployqt` builder and CTest runner

Following `0.0.6.0-rc1`, Windows MSI, Linux Flatpak, and Linux AppImage installers package **only** the Qt 6 Studio interface (retiring the legacy Tk/X11 UI and the separate `Qt Preview` subfolder/shortcut).

---

## Windows MSI (`0.0.6.1-beta1-cpp`, run from `packaging\windows\`)

1. Install CMake >= 3.22, Ninja, Visual Studio 2022/2026 C++ build tools + Windows SDK, and official Qt 6.8+ MSVC x64 (`qtbase`, `qtimageformats`, `qtsvg`; auto-detected from `QT_ROOT_DIR`, `CMAKE_PREFIX_PATH`, `F:\Qt`, or `C:\Qt`).
2. From the repository root, build and verify the native C11/C++23 + Qt 6 suite:
   ```powershell
   python scripts\build.py --test
   ```
   This builds `third_party/hwinfo/prebuilt` (if not yet cached), compiles `7zlaf_core.dll`, `7ZLAF-Studio.exe`, and `7zlaf-cli.exe` into `build\`, deploys Qt 6 DLLs/plugins via `windeployqt.exe`, and runs both `test_lib7zlaf` and `test_7zlaf_studio_gui` via CTest.
3. Install WiX Toolset CLI 5.0.2 with `dotnet tool install --global wix --version 5.0.2`, then run `wix extension add WixToolset.UI.wixext/5.0.2` inside `packaging\windows`.
4. From `packaging\windows\`, run:
   ```powershell
   .\build_msi.ps1
   .\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi
   ```

The `0.0.6.1-beta1-cpp` MSI defaults to `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi`, with display name `7ZLAF Studio 0.0.6.1-beta1-cpp` and numeric MSI `ProductVersion` `0.6.9` (`0.0.6.0-rc1` used `0.6.8`, beta 7 used `0.6.7`, beta 6 used `0.6.6`, beta 5 used `0.6.5`, beta 4 used `0.6.4`, beta 3 used `0.6.3`, the beta 2 media hotfix used `0.6.2`, original beta 2 used `0.6.1`, and beta 1 used `0.6.0`), preserving `UpgradeCode` `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C` and `HKCU\Software\TenPandaBNM\7ZLAFStudio` directory preferences. See [packaging/windows/WINDOWS_BUILD.md](../packaging/windows/WINDOWS_BUILD.md).

---

## Linux Native Wayland Build, Flatpak & AppImage (`0.0.6.1-beta1-cpp`)

To compile the native C11/C++23 + Qt 6 Linux binaries (`build/7zlaf-studio` and `build/7zlaf-cli`) on x86_64 Linux:
1. Install CMake >= 3.22, Ninja, GCC 14/15 or Clang 18+, Qt 6 Widgets + Wayland development packages (`qt6-base-dev`, `qt6-wayland`, `qt6-svg-dev`, `qt6-image-formats-plugins`), ALSA headers (`libasound2-dev`), and `libcurl` runtime (`libcurl4`).
2. From the repository root, run:
   ```sh
   python3 scripts/build.py --test
   ```

Linux Qt builds target **native Wayland only** (`QT_QPA_PLATFORM=wayland` / `wayland-egl`, including `gamescope --expose-wayland`); X11 and XWayland (`xcb`) fallback is refused at startup. The `packaging/linux/build_linux_flatpak.sh` and `packaging/linux/build_linux_appimage.sh` scripts output `packaging/linux/dist/7ZLAF-Studio-0.0.6.1-beta1-cpp-x86_64.flatpak` and `packaging/linux/dist/7ZLAF-Studio-0.0.6.1-beta1-cpp-x86_64.AppImage` by default. Before distributing any legacy Linux bundle incorporating files from `legacy/linux_portable/`, review and remediate the FFmpeg licensing gate documented in [docs/licensing/LICENSE_REVIEW.md](licensing/LICENSE_REVIEW.md).
