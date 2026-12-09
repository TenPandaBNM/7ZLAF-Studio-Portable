# Windows Build (`0.0.6.1-beta1-cpp` Native C11/C++23 + Qt 6)

## Primary Native C++23 Build (`CMakeLists.txt` + `scripts/build.py`)

`0.0.6.1-beta1-cpp` compiles `7ZLAF Studio` directly to native x64 C11/C++23 binaries using MSVC, CMake >= 3.22, Ninja, and Qt 6.8+ (`qtbase`, `qtimageformats`, `qtsvg`), eliminating Python, PyInstaller, PySide6, NumPy, OpenBLAS, GPL Mutagen, PortAudio, and Tcl/Tk from the desktop runtime:

1. From the repository root, run:
   ```powershell
   python scripts\build.py --test
   ```
   `scripts\build.py` auto-discovers Visual Studio / BuildTools (`F:\BuildTools` or standard Program Files paths), Windows SDK headers/libs, CMake/Ninja, and Qt 6 (`QT_ROOT_DIR`, `CMAKE_PREFIX_PATH`, `F:\Qt`, or `C:\Qt`), builds `third_party\hwinfo\prebuilt` if not yet staged, compiles the root `CMakeLists.txt` project into `build\`, runs `windeployqt.exe`, and executes CTest (`test_lib7zlaf` and `test_7zlaf_studio_gui`).
2. Build outputs are written to `build\`:
   - `7ZLAF-Studio.exe` — Native C++23 Qt 6 Widgets desktop application (`0.0.6.1-beta1-cpp`)
   - `7zlaf_core.dll` — In-process C11/C++23 codec, WASAPI, Media Foundation, tagger, WinHTTP strict-TLS, `0BSD` `liblzma`, & `MIT` `lfreist/hwinfo`
   - `7zlaf-cli.exe` — Command-line encoder, decoder, tagger & budget inspector

Keep `7ZLAF-Studio.exe`, `7zlaf_core.dll`, and the deployed Qt 6 DLL/plugin folders together when running portably.

> **Runtime Prerequisite:** `7ZLAF-Studio.exe` (`/MD`) and the dynamically linked Qt 6 shared libraries require the **Microsoft Visual C++ 2015–2022 Redistributable (x64)** (`MSVCP140.dll`, `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`) on clean Windows installations where the VC++ runtime is not already installed.

---

## MSI Build and Folders (`0.0.6.1-beta1-cpp`, numeric `ProductVersion` `0.6.9`)

Build `build\7ZLAF-Studio.exe` first with `python scripts\build.py --test`. `packaging\windows\build_msi.ps1` stages a clean release directory (`packaging\windows\build\msi-stage`) containing only `7ZLAF-Studio.exe`, `7zlaf_core.dll`, `7zlaf-cli.exe`, deployed LGPLv3 Qt 6 runtime files (excluding GPL-only `Qt6VirtualKeyboard` and DirectX shader compilers `dxcompiler.dll`/`dxil.dll`), `full-changelog.html`, `default-album-art.png`, and complete third-party license notices and Qt 6 SPDX manifests (`NOTICE.txt`, `LGPL-3.0.txt`, `GPL-3.0.txt`, `Qt6-LGPL-NOTICE.txt`, `qtbase-*.spdx`, `qtimageformats-*.spdx`, `qtsvg-*.spdx`, plus `qttranslations-*.spdx` if Qt translations are deployed, `liblzma-COPYING.0BSD.txt`, `lfreist-hwinfo-MIT.txt`, `PCI-IDS-LICENSE.txt`, `pci.ids-source.txt`).

With WiX CLI 5.0.2 installed, run from `packaging\windows`:
```powershell
wix extension add WixToolset.UI.wixext/5.0.2
.\build_msi.ps1
.\test_msi.ps1 -MsiPath .\dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi
```

The default output is `packaging\windows\dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi` (`ProductName`: `7ZLAF Studio 0.0.6.1-beta1-cpp`, numeric `ProductVersion`: `0.6.9`, `UpgradeCode`: `6C9F0F19-76AF-4B10-8AE5-14654E2CB56C`). `build_msi.ps1` automatically detects portable `.NET` installations (such as `F:\dotnet`) as well as `C:\Program Files\dotnet` when invoking `wix.exe`.

The interactive installer includes pages for `INSTALLFOLDER`, `OUTPUTFOLDER`, shortcuts & Windows shell/CLI integration (`InstallOptionsDlg`), initial Studio defaults (`StudioDefaultsDlg`), and an optional `"Launch 7ZLAF Studio"` checkbox on `ExitDialog`. Unattended installation supports all public properties:
```powershell
msiexec /i "7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi" /qn `
  INSTALLFOLDER="C:\Apps\7ZLAF" `
  OUTPUTFOLDER="D:\Audio Output" `
  STARTMENUSHORTCUT=1 DESKTOPSHORTCUT=0 ASSOCIATE7ZLAF=1 EXPLORERCONTEXTMENU=1 `
  INSTALLCLI=1 ADDCLIPATH=1 `
  DEFAULTCOLORTHEME=dark DEFAULTENCODERMODE=v6_high DEFAULTCDAUTOLOAD=1 DEFAULTONLINEART=1
```
