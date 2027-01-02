# Project licence compatibility matrix (`0.0.7.0-b4` / Android `0.0.0.8-a`)

**Updated:** 2026-12-23. Sole default ship UI is **Slint Royalty-Free Desktop 2.0** (AboutSlint required; app stays MIT — [ADR-002](../adr/ADR-002-slint-desktop-ui.md)). Ultimate++ is retired/removed; optional Qt/`win32` dual-track remains ([ADR-001](../adr/ADR-001-desktop-ui-toolkit.md) historical). Earlier removals of GPL Mutagen, Qt6VirtualKeyboard, nonfree `ffmpeg.bin`, and Android `ffmpeg-kit-min` still apply. The active third-party dependency stack consists of:
- **Windows Desktop (`7ZLAF-Studio.exe` & `7zlaf-cli.exe`):** Slint RF Desktop 2.0 runtime (AboutSlint + `licenses/Slint-Royalty-Free-2.0.txt`; may ship `slint*.dll`) plus `MIT` (`libbamboozmr`), `MIT` (`lfreist/hwinfo`), `BSD-3-Clause` (PCI IDs) — **zero LGPL/GPL runtime DLLs** on the default Slint ship path.
- **Linux Desktop (`7zlaf-studio` & `7zlaf-cli`, `org.freedesktop.Platform//25.08` Flatpak & AppImage):** Slint RF Desktop 2.0 runtime (AboutSlint + `licenses/Slint-Royalty-Free-2.0.txt`) plus `MIT` (`libbamboozmr`), `MIT` (`lfreist/hwinfo`), `BSD-3-Clause` (PCI IDs) — **zero LGPL/GPL runtime libraries** on the default Slint ship path (matching Windows). Optional `-DZLAF_STUDIO_UI=qt` builds dynamically link `LGPL-3.0` Qt 6 Wayland shared libraries (`Qt6Core`, `Qt6Gui`, `Qt6Widgets`, `Qt6Network`, `Qt6Svg`, `Qt6WaylandClient` & standard plugins).
- **Android (`7ZLAF Player 0.0.0.8-a`, `versionCode 10`):**
  - First-party Kotlin/Compose player & Native C++23 `7ZLAF v7` chunked (`Cov-LPC-36`) JNI decoder (`lib7zlaf_v7_jni.so`): **`MIT`** (+ vendored `libbamboozmr`, `MIT`).
  - Isolated standard-format audio decoder (`libzlaf_symphonia_jni.so`, `android/rust/zlaf_symphonia_jni/`): **`MPL-2.0`** file-level isolated dynamic shared library (`symphonia = "=0.5.5"`, tag `v0.5.5`, commit `6d533f26150953a882a6a111ebd13f0abf7129d5`), loaded across the JNI ABI boundary (`SymphoniaJniBridge.kt` remains `MIT` with zero MPL-2.0 code). Transitive Rust crates (56 audited packages in `Cargo.lock`): 1 local MPL-2.0 + 13 Symphonia MPL-2.0 + 42 permissive (`MIT`, `Apache-2.0`, `BSD-3-Clause`, `Zlib`, `Unlicense`, `Unicode-3.0`) — **0 GPL, 0 LGPL, 0 AGPL**.
  - Java/Android libraries: **`0BSD`** (`org.tukaani:xz:1.12`) and **`Apache-2.0`** (AndroidX, Jetpack Compose, Media3, Kotlin, `libandroidx.graphics.path.so`).

Subject to confirming first-party contributor/artwork ownership and online API terms (not legal advice):

| Candidate First-Party Licence | Compatible with Remediated Stack? | Conditions for Binary Distribution |
|---|---|---|
| **MIT (Selected — see root `LICENSE` & `NOTICE`)** | **Yes** | Preserve `0BSD`/`MIT`/`BSD-3-Clause`/`Apache-2.0` notices and satisfy Qt 6 `LGPL-3.0` dynamic-linking duties (`LGPL-3.0.txt`, `GPL-3.0.txt`, `Qt6-LGPL-NOTICE.txt`, Qt SPDX attributions, user DLL replacement, and Qt source offer/pointer). |
| **BSD-2-Clause / BSD-3-Clause** | **Yes** (once first-party ownership is confirmed) | Same as MIT, plus BSD non-endorsement clause for BSD-3-Clause. |
| **Apache-2.0** | **Yes** (once first-party ownership is confirmed) | Compatible with `0BSD`/`MIT`/`BSD-3-Clause`, `Apache-2.0` Android libraries, and `LGPL-3.0` Qt 6 (`Apache-2.0` is compatible with `(L)GPL-3.0`, unlike `GPL-2.0-only`). Preserve `NOTICE` and Qt `LGPL-3.0` dynamic relinking duties. |
| **MPL-2.0** | **Yes** (once first-party ownership is confirmed) | File-level weak copyleft on first-party MPL files; compatible with `LGPL-3.0` Qt 6 and `Apache-2.0` Android dependencies. |
| **LGPL-3.0-or-later** | **Yes** (once first-party ownership is confirmed) | Aligns directly with desktop Qt 6 `LGPL-3.0` and permits `Apache-2.0` + `0BSD` dependencies. |
| **GPL-3.0-or-later** | **Yes** (once first-party ownership is confirmed) | Strong copyleft option compatible with `0BSD`, `MIT`, `BSD-3-Clause`, `Apache-2.0`, and `LGPL-3.0` Qt 6; requires providing full corresponding source and GPLv3 freedoms (including installation information on User Products where applicable, such as locked app stores). |
| **Proprietary / Commercial** | **Conditionally Yes** (subject to counsel review) | No GPL dependencies remain. Requires preserving all permissive notices, strictly maintaining Qt 6 `LGPL-3.0` dynamic shared-library replacement + reverse-engineering allowance for debugging Qt modifications (or holding a commercial Qt license), and verifying online metadata/artwork API commercial terms and codec patents. |

See `LICENSE_REVIEW.md` and `MISSING_LICENSE_WARNINGS.md` for remaining owner sign-off steps.
