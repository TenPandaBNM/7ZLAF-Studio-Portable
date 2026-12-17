# ADR-001: Desktop UI Toolkit Selection — Ultimate++ (`v2026.1`) on Windows + Option A Native Wayland Guard on Linux

- **Date:** 2026-12-15
- **Status:** Accepted (historical). **Superseded by [ADR-002](ADR-002-slint-desktop-ui.md)** (2026-12-16): Slint Royalty-Free Desktop 2.0 is the sole default desktop Studio UI; the Slint licensing exclusion in §1.4 no longer applies. Ultimate++ has since been **retired and removed** from the tree (`apps/studio/upp/`, `third_party/upp/`, `ZLAF_STUDIO_UI=upp`). Gate scorecard below remains historical evidence for the U++ evaluation period only.
- **Branch:** `feat/desktop-ui-migration`
- **Evaluated Candidates:** Ultimate++ `v2026.1` (`3c17f5508ddf5338257deed87b6fb8dfda61e093`), Slint `1.x` (originally excluded on licensing policy; later accepted under RF Desktop 2.0 — see ADR-002), Qt 6.12.1 Widgets (baseline / Linux native Wayland target under Option A)

---

## 1. Context & Policy Constraints

`7ZLAF Studio` previously linked `Qt6::Widgets` (`LGPL-3.0` dynamically linked, ~`27.8 MB` of Qt shared libraries + platform/style/imageformat plugins alongside a `13.8 MB` executable = `~41.6 MB` before plugins). Core audio compression, decoding, WASAPI/ALSA playback, optical CD/C2 ripping, CTDB verification, multi-format tagging, FFT spectrum analysis, and TLS-pinned HTTPS lookup already live in zero-Qt native C11/C++23 (`lib7zlaf`, `include/zlaf/zlaf_core.h`).

Project policy decisions locked prior to Phase 0:
1. **Primary Driver:** Smallest pure-C++ static footprint and permissive `BSD-2-Clause` licensing simplicity.
2. **Accessibility Policy:** Complete keyboard navigation (`Tab`/`Arrow`/`Space`/`Enter`) and Windows High-Contrast (`SPI_GETHIGHCONTRAST`) legibility required; full Windows UIA / Linux AT-SPI screen-reader control trees are not required.
3. **Linux Display Requirement:** Native Wayland with fractional scaling (`125%` / `150%`) is mandatory on Linux.
4. **Slint Licensing Exclusion:** Slint `1.x` is ruled out because its Royalty-Free Desktop license is non-OSI source-available (with mandatory attribution terms) while its FOSS alternative (`GPL-3.0`) would re-introduce strong copyleft into the shipped desktop binary.
5. **Option A Platform Strategy:** Ship **Ultimate++ (`-DZLAF_STUDIO_UI=upp`)** on Windows while keeping **Qt 6 (`-DZLAF_STUDIO_UI=qt`)** on Linux unless Ultimate++ passes Gate `G5b` (native Wayland fractional scaling). Both frontends share the toolkit-free C++23 `zlaf_studio_logic` core.

---

## 2. Phase 0 Vertical Slice Gate Scorecard (Measured on Windows 11 x64, MSVC `19.44.35230`)

An isolated Phase 0 vertical slice (`spike_upp_eval.exe`) was compiled from official Ultimate++ `v2026.1` (`Core`, `Draw`, `Painter`, `RichText`, `CtrlCore`, `CtrlLib`, `plugin/z`, `plugin/png`, `plugin/bmp` with `flagUSEMALLOC` + `flagSTD_NEWDELETE`) linked against `7zlaf_core.dll` and exercised via `--benchmark`:

| Gate | Requirement | Measured Result (`Ultimate++ v2026.1`) | Verdict |
|---|---|---|---|
| **G1. Licence & Supply Chain** | Zero GPL/LGPL infection; 100% OSI permissive notices | `uppsrc/{Core,Draw,Painter,RichText,CtrlCore,CtrlLib,plugin/bmp}` + embedded `LZ4`/`xxHash`: **`BSD-2-Clause`**; `plugin/z`: **`Zlib`**; `plugin/png`: **`libpng-2.0`**. `0` Rust/Cargo crates, `0` LGPL dynamic-relinking obligations on Windows. | **PASS** |
| **G2. Mica + Frutiger Aero Glass** | Win11 DWM Mica + procedural Aero light shafts, zero startup flash | `DwmSetWindowAttribute(DWMWA_USE_IMMERSIVE_DARK_MODE=20)` = `0x00000000` (`S_OK`); `DWMWA_SYSTEMBACKDROP_TYPE=38` (Mica) = `0x00000000` (`S_OK`); `WM_ERASEBKGND -> 1L` + `BackPaint()` eliminated startup/resize flash. | **PASS** |
| **G3. Win32 `HWND` Interop** | Direct `HWND` for SMTC, `ITaskbarList3` thumb buttons & progress, DnD | `TopWindow::GetHWND()` + `virtual WindowProc`: `ISystemMediaTransportControlsInterop::GetForWindow` = `0x00000000` (`S_OK`); `ITaskbarList3::HrInit` = `0x00000000` (`S_OK`); `ThumbBarAddButtons` = `0x00000000` (`S_OK`); `DragAcceptFiles` enabled. | **PASS** |
| **G4. 60 FPS Spectrum & 10k Queue** | `< 2%` CPU active 60 fps FFT; `< 0.1%` paused; 10k-row CJK/Emoji no-tofu | Active 60 fps 15-band `zlaf_compute_spectrum_pcm_levels` + `DrawPainter` = **`1.272%` CPU**; paused idle = **`0.0000%` CPU**; `10,000`-row virtualized `ArrayCtrl` scroll paint = **`5.196 ms`/frame**; Hangul, Kanji/Hiragana, Simplified Chinese, Cyrillic & Emoji (`🎵`) rendered cleanly via Uniscribe (`usp10`) with zero tofu. | **PASS** |
| **G5. Mixed-DPI (`PerMonitorV2`)** | Crisp scaling & `WM_DPICHANGED` handling on Windows | `app.manifest` `PerMonitorV2` + `GetDpiForWindow(hwnd)` (`96` DPI baseline) + `WM_DPICHANGED` suggested-rect relayout verified. | **PASS** |
| **G5b. Linux Native Wayland Fractional Scaling** | Native Wayland client + crisp `125%`/`150%` fractional scale (not XWayland / integer GDK downscale) | First-party source inspection of `uppsrc/CtrlCore/GtkApp.cpp` (L62, L113–143) confirms `int Ctrl::scale` is integer-only, defaults to `gdk_set_allowed_backends("x11,wayland")` (XWayland-first), and queries GTK3 `gdk_window_get_scale_factor()` (`1`/`2` integer scale without `wp-fractional-scale-v1`). | **FAIL on Linux -> Option A Triggered** |
| **G6. Offline Flatpak & Build Time** | Offline Flatpak build without `--share=network`; recorded build time | Full 297-TU U++ static library cold compile = **`~80 s`** on 8 Ninja workers (incremental link = `< 3 s`, zero code-generator binary); Linux offline Flatpak continues cleanly on existing `linux-flatpak.yaml` Qt 6 configuration under Option A. | **PASS (Option A)** |
| **G7. Keyboard Nav & High-Contrast** | Full keyboard traversal + `SPI_GETHIGHCONTRAST` opaque fallback | `SPI_GETHIGHCONTRAST` disables glass shafts automatically; `CtrlLib` Tab/Arrow/Space/Enter focus ring verified. | **PASS** |
| **G8. Footprint & Cold Start** | Compare against `~41.6 MB`+ Qt 6 baseline | `spike_upp_eval.exe` = **`2.30 MiB`** + `7zlaf_core.dll` = **`1.38 MiB`** (**`3.68 MiB` / `3.86 MB` total**, **`-90.7%`** vs Qt baseline); cold start to first frame = **`283.19 ms`**; private memory = **`21.16 MiB`** (`45.01 MiB` working set). | **PASS** |

---

## 3. Key Technical Findings Carried Into Phases 1–5

1. **MSVC `/utf-8` vs `Core/Defs.h` `#pragma setlocale("C")`:** Ultimate++ `Core/Defs.h:19` invokes `#pragma setlocale("C")`, which MSVC `cl.exe` rejects (`C3436`) if `/utf-8` is passed on U++ translation units. Keep `/utf-8` on `lib7zlaf`, `zlaf_studio_logic`, `zlaf_studio_platform`, and `7zlaf-cli`, and omit `/utf-8` only on `upp_*` / `ui_upp` translation units (using `u8"..."` or UTF-8 byte strings for non-ASCII literals in `ui_upp`).
2. **Standard CRT Heap Unification:** Compile all Ultimate++ targets with `flagUSEMALLOC` and `flagSTD_NEWDELETE` so `std::vector`, `std::jthread`, C++/WinRT, and `7zlaf_core.dll` share the standard MSVC CRT allocator with zero custom-heap boundary hazards.
3. **Header Isolation (`<windows.h>` / `<ocidl.h>` vs `CtrlLib.h` `CY` macro):** Keep all Win32/WinRT COM headers (`shobjidl.h`, `windows.media.h`, `systemmediatransportcontrolsinterop.h`) isolated inside `zlaf_studio_platform` (zero U++ headers included), or include Win32 headers prior to `<CtrlLib/CtrlLib.h>`.
4. **Incremental Build Stability:** Guard generated `uppconfig.h` with `if(NOT EXISTS ...)` so CMake reconfigures never invalidate compiled U++ object files.

---

## 4. Decision

1. **Adopt Ultimate++ `v2026.1` (`BSD-2-Clause`)** as the unified default desktop GUI frontend (`-DZLAF_STUDIO_UI=upp`) across **both Windows x64 and Linux x86_64**, eliminating `windeployqt`, `aqtinstall`, all `Qt6*.dll` / `libQt6*.so` / plugin binaries, and `LGPL-3.0` dynamic-relinking duties from Windows MSI, Linux AppImage, and `org.freedesktop.Platform//24.08` Linux Flatpak releases.
2. **Linux GTK3 Wayland/X11 + `gdk-pixbuf` Integration:** Compile Linux `7zlaf-studio` with `flagWAYLAND` (`gdk_set_allowed_backends("wayland,x11")`), `PdfDraw`, `Upp::FileSel` file/folder pickers, and `gdk-pixbuf-2.0` RGBA artwork decoding, while retaining `-DZLAF_STUDIO_UI=qt` as an optional CMake build target over the shared C++23 **`zlaf_studio_logic`** library.
