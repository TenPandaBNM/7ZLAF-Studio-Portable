# Windows Build (`0.0.6.1-beta5` Native C11/C++23 + Slint / Ultimate++)

## Primary Native C++23 Build (`CMakeLists.txt` + `scripts/build.py`)

`0.0.6.1-beta5` compiles `7ZLAF Studio` on Windows to native x64 C11/C++23 binaries using MSVC, CMake >= 3.22, and Ninja. The **default ship UI target is Slint** under Royalty-Free Desktop 2.0 ([ADR-002](../../docs/adr/ADR-002-slint-desktop-ui.md)) when Slint is installed or `rustc`+`cargo` are available for FetchContent; otherwise `auto` falls back to vendored **Ultimate++ (`v2026.1`, `BSD-2-Clause`)**. Dual-track `--ui qt` / `--ui upp` remain available. Windows releases stay **MSI-only** (`*-x64.msi`).

1. From the repository root, run:
   ```powershell
   python scripts\build.py --ui slint --test
   # or: python scripts\build.py --test   # auto → slint when Rust/Slint available, else upp
   ```
   Prerequisites for `--ui slint`: Rust (`rustup`) **or** a preinstalled Slint CMake package on `CMAKE_PREFIX_PATH`. `scripts\build.py` auto-discovers Visual Studio / BuildTools, Windows SDK, CMake/Ninja, builds `third_party\hwinfo\prebuilt` if needed, and runs CTest (`test_lib7zlaf`, `test_studio_logic`, `test_7zlaf_studio_gui`).
2. Build outputs are written to `build\`:
   - `7ZLAF-Studio.exe` — C++23 Studio shell over toolkit-free `zlaf_studio_logic` (Slint RF scaffold or Ultimate++)
   - `7zlaf_core.dll` — In-process C11/C++23 codec, WASAPI, Media Foundation, tagger, WinHTTP strict-TLS, `0BSD` `liblzma`, & `MIT` `lfreist/hwinfo`
   - `7zlaf-cli.exe` — Command-line encoder, decoder, tagger & budget inspector
   - Slint builds also stage `slint*.dll` next to the exe and `licenses/Slint-Royalty-Free-2.0.txt` (AboutSlint required in Settings/About)

Keep `7ZLAF-Studio.exe` and `7zlaf_core.dll` together when running portably. Ultimate++ builds need **no** `Qt6*.dll` / `platforms\qwindows.dll`; Slint builds need their runtime DLLs alongside the exe.

> **Runtime Prerequisite:** `7ZLAF-Studio.exe` and `7zlaf_core.dll` (`/MD`) require the **Microsoft Visual C++ 2015–2022 Redistributable (x64) 14.44+** (`MSVCP140.dll`, `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`) on clean Windows installations where the VC++ runtime is not already installed. Document that redistributable as a prerequisite for MSI users (download from Microsoft: `https://aka.ms/vs/17/release/vc_redist.x64.exe`).
>
> **GitHub / end-user Windows releases ship the per-user `.msi` only.** Do not build, upload, or recommend the WiX Burn **Setup.exe** bootstrapper (`build_setup.ps1`) unless explicitly requested. `build_setup.ps1` remains in-tree for optional local use when someone asks for Burn chaining of `VC_redist.x64.exe` before the MSI.

---

## MSI Build and Folders (`0.0.6.1-beta5`, numeric `ProductVersion` `0.6.13`)

Build `build\7ZLAF-Studio.exe` first with `python scripts\build.py --ui slint --test` (or `--ui upp`). `packaging\windows\build_msi.ps1` stages `packaging\windows\build\msi-stage` with `7ZLAF-Studio.exe`, `7zlaf_core.dll`, `7zlaf-cli.exe`, assets, and license notices. Slint stages also include `slint*.dll` and `Slint-Royalty-Free-2.0.txt`; Ultimate++ stages include `UltimatePP-BSD-2-Clause.txt` and zero Qt DLLs. WiX `MajorUpgrade` removes older `Qt6*.dll` / `platforms\` when upgrading.

With WiX CLI 5.0.2 installed, run from `packaging\windows`:
```powershell
wix extension add WixToolset.UI.wixext/5.0.2
.\build_msi.ps1
.\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi
# Optional Burn bootstrapper (MSI + VC++ redistributable chain) — only when explicitly requested:
# .\build_setup.ps1 -AllowExeBundle
```

Outputs:
- `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi` — **release asset** per-user MSI (`ProductName`: `7ZLAF Studio 0.0.6.1-beta5`, numeric `ProductVersion`: `0.6.13`, `UpgradeCode`: `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C`)
- `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta5-x64-Setup.exe` — optional Burn bootstrapper (`UpgradeCode`: `A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473`); **not** uploaded to GitHub releases by default

### MSI UpgradeCode policy

The per-user MSI keeps a **single** product `UpgradeCode` (`6C9F0F19-76AF-4B10-8AE5-14654E2CB56C`) for the entire `0.0.6.x` Windows installer line. Do **not** invent a second MSI `UpgradeCode` for beta builds.

- Numeric MSI `ProductVersion` advances within that shared family (`0.6.0` … `0.6.13` for `0.0.6.1-beta5`; `0.0.6.1-beta4` used `0.6.12`, `0.0.6.1-beta3` used `0.6.11`, `0.0.6.1-beta2-cpp` used `0.6.10`). Windows Installer treats a higher `ProductVersion` with the same `UpgradeCode` as an in-place upgrade of older `0.6.x` installs (including earlier beta/RC packages).
- Saved `HKCU\Software\TenPandaBNM\7ZLAFStudio` preferences and the per-user install location are preserved across those upgrades because they stay on one upgrade family.
- The Burn `Setup.exe` bootstrapper uses a separate bundle `UpgradeCode` (`A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473`) only for bootstrapper chaining; it is not a second MSI product identity and must not be copied into `build_msi.wxs`.
- Introduce a new MSI `UpgradeCode` only if intentionally shipping a parallel, non-upgrading channel (for example a permanently side-by-side product). That is out of scope for the current beta line.

`build_msi.ps1` / `build_setup.ps1` automatically detect portable `.NET` installations (such as `F:\dotnet`) as well as `C:\Program Files\dotnet` when invoking `wix.exe`. `build_setup.ps1` downloads `https://aka.ms/vs/17/release/vc_redist.x64.exe` into `build\redist\` on first run (Microsoft redistributable; not MIT).

The interactive installer includes pages for `INSTALLFOLDER`, `OUTPUTFOLDER`, shortcuts & Windows shell/CLI integration (`InstallOptionsDlg`), initial Studio defaults (`StudioDefaultsDlg`), and an optional `"Launch 7ZLAF Studio"` checkbox on `ExitDialog`. Unattended installation supports all public properties:
```powershell
msiexec /i "7ZLAF-Studio-0.0.6.1-beta5-x64.msi" /qn `
  INSTALLFOLDER="C:\Apps\7ZLAF" `
  OUTPUTFOLDER="D:\Audio Output" `
  STARTMENUSHORTCUT=1 DESKTOPSHORTCUT=0 ASSOCIATE7ZLAF=1 EXPLORERCONTEXTMENU=1 `
  INSTALLCLI=1 ADDCLIPATH=1 `
  DEFAULTCOLORTHEME=dark DEFAULTENCODERMODE=v6_high DEFAULTCDAUTOLOAD=1 DEFAULTONLINEART=1
```
