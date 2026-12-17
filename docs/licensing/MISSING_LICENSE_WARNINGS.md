# Remaining release-gate items & resolved warnings (`7ZLAF-in-C-Major`)

**Updated:** 2026-12-09. All technical binary/copyleft blockers from the 2026-12-03 audit have been closed; the remaining items below are owner/counsel policy and historical-release tasks.

## Open owner / policy items before public distribution

| Priority | Item | Status / Required owner action |
|---|---|---|
| **Resolved** | Root `LICENSE` (MIT) & third-party caveats (`NOTICE`) | Root `LICENSE` (`MIT License`) and `NOTICE` caveats committed and staged across desktop (`licenses/LICENSE.txt`, `licenses/NOTICE.txt`, Qt resources) and Android (`assets/OPEN_SOURCE_LICENSES.txt`). |
| **High** | Online metadata & cover-art provider terms | Confirm compliance with Apple iTunes Search API promotional-artwork rules (especially local caching/embedding of fetched cover art), Cover Art Archive per-image rights, MusicBrainz CC0 vs non-core fields, Discogs API Terms of Use, and CTDB usage terms for your distribution model. |
| **High** | Discogs Restricted Data (cover images) | Studio can download Discogs cover images and embed them into user `.7ZLAF`/WAV output or `.7ZART` sidecars when a Discogs result is applied. The Discogs API Terms of Use classify images as Restricted Data; confirm embedding/caching is acceptable for your use, keep "Data provided by Discogs" attribution with release links, and keep the non-affiliation notice ("not affiliated with, sponsored or endorsed by Discogs"; "Discogs" is a trademark of Zink Media, LLC). |
| **Medium** | Historical Git commits and prior published releases | `legacy/linux_portable/` and `legacy/archives/*.7z` are removed from `HEAD`, but older Git commits and any previously published Linux archives/releases still exist in history unless purged (`git filter-repo`) or withdrawn. |
| **Low** | Windows MSVC C++ Redistributable & Linux AppImage optional Qt runtime | `7ZLAF-Studio.exe` links `MSVCP140.dll` / `VCRUNTIME140.dll` dynamically from the OS; document or install Microsoft VC++ Redistributable on bare Windows systems if needed. If `ZLAF_QT_RUNTIME_DIR` is used to bundle `libQt6*.so*` inside an AppImage on Linux, run `scripts/audit_artifacts.py` on that AppImage and include matching Linux Qt SPDX manifests. |

---

## Resolved technical warnings (closed on `7ZLAF-in-C-Major`)

- **Resolved:** Linux tracked `ffmpeg.bin` (`--enable-gpl --enable-nonfree --enable-libfdk-aac`), `libfdk-aac.so.2`, 348 unaudited `libs/` shared objects, and two tracked `.7z` archives removed via `git rm`; `packaging/linux/` cut over to native C++23 `7zlaf-studio` and `7zlaf-cli`.
- **Resolved:** In-process GPL-2.0+ `Mutagen` and Python binary wheels (`numpy`, `soundfile`/`libsndfile`, `sounddevice`/PortAudio, `Pillow`, `PySide6`/`shiboken6`) eliminated by the native C11/C++23 desktop engine and first-party tagger (`src/media_tags.cpp`).
- **Resolved:** GPL-3.0 `Qt6VirtualKeyboard.dll` and DirectX Shader Compiler DLLs (`dxcompiler.dll`, `dxil.dll`) excluded from `build/` and the Windows MSI; `LGPL-3.0.txt`, `GPL-3.0.txt`, `Qt6-LGPL-NOTICE.txt`, and `qt{base,imageformats,svg,translations}-6.12.1.spdx` staged and asserted by `packaging/windows/test_msi.ps1`.
- **Resolved:** Android `dev.ffmpegkit-maintained:ffmpeg-kit-min:8.1.7` (18 LGPLv3 `.so` binaries) removed and replaced with Android OS `MediaExtractor`/`MediaCodec`/`MediaMetadataRetriever` + direct RIFF/WAVE, AIFF, and CAF readers; verified `0` `needs-review` rows in `scripts/audit_artifacts.py`.
