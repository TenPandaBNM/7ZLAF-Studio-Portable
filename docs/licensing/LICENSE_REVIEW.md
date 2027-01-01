# Licensing and distribution assessment (`0.0.6.1-beta7` remediation update)

**Updated:** 2026-12-09 (superseding the preliminary 2026-12-03 pre-C++23 / pre-Android baseline on branch `7ZLAF-in-C-Major`). **Status:** post-remediation technical inventory; not legal advice or a substitute for qualified legal counsel.

---

## Executive summary

All technical third-party binary and copyleft dependency blockers identified in the 2026-12-03 audit have been remediated on `7ZLAF-in-C-Major`:

1. **Unredistributable Linux `ffmpeg.bin` & unaudited binary bundles removed from Git (`git rm`):**
   - `legacy/linux_portable/` (which contained `bin/ffmpeg.bin` compiled with `--enable-gpl --enable-nonfree --enable-libfdk-aac`, `libfdk-aac.so.2`, `libx264.so.165`, `libx265.so.217`, 348 unaudited `.so` libraries, and the tracked `mutagen-1.48.1` GPL wheel) and `legacy/archives/*.7z` (~180 MB of unaudited portable `.7z` archives) have been removed from Git tracking.
   - `packaging/linux/build_linux_flatpak.sh`, `packaging/linux/build_linux_appimage.sh`, and `packaging/linux/linux-flatpak.yaml` now package only the native C11/C++23 `7zlaf-studio` and `7zlaf-cli` binaries against `org.kde.Platform` `6.11` (Wayland; SDK `org.kde.Sdk//6.11`) and stage complete third-party license notices under `/app/share/licenses/com.github.TenPandaBNM.ZLAFStudio/` and `/usr/share/licenses/7zlaf-studio/`.
2. **GPL-2.0+ `Mutagen` and Python wheel stack eliminated from desktop builds:**
   - Replaced in-process by the first-party C++23 multi-format tagger (`src/media_tags.cpp`) and OS-native Windows Media Foundation (`src/audio_decode_any.cpp`). CPython, PyInstaller, PySide6/shiboken, NumPy/OpenBLAS/LAPACK, `soundfile`/`libsndfile`, `sounddevice`/PortAudio, Pillow, and ModernGL are no longer used or distributed in `0.0.6.1-beta7`.
3. **GPL-3.0 `Qt6VirtualKeyboard` & DirectX Shader Compiler (`dxcompiler.dll` / `dxil.dll`) excluded; Qt 6 LGPL-3.0 notices & SPDX manifests bundled:**
   - `scripts/build.py` passes `--no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler` to `windeployqt.exe`; `packaging/windows/build_msi.ps1` excludes `Qt6VirtualKeyboard` and `dxcompiler.dll`/`dxil.dll`, and stages `NOTICE.txt`, verbatim `LGPL-3.0.txt`, verbatim `GPL-3.0.txt`, `Qt6-LGPL-NOTICE.txt` (relinking & Qt 6.12.1 source notice), `qtbase-6.12.1.spdx`, `qtimageformats-6.12.1.spdx`, `qtsvg-6.12.1.spdx`, `qttranslations-6.12.1.spdx`, `libbamboozmr-MIT.txt`, `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`, `lfreist-hwinfo-MIT.txt`, `PCI-IDS-LICENSE.txt`, and `pci.ids-source.txt` into `licenses\`, verified automatically by `packaging/windows/test_msi.ps1`.
4. **Android `ffmpeg-kit-min` (18 LGPLv3 `.so` libraries) eliminated from the APK:**
   - `dev.ffmpegkit-maintained:ffmpeg-kit-min:8.1.7` and `com.arthenica:smart-exception-java:0.2.1` have been removed from `android/gradle/libs.versions.toml` and `android/app/build.gradle.kts`.
   - `StandardAudioDecoder.kt` and `UncompressedAudioReader.kt` decode WAV, AIFF/AIFC, and CAF directly in Kotlin and use Android's built-in framework `MediaExtractor`, `MediaCodec`, and `MediaMetadataRetriever` for FLAC (including 24-bit), MP3, M4A/AAC, Ogg Vorbis, and Opus.
   - The rebuilt `android/dist/7ZLAF-Player-V0.0.0.5-a.apk` contains **zero** FFmpeg/LGPL/GPL `.so` files (only AndroidX's Apache-2.0 `libandroidx.graphics.path.so`, `0BSD` `org.tukaani:xz:1.12`, and Apache-2.0 AndroidX/Compose/Media3/Kotlin bytecode, with `assets/OPEN_SOURCE_LICENSES.txt` bundled).

---

## Current dependency & compliance posture

| Artifact | Third-party runtime dependencies | Bundled notices & verification |
|---|---|---|
| **Windows x64 MSI** (`7ZLAF-Studio-0.0.6.1-beta7-x64.msi`) | First-party: `MIT` (`LICENSE`). Static: `libbamboozmr` 0.1.0 vendored (`MIT` + Public-Domain LZMA SDK 26.07 core), `lfreist/hwinfo` 2.0.0 (`MIT`) + PCI IDs (`BSD-3-Clause`). Dynamic: Qt 6 (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg` & standard plugins under `LGPL-3.0`; latest available Qt 6 SDK recommended, currently Qt 6.12.1 on Windows). | `licenses\` includes `LICENSE.txt`, `NOTICE.txt`, `LGPL-3.0.txt`, `GPL-3.0.txt`, `Qt6-LGPL-NOTICE.txt`, `qt*-*.spdx`, `libbamboozmr-MIT.txt`, `lzma-sdk-26.07-PUBLIC-DOMAIN.txt`, `lfreist-hwinfo-MIT.txt`, `PCI-IDS-LICENSE.txt`, `pci.ids-source.txt`. Enforced by `packaging/windows/test_msi.ps1` and `scripts/audit_artifacts.py`. |
| **Linux x86_64 Flatpak & AppImage** (`packaging/linux/`) | Static: `libbamboozmr` 0.1.0 vendored (`MIT` + Public-Domain LZMA SDK 26.07 core), `lfreist/hwinfo` 2.0.0 (`MIT`) + PCI IDs (`BSD-3-Clause`). Dynamic: `org.kde.Platform` `6.11` (release Flatpak) or latest Wayland Qt 6 (`LGPL-3.0`), ALSA (`libasound.so.2`), `libcurl`. | `/app/share/licenses/com.github.TenPandaBNM.ZLAFStudio/` (Flatpak) and `/usr/share/licenses/7zlaf-studio/` (AppImage, including Qt SPDX + bundled system-lib copyright texts) stage the full license bundle; Wayland-only policy enforced by `test_wayland_launcher.sh`. |
| **Android APK** (`7ZLAF-Player-V0.0.0.5-a.apk`) | `org.tukaani:xz:1.12` (`0BSD`), AndroidX / Jetpack Compose / Media3 / Kotlin (`Apache-2.0`). | `assets/OPEN_SOURCE_LICENSES.txt` and updated in-app About dialog; verified via `scripts/audit_artifacts.py` (`0` unresolved `needs-review` rows). |

---

## Remaining non-code / maintainer decisions before public release

1. **Root `LICENSE` (MIT) and `NOTICE` caveats applied:**
   - First-party code, scripts, documentation, and original visual assets are published under the root `MIT License` (`LICENSE`, staged as `licenses/LICENSE.txt`), with explicit third-party, LGPL-3.0 Qt 6 dynamic-linking (optional dual-track), OS runtime, online metadata/artwork service, and historical-commit / removed-prototype (`mutagen` GPL-2.0+) caveats documented in `NOTICE`, `README.md`, and every in-app About disclosure. The former `legacy/` tree was deleted in Phase 5.4.
2. **Online metadata & cover-art service terms:**
   - Review Apple iTunes Search API promotional-content terms (particularly regarding downloading/embedding album artwork), MusicBrainz CC0 core vs CC BY-NC-SA non-core fields, Cover Art Archive per-image copyright, the Discogs API Terms of Use (attribution "Data provided by Discogs" with a release link is shown in Manual online search; the non-affiliation / Zink Media trademark notice is in About, Settings > Metadata and NOTICE; Discogs cover images are Restricted Data and may be embedded into user output when applied), and CUETools DB (`https://db.cue.tools`; parity via `https://s3.amazonaws.com/p.cuetools.net/<id>`) service terms for your intended distribution model.
3. **Historical Git commits & prior releases:**
   - `git rm` removed `legacy/linux_portable/` and `legacy/archives/` from `HEAD` and future branch snapshots, but earlier Git commits and previously published GitHub Releases still retain historical blobs unless rewritten (`git filter-repo`) or withdrawn out-of-band.
4. **Repeatable per-release audit gate:**
   - Run `python scripts/audit_artifacts.py` and `packaging/windows/test_msi.ps1` on every release candidate to refresh `docs/audits/{apk_audit,android_audit,native_lib_audit}.csv` and confirm zero unexpected copyleft or unattributed binaries enter any package.
5. **In-product licence disclosure (implemented for every build):**
   - **Windows and Linux Qt Studio:** `Settings > About 7ZLAF Studio` shows a Licences section (summary from `zlaf_license_notice()` in `src/license_notice.cpp`) and a `View full licence texts...` viewer with `LICENSE` (MIT), `NOTICE` caveats, the Qt 6 LGPL notice, LGPL-3.0, GPL-3.0, 0BSD, MIT and BSD-3-Clause texts embedded in the executable (`apps/studio/zlaf_qt_resources.qrc`). `--self-test` fails if the disclosure or any bundled text is missing.
   - **CLI:** `7zlaf-cli licenses` (also `version` / `--version`) prints the same notice; the usage text points to it.
   - **Android:** the About dialog lists the licences and a `Licences` button shows `assets/OPEN_SOURCE_LICENSES.txt` (`AboutLicensesTest` verifies the content).

See `LICENSE_COMPATIBILITY_MATRIX.md`, `THIRD_PARTY_LICENSES.md`, `MISSING_LICENSE_WARNINGS.md`, and `docs/audits/*.csv`.
