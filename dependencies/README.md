# Centralized Dependencies (`dependencies/`)

All shared third-party manifests, native C/C++ helpers, bundled Linux portable runtime libraries, shared icons/artwork, and historical archives live under `dependencies/`, organized by type:

- **`python/`** — Deduplicated Python requirement manifests:
  - `requirements-core.txt` — Shared core dependencies (`numpy`, `sounddevice`, `Pillow`, `soundfile`, `mutagen`, `moderngl`, `glcontext`) pinned once.
  - `requirements-windows.txt` — Windows classic application build requirements (`-r requirements-core.txt` + `pyinstaller`).
  - `requirements-linux.txt` — Linux Flatpak/AppImage build requirements (`-r requirements-core.txt` + `pyinstaller` + `PySide6`).
  - `requirements-qt-preview.txt` — Experimental Qt preview requirements (`-r requirements-core.txt` + `PySide6` + Windows WinRT bindings).
- **`android/`** — Android Gradle version catalog (`libs.versions.toml`), loaded by `android/settings.gradle.kts`.
- **`native/`** — Shared C & C++ build sources:
  - `codec/_7zlaf_fast.c` — Cross-platform C11 + pthreads/Win32 native `.7ZLAF` v5 decoder compiled by both `windows/build_native_decoder.ps1` and `linux/build_linux_flatpak.sh`.
  - `hwinfo/` — Unified CMake C++23 `lfreist/hwinfo` configuration (`CMakeLists.txt`, `main.cpp`, `PCI-IDS-LICENSE.txt`, `build_hwinfo.py`) building `zlaf-hwinfo` for Qt preview builds and `system_info` (`-DZLAF_HWINFO_BUILD_EXAMPLES=ON`) for standalone playback harnesses.
- **`linux-portable/`** — Bundled Linux portable runtime libraries (`libs/`), CLI helpers (`bin/`), Python 3.15 portable wheels (`vendor/`), prebuilt `_7zlaf_fast.so`, and `bundle_manifest.json` (with duplicate `.so` copies between `libs/` and `libs/ffmpeg/` deduplicated).
- **`assets/`** — Canonical shared brand artwork and application icons (`7zlaf-studio-icon.png`, `7zlaf-studio.ico`, `7zlaf-studio.svg`) referenced across Windows, Linux, Qt preview, static HTML previews, and documentation.
- **`archives/`** — Historical portable `.7z` distributions (`7ZLAF_Studio_Portable.7z`, `7ZLAF_Studio_Portable 0-0-5-31.7z`).
