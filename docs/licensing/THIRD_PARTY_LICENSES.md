# Third-party licence inventory (`0.0.6.1-beta1-cpp` & Android `0.0.0.2-a`)

Updated 2026-12-09 following the C11/C++23 desktop rewrite, Linux packaging cutover, removal of `legacy/linux_portable` and `legacy/archives`, and removal of `ffmpeg-kit-min` on Android. Complete upstream texts and SPDX manifests are staged directly into build outputs by `scripts/build.py`, `packaging/windows/build_msi.ps1`, `packaging/linux/build_linux_{flatpak,appimage}.sh`, and `android/app/src/main/assets/OPEN_SOURCE_LICENSES.txt`.

| Component | License | Artifact scope & staged attribution files |
|---|---|---|
| Tukaani `liblzma` (`v5.8.1`) | `0BSD` (Zero-Clause BSD) | Statically compiled into `7zlaf_core` / `7zlaf_static`. Staged as `licenses/liblzma-COPYING.0BSD.txt` in Windows MSI and Linux packages. |
| `lfreist/hwinfo` (`2.0.0`) & PCI IDs | `MIT` + `BSD-3-Clause` | Statically linked into `7zlaf_core` / `7zlaf_static`. Staged as `licenses/lfreist-hwinfo-MIT.txt`, `licenses/PCI-IDS-LICENSE.txt`, and `licenses/pci.ids-source.txt` in Windows MSI and Linux packages. |
| Qt 6.8 C++ Framework (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg` & standard plugins) | `LGPL-3.0-only` / `LGPL-3.0-or-later` (+ permissive embedded third-party notices in SPDX) | Dynamically linked shared libraries (`Qt6*.dll` on Windows; `org.kde.Platform` `6.8` / host `libQt6*.so.6` on Linux Wayland). `Qt6VirtualKeyboard`, `dxcompiler.dll`, and `dxil.dll` are excluded. Staged with `licenses/LGPL-3.0.txt`, `licenses/GPL-3.0.txt`, `licenses/Qt6-LGPL-NOTICE.txt`, and `licenses/qt{base,imageformats,svg,translations}-6.8.3.spdx`. |
| XZ for Java (`org.tukaani:xz:1.12`) | `0BSD` / Public Domain | Bundled in Android APK (`7ZLAF-Player-V0.0.0.2-a.apk`) for `.7ZLAF` v1–v5 and `7ZART` v1–v3 LZMA2 decoding. Attributed in `assets/OPEN_SOURCE_LICENSES.txt` and the in-app About dialog. |
| AndroidX, Jetpack Compose, Media3 & Kotlin Coroutines | `Apache-2.0` | Bundled in Android APK (including `libandroidx.graphics.path.so`, the sole native `.so` in the APK). Attributed in `assets/OPEN_SOURCE_LICENSES.txt` and the in-app About dialog. |
| JUnit 4 (`4.13.2`) & AndroidX Test | `EPL-1.0` / `Apache-2.0` | Unit/instrumented test scope only (`testImplementation` / `androidTestImplementation`); not packaged in the release APK. |
| WiX Toolset (`5.0.2` + `WixToolset.UI.wixext`) | `MS-RL` | Build tool used to compile the Windows x64 MSI wizard. |
| Windows & Linux System APIs | Platform / runtime terms | Windows WASAPI, Media Foundation, WinHTTP, DXGI, SPTD, and MSVC CRT; Linux Wayland, ALSA (`libasound.so.2`), `libcurl`, and `SG_IO` (not bundled in the repository). |
| Online Metadata & Artwork Services | Provider-specific API & content terms | Opt-in HTTPS queries (`src/online_lookup.cpp`) to MusicBrainz (CC0 core / CC BY-NC-SA non-core), Cover Art Archive (image-specific copyright), Apple iTunes Search API (promotional terms), and CUETools DB (`db.cuetools.net`). |

For machine-verified per-binary hashes, PE/ELF imports, and Gradle coordinates, see `docs/audits/apk_audit.csv`, `docs/audits/android_audit.csv`, `docs/audits/native_lib_audit.csv`, `docs/audits/DEPENDENCY_LICENSE_INVENTORY.csv`, and `docs/audits/NATIVE_BINARY_LICENSE_INVENTORY.csv` (regenerated via `python scripts/audit_artifacts.py`).
