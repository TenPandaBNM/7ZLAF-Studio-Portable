---
name: LZMA 5.8.5 rollout
overview: "On Security-Update / PR #45: finish liblzma v5.8.5 with FetchContent cache hardening and runtime assertions, migrate desktop Qt packaging from 6.8.3 to 6.12.1 (Windows MSI, Flatpak 6.12, AppImage), fix the laggy desktop visualizer on Windows and Linux, dynamically sync .7ZLAF V5/V6 encoder version UI elements, add Studio Diagnostics verbose telemetry + ZLAF Logs export, and elevate Android 7ZLAF Player from decode-only 0.0.0.3-a to Studio-grade player parity as 0.0.0.4-a."
todos:
  - id: cache-refresh
    content: Detect tag drift in build/_deps/xz-src inside scripts/build.py, purge stale xz-* subtrees + CMakeCache entries when != v5.8.5, and add --refresh-deps flag
    status: pending
  - id: version-gate
    content: Add compile-time static_assert (LZMA_VERSION >= 50080052) and runtime lzma_version_number()/lzma_version_string() checks in tests/cpp/test_lib7zlaf.cpp
    status: pending
  - id: copying-check
    content: Diff third_party/licenses/liblzma-COPYING.0BSD.txt against build/_deps/xz-src/COPYING (v5.8.5) and sync upstream copyright/notice lines
    status: pending
  - id: verbose-log-toggle
    content: Wire QSettings diagnostics/verbose_logging in zlaf_qt_window.cpp + zlaf_qt_styles.hpp with environment banner, bounded block count, and timestamped telemetry
    status: pending
  - id: verbose-log-export
    content: Wire diagnostics/export_logs + Export now to <applicationDirPath>/ZLAF Logs with atomic QSaveFile/read-only fallback while leaving CD rip_log.txt untouched
    status: pending
  - id: qt-windows-612
    content: Enforce find_package(Qt6 6.12 REQUIRED), build/windeployqt Windows Studio on Qt 6.12.1 (keep VirtualKeyboard/DXC exclusions), and refresh qt*-6.12.1.spdx + Qt6-LGPL-NOTICE.txt
    status: pending
  - id: qt-linux-612
    content: Bump packaging/linux/linux-flatpak.yaml to org.kde.Platform/Sdk 6.12 and migrate AppImage/Linux CI builds to Qt 6.12.1 via aqtinstall
    status: pending
  - id: desktop-visualizer-fix
    content: Fix laggy Windows/Linux desktop visualizer by offloading FFT/smoothing off the GUI thread, scoping widget repaints, caching QPainter pens/gradients, and adding compositor-friendly 60 Hz frame pacing
    status: pending
  - id: encoder-version-ui-sync
    content: Dynamically update all Studio .7ZLAF format version badges, headers, summary pills, action buttons, and tooltips in real time when switching between V5 and V6 encoder selection
    status: pending
  - id: qt-docs-audit
    content: Sweep README.md, docs/HOW_IT_WORKS.md, license inventories, MSI tests, and scripts/audit_artifacts.py for 6.12.1, Platform 6.12, and 5.8.5 strings
    status: pending
  - id: android-deps-prep
    content: Bump android/app/build.gradle.kts to versionName 0.0.0.4-a (versionCode 4), upgrade Media3 from 1.11.1 to latest stable, and audit org.tukaani:xz
    status: pending
  - id: android-player-parity
    content: "Android 0.0.0.4-a: Loop (Off/All/One), Fisher-Yates shuffle, volume/mute, Settings screen, V6 provenance metadata, and 10-band RBJ peaking EQ + FFT spectrum"
    status: pending
  - id: android-tags-lookup
    content: "Android: Crash-safe SAF zero-reencode .7ZLAF v5 + 7ZART tag/artwork writer and strict-TLS user-initiated MusicBrainz/CAA/iTunes metadata lookup"
    status: pending
  - id: changelog-docs
    content: Update Changelog, release notes, android/README.md, docs/HOW_IT_WORKS.md, OPEN_SOURCE_LICENSES.txt, and desktop/Android About dialogs
    status: pending
  - id: verify-build
    content: Execute clean desktop CTest + MSI audit, Windows/Linux 60 FPS visualizer & V5/V6 UI sync smoke, Flatpak/AppImage smoke, Android unit tests + assembleDebug/copyNamedDebugApk smoke, audit_artifacts.py, and PR #45 CI
    status: pending
isProject: false
---

# Security + Qt 6.12.1 + Visualizer Fix + V5/V6 UI Sync + Diagnostics + Android 0.0.0.4-a Upgrade Plan

This engineering specification targets the `Security-Update` branch (**PR #45**), detailing exact build-system, C++/Qt, rendering performance, dynamic V5/V6 encoder UI state binding, Linux/Windows packaging, DSP, and Android implementation mechanics across all deliverables.

## Target Matrix & Rollout Sequence

| Component | Current Baseline | Target State | Primary Verification Gate |
| ----- | ----- | ----- | ----- |
| FetchContent `liblzma` | Pinned to `v5.8.5` in CMake; stale `build/_deps` cache risk (`5.8.1`) | **`v5.8.5`** fetched, built, and statically linked | `test_lib7zlaf` compile + runtime assertion (`>= 50080052`) |
| Windows Qt / WiX MSI | **6.8.3** | **6.12.1** | `find_package(Qt6 6.12)`, DLL version audit, `qt*-6.12.1.spdx` + LGPL notice |
| Linux Flatpak | `org.kde.Platform` / `Sdk` **6.8** | **6.12** | `linux-flatpak.yaml` build against Flathub KDE `6.12` runtime |
| Linux AppImage / CI | Distro / older Qt toolchain | **6.12.1** via `aqtinstall` | Clean AppDir deploy + `qVersion()` runtime check |
| Desktop Visualizer (Win/Linux) | Laggy / uneven frame pacing & main-thread repaint overhead | Smooth 60 FPS lock-free FFT + opaque localized `QPainter` rendering | `< 2 ms` `paintEvent` budget & steady 60 Hz pacing on Windows DWM + Linux Wayland/X11 |
| Studio `.7ZLAF` Version UI | Static / hardcoded `V5` or `V6` format strings regardless of encoder picker | Reactive `.7ZLAF v5` / `.7ZLAF v6` badges, headers, CTAs, and tooltips synced to selected encoder | Live V5 $\leftrightarrow$ V6 toggle + `QSettings` cold-start UI state check |
| Desktop Studio Diagnostics | Standard terminal output only | Verbose toggle + `<applicationDirPath>/ZLAF Logs` export | `QSettings` persistence + manual/auto log write smoke test |
| Android `7ZLAF Player` | **`0.0.0.3-a`** (`versionCode 3`), decode-only | **`0.0.0.4-a`** (`versionCode 4`), Studio player parity | Gradle `assembleDebug` / `copyNamedDebugApk`, EQ/tag/TLS lookup smoke + `audit_artifacts.py` |

### Dependency-Ordered Execution Sequence

| Order | Todo ID | Scope & Blocking Dependencies | Concrete Deliverable |
| ----- | ----- | ----- | ----- |
| 1 | `cache-refresh` | Unblocks `version-gate` & `copying-check` | Detect tag drift in `build/_deps/xz-src` inside `scripts/build.py` and purge stale `xz-*` subtrees |
| 2 | `version-gate` | Depends on `cache-refresh` | Assert `LZMA_VERSION` macro and `lzma_version_number()` match and are `>= 5.8.5` in `test_lib7zlaf.cpp` |
| 3 | `copying-check` | Depends on `cache-refresh` | Diff `third_party/licenses/liblzma-COPYING.0BSD.txt` against `build/_deps/xz-src/COPYING` (`v5.8.5`) |
| 4 | `verbose-log-toggle` | Independent C++ GUI change | Wire `diagnostics/verbose_logging` in `QSettings`, `zlaf_qt_styles.hpp`, and `zlaf_qt_window.cpp` |
| 5 | `verbose-log-export` | Depends on `verbose-log-toggle` | Wire `diagnostics/export_logs` + **Export now** to `<applicationDirPath>/ZLAF Logs` without touching `rip_log.txt` |
| 6 | `qt-windows-612` | Unblocks MSI packaging & Qt 6.12 rendering validation | Require Qt `6.12`, deploy `6.12.1` via `windeployqt` (keep VirtualKeyboard/DXC exclusions), refresh SPDX & `Qt6-LGPL-NOTICE.txt` |
| 7 | `qt-linux-612` | Parallel with `qt-windows-612` | Bump `linux-flatpak.yaml` to `6.12`; switch Linux AppImage/CI to `aqtinstall` Qt `6.12.1` |
| 8 | `desktop-visualizer-fix` | Validated under Qt `6.12.1` on Windows & Linux | Lock-free PCM ring buffer, off-UI FFT/ballistics, `Qt::PreciseTimer` pacing, opaque localized repaints, and cached `QPainter` assets |
| 9 | `encoder-version-ui-sync` | Validated under Qt `6.12.1` in `zlaf_qt_window.cpp` | Central helper binding all `.7ZLAF` version badges, titles, pipeline pills, CD rip targets, and tooltips to active V5 vs V6 encoder selection |
| 10 | `qt-docs-audit` | Depends on `qt-windows-612` & `qt-linux-612` | Replace `6.8.3` / `Platform 6.8` strings across `README.md`, `docs/HOW_IT_WORKS.md`, license audits, and MSI tests |
| 11 | `android-deps-prep` | Unblocks Android feature work | Bump `android/app/build.gradle.kts` to `0.0.0.4-a` (`versionCode 4`), refresh Media3 from `1.11.1` to latest stable, audit `org.tukaani:xz` |
| 12 | `android-player-parity` | Depends on `android-deps-prep` | Loop (`Off`/`All`/`One`), shuffle permutation, volume/mute, Settings screen, V6 provenance display, 10-band RBJ EQ + FFT spectrum |
| 13 | `android-tags-lookup` | Depends on `android-player-parity` | Zero-reencode `.7ZLAF` v5 + `7ZART` SAF tag/art writer + strict-HTTPS MusicBrainz/CAA/iTunes lookup |
| 14 | `changelog-docs` | Depends on items 1–13 | Update Changelog, release notes, `android/README.md`, `OPEN_SOURCE_LICENSES.txt`, and in-app About dialogs |
| 15 | `verify-build` | Final merge gate for PR #45 | Clean desktop build + CTest + MSI audit, Win/Linux 60 FPS visualizer & V5/V6 UI sync check, Android APK build + smoke suite, `scripts/audit_artifacts.py`, and green PR #45 CI |

## Part A — `liblzma` v5.8.5 Hardening, Version Gate & License Audit

1. **Harden FetchContent Cache Reuse (`scripts/build.py` & `CMakeLists.txt`)**

   * Keep `GIT_TAG v5.8.5` pinned in [`CMakeLists.txt`](CMakeLists.txt), and verify `FETCHCONTENT_UPDATES_DISCONNECTED` is not suppressing tag transitions when `build/_deps` persists across incremental local or CI runs.

   * Add a pre-configure check in [`scripts/build.py`](scripts/build.py) inspecting `build/_deps/xz-src`:

     * Query `git -C build/_deps/xz-src describe --tags --exact-match` (with fallback parsing of `LZMA_VERSION_MAJOR`, `LZMA_VERSION_MINOR`, and `LZMA_VERSION_PATCH` in `build/_deps/xz-src/src/liblzma/api/lzma/version.h`).

     * If `xz-src` exists and does not resolve strictly to `v5.8.5`, purge `build/_deps/xz-src`, `build/_deps/xz-build`, and `build/_deps/xz-subbuild` (plus stale `CMakeCache.txt` `FETCHCONTENT_*_XZ` variables) before invoking `cmake` configure.

     * Expose an explicit `--refresh-deps` CLI flag in `scripts/build.py` for forced clean third-party dependency rebuilds.

2. **Enforce Compile-Time and Runtime Version Gates (`tests/cpp/test_lib7zlaf.cpp`)**

   * Upstream `lzma/version.h` encodes `LZMA_VERSION` as:

     $$
     \text{MAJOR} \times 10000000 + \text{MINOR} \times 10000 + \text{PATCH} \times 10 + \text{STABILITY}
     $$

     With `LZMA_VERSION_STABILITY_STABLE == 2`, version `5.8.5` stable evaluates to `50080052u`.

   * Add a compile-time gate in [`tests/cpp/test_lib7zlaf.cpp`](tests/cpp/test_lib7zlaf.cpp):
     `static_assert(LZMA_VERSION >= UINT32_C(50080052), "liblzma headers < 5.8.5");`

   * Add a runtime test case asserting:

     * `lzma_version_number() >= UINT32_C(50080052)` to guarantee the linked static archive is `5.8.5` or newer.

     * `lzma_version_number() == LZMA_VERSION` to catch header-versus-archive skew.

     * Non-empty `lzma_version_string()` starting with `"5.8.5"` (or parsed `(major, minor, patch) >= (5, 8, 5)`), printing the exact runtime string to CTest output.

3. **Preserve Single-Threaded Codec Determinism (`src/xz_codec.cpp`)**

   * Leave [`src/xz_codec.cpp`](src/xz_codec.cpp) single-threaded streaming/easy encoder and decoder APIs untouched.

   * Do not switch to `lzma_stream_encoder_mt` or enable unnecessary upstream CLI/threading targets (`xz`, `xzdec`, `lzmainfo`) in the FetchContent CMake options.

4. **Upstream License Diff (`third_party/licenses/liblzma-COPYING.0BSD.txt`)**

   * Diff [`third_party/licenses/liblzma-COPYING.0BSD.txt`](third_party/licenses/liblzma-COPYING.0BSD.txt) against `build/_deps/xz-src/COPYING` (and `COPYING.0BSD` if present in `v5.8.5`).

   * Sync any updated copyright years or upstream notice text while verifying 0BSD terms remain intact for MSI, Flatpak, and AppImage packaging.

## Part B — Studio Diagnostics: Verbose Terminal & `ZLAF Logs` Export

1. **`QSettings` Keys & UI Controls (`apps/studio/zlaf_qt_window.cpp` & `apps/studio/zlaf_qt_styles.hpp`)**

   * Persist two boolean preferences via `QSettings`:

     * `diagnostics/verbose_logging` (default `false`): switches the Diagnostics terminal between concise lifecycle milestones and full subsystem telemetry.

     * `diagnostics/export_logs` (default `false`): enables continuous append/flush of session diagnostic lines to disk.

   * Add two styled checkboxes/toggles (**Verbose logging**, **Auto-export logs**) and an immediate **Export now** button to the Diagnostics panel in [`apps/studio/zlaf_qt_window.cpp`](apps/studio/zlaf_qt_window.cpp), styled via existing palette/widget tokens in [`apps/studio/zlaf_qt_styles.hpp`](apps/studio/zlaf_qt_styles.hpp).

   * Bound the terminal widget's in-memory block count (e.g., `QPlainTextEdit::setMaximumBlockCount(5000)`) so long verbose batch sessions never stall UI layout, while retaining full session buffers/streams for file export.

2. **Verbose Telemetry Payload Contract**

   * Format lines with ISO-8601 millisecond timestamps: `YYYY-MM-DD HH:mm:ss.zzz [LEVEL] [SUBSYSTEM] message`.

   * On Studio startup (and immediately when `diagnostics/verbose_logging` transitions from `false` to `true`), emit an environment banner recording Studio version, OS build, `qVersion()` / `QT_VERSION_STR`, `lzma_version_string()`, active `.7ZLAF` encoder version (`V5` vs `V6`), and active audio backend.

   * When verbose mode is active, emit structured entries for:

     * Container header versions (`.7ZLAF` v1–v6, `7ZART` v1–v3 payload byte lengths) and LZMA dictionary/preset parameters.

     * Encode/decode wall-clock elapsed ms, throughput, and CRC verification outcomes.

     * Audio sink sample-rate/channel/format negotiation, visualizer frame-time drops (if exceeding budget), and buffer underruns.

     * Online metadata lookup HTTP status codes and latencies (redacting sensitive local user paths where appropriate).

3. **`ZLAF Logs` Directory Resolution, Atomic Writes & Read-Only Fallbacks**

   * Target `<applicationDirPath>/ZLAF Logs` via `QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("ZLAF Logs"))`, creating the directory lazily (`mkpath`) only when `diagnostics/export_logs` is enabled or **Export now** is clicked.

   * **Auto-export mode**: append UTF-8 log lines to `zlaf_studio_YYYY-MM-DD.log` prefixed with `=== Session <timestamp> ===`, flushing on warnings, errors, and `QMainWindow::closeEvent`.

   * **Manual Export now**: write an atomic snapshot (`zlaf_export_YYYYMMDD_HHMMSS.log`) via `QSaveFile` and print the confirmed file path in the Diagnostics terminal.

   * **Read-Only Install Guardrail**: installed Windows MSI (`C:\Program Files`), Linux Flatpak (`/app/bin`), and FUSE-mounted SquashFS AppImage environments have non-writable `applicationDirPath()`. Probe writability first; on `EACCES`/read-only FS, log a clear notice and fall back to `QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/ZLAF Logs"` for auto-export (or prompt `QFileDialog::getExistingDirectory` on manual **Export now**).

4. **CD Ripper Log Isolation**

   * Do not move, rename, or intercept CD ripper `rip_log.txt` output; optical rip verification logs must remain strictly co-located with ripped album folders.

## Part C — Desktop Toolchain & Packaging: Qt 6.8.3 → 6.12.1

1. **CMake Version Enforcement & API Audit (`CMakeLists.txt`)**

   * Require Qt 6.12 at configure time for the desktop GUI target: `find_package(Qt6 6.12 REQUIRED COMPONENTS ...)`.

   * Emit `message(STATUS "Building Studio against Qt ${Qt6_VERSION}")` and add a strict packaging assertion failing release builds if `Qt6_VERSION VERSION_LESS "6.12.1"`.

   * Audit and resolve any deprecation warnings introduced between Qt 6.8 and Qt 6.12 (`QCheckBox::checkStateChanged`, `QPalette` role enums, `QtMultimedia` sink state callbacks).

2. **Windows Build, `windeployqt` Filtering & LGPL/SPDX Refresh**

   * Build Windows Studio against Qt **`6.12.1`** MSVC x64 (`win64_msvc2022_64`).

   * Run `6.12.1` `windeployqt` and verify post-deploy exclusions remain enforced:

     * Strip `Qt6VirtualKeyboard*` DLLs and `virtualkeyboard` plugin folders.

     * Strip DirectX Shader Compiler (`dxcompiler.dll`, `dxil.dll`).

     * Diff the deployed DLL/plugin inventory against `6.8.3` so no unexpected Qt 6.12 plugins enter the WiX MSI harvest tree.

   * Delete legacy `qt*-6.8.3.spdx` files, add `qt*-6.12.1.spdx` manifests for every shipped Qt module, and refresh [`third_party/licenses/Qt6-LGPL-NOTICE.txt`](third_party/licenses/Qt6-LGPL-NOTICE.txt) with `6.12.1` version strings, source archive URLs, and third-party attributions.

3. **Linux Flatpak Runtime Bump (`packaging/linux/linux-flatpak.yaml`)**

   * Bump `runtime-version` from `'6.8'` to `'6.12'` for `org.kde.Platform` and `org.kde.Sdk` in [`packaging/linux/linux-flatpak.yaml`](packaging/linux/linux-flatpak.yaml).

   * Update CI workflows to install `org.kde.Platform//6.12` and `org.kde.Sdk//6.12` from Flathub and verify sandboxed portal file dialogs and PipeWire/PulseAudio output.

4. **Linux AppImage & CI Toolchain (`aqtinstall`)**

   * Replace apt-provided Qt or `6.8.3` pins in Linux CI and AppImage build scripts with `aqtinstall` (`aqt install-qt linux desktop 6.12.1 linux_gcc_64 -m ...`) and point `CMAKE_PREFIX_PATH` explicitly to `6.12.1/gcc_64`.

   * Verify AppImage bundling includes Qt `6.12.1` Wayland (`libqwayland-generic.so`) and XCB (`libqxcb.so`) plugins cleanly without host library leakage.

5. **Documentation, Audit Scripts & MSI Tests**

   * Update `README.md`, [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md), license audit tables, MSI packaging tests, and `scripts/audit_artifacts.py` so every former `6.8.3`, `Platform 6.8`, and `5.8.1` assertion expects `6.12.1`, `Platform 6.12`, and `5.8.5`.

## Part C.2 — Desktop Visualizer Lag Fix (Windows & Linux)

Recent Studio UI enrichment and Qt 6 backing-store behavior expose severe frame drops and sluggishness in the desktop spectrum visualizer on both Windows (coarse `CoarseTimer` 15.6 ms system tick quantization + wide parent QSS repaints) and Linux (Wayland frame-callback throttling + X11 software surface composition overhead). Fix the visualizer pipeline across [`apps/studio/zlaf_qt_window.cpp`](apps/studio/zlaf_qt_window.cpp) and its visualizer widget/audio tap:

1. **Decouple Audio Tap & FFT from the Qt GUI Thread**

   * **Lock-Free Audio Tap**: Ensure the playback PCM callback writes mono-downmixed float frames into a pre-allocated, lock-free single-producer/single-consumer (SPSC) ring buffer with **zero** mutex locking, heap allocations, or cross-thread `QMetaObject::invokeMethod` / queued signal bursts per audio chunk.

   * **Pre-Allocated Window & FFT Buffers**: Precompute the Hann window table (`std::array<float, N>`) and pre-allocate FFT work buffers once at startup (using `N = 1024` or `2048` samples) instead of allocating `std::vector` temporaries on every tick, and execute FFT + log-frequency bin aggregation outside `paintEvent()`.

   * **Audio-Latency Playhead Alignment**: Read the sample ring-buffer read cursor offset by the audio sink's buffered latency (`QAudioSink::bytesFree()` / `bufferSize()` or backend latency estimate) so rendered spectrum bars match audible output rather than leading or lagging behind large device buffers on WASAPI/PipeWire/PulseAudio.

2. **Eliminate Parent Backing-Store Invalidations & Style Cascade Thrashing**

   * **Isolated Opaque Widget**: Give the visualizer its own dedicated `QWidget` subclass with `setAttribute(Qt::WA_OpaquePaintEvent, true)` and `setAutoFillBackground(false)` so Qt's `QWidgetRepaintManager` blits **only** the visualizer rectangle rather than recompositing translucent parent layouts, rounded QSS cards, or sibling controls on every frame.

   * **Strict `update()` Scoping**: Call `visualizerWidget->update()` strictly on the child visualizer widget—never `this->update()` on `QMainWindow`—and guard adjacent labels/elapsed-time counters so text updates only fire when the displayed string actually changes (e.g., once per second for `mm:ss`), preventing layout relayouts at 60 Hz.

3. **Zero-Allocation `QPainter` Fast Path & HiDPI Caching**

   * **Cached GDI/X11/Wayland Drawing Primitives**: Rebuild `QLinearGradient`, `QBrush`, `QPen`, and static grid/background `QPixmap` (scaled by `devicePixelRatioF()`) **only** inside `resizeEvent()` or theme-change handlers—never inside `paintEvent()`.

   * **Batched Geometry**: Replace per-bar `QPainterPath` allocations, blur/drop-shadow `QGraphicsEffect` passes (which force expensive offscreen `QImage` readbacks on Windows and Linux), and per-segment draw loops with a single pre-allocated `std::vector<QRectF>` / `QVarLengthArray<QRectF, 64>` drawn via batched `painter.fillRect()` / `drawRects()` calls, keeping `paintEvent()` execution under **`< 1.5 ms`** on HiDPI displays.

4. **Cross-Platform Frame Pacing & Delta-Time (**$\Delta t$**) Ballistics**

   * **Windows Timer Precision**: Default `Qt::CoarseTimer` on Windows rounds `16 ms` timers to system tick multiples (~15.6 ms or ~31.2 ms jitter), causing visible micro-stutter against 60 Hz DWM composition. Drive the visualizer tick with a dedicated `QTimer` configured to `Qt::PreciseTimer` at `16 ms` (~60 FPS, or synchronized to `QScreen::refreshRate()` capped at 60–120 Hz).

   * **Linux Wayland / X11 Compositor Throttling**: Coalesce pending repaint requests via a `framePending` flag reset inside `paintEvent()`, and pause the timer immediately when `!isVisible()`, `window()->isMinimized()`, playback is paused/stopped (after peaks decay to floor `-80 dBFS`), or the user switches away from the Player tab—preventing queued repaint backpressure under Wayland `wl_surface.frame` callbacks.

   * **Frame-Rate Independent Ballistics**: Replace fixed per-tick decay constants with `QElapsedTimer`-measured $\Delta t$ exponential attack/release smoothing so bar motion looks identical across 60 Hz, 120 Hz, and momentary compositor jitter:

     $$
     y_k(t) = y_k(t - \Delta t) + \left(1 - e^{-\Delta t / \tau}\right)\bigl(x_k(t) - y_k(t - \Delta t)\bigr), \quad \tau = \begin{cases} \tau_{\text{attack}} \approx 12\text{ ms} & x_k > y_k \\ \tau_{\text{release}} \approx 140\text{ ms} & x_k \le y_k \end{cases}
     $$

## Part C.3 — Dynamic `.7ZLAF` Version UI Synchronization (V5 $\leftrightarrow$ V6 Encoder Selection)

Currently, several Studio UI badges, section headers, pipeline summary pills, and action labels remain hardcoded to a static format version string (e.g., showing `7ZLAF v5` even when `V6` is selected, or vice versa), creating visual ambiguity about which container specification will actually be emitted. Bind all encoder-facing `.7ZLAF` version UI elements dynamically to the active encoder version selection (`V5` vs `V6`) across [`apps/studio/zlaf_qt_window.cpp`](apps/studio/zlaf_qt_window.cpp) and [`apps/studio/zlaf_qt_styles.hpp`](apps/studio/zlaf_qt_styles.hpp):

1. **Single Source of Truth & Signal Wiring (`apps/studio/zlaf_qt_window.cpp`)**

   * Centralize encoder format version state behind a dedicated synchronization method (e.g., `syncEncoderVersionUi(int selectedVersion)` where `selectedVersion` is `5` or `6`).

   * Connect the encoder version selector control (`QComboBox::currentIndexChanged`, radio/segmented toggle `toggled`, or Settings format dropdown) directly to `syncEncoderVersionUi(...)`.

   * Persist the user's selected encoder version in `QSettings` (e.g., `encoder/format_version`, validated strictly to `{5, 6}`) and invoke `syncEncoderVersionUi(...)` during window initialization **after** loading `QSettings` so cold-start UI badges immediately match the restored encoder mode without needing a manual toggle.

   * If Studio exposes encoder version selection in more than one surface (e.g., Encoder tab format picker, CD Ripper output format card, and/or Settings defaults), synchronize them bidirectionally using `QSignalBlocker` so changing V5 $\leftrightarrow$ V6 in one panel updates all linked selectors and version badges without recursive signal loops.

2. **Exhaustive Audit of Reactive UI Surfaces**

   Audit every hardcoded `"v5"`, `"V5"`, `"v6"`, `"V6"`, and `"7ZLAF v"` literal in `apps/studio/` and wire encoder-target elements to update live:

   * **Header / Hero & Status Bar Format Pill**: Update top-bar or footer target container badges between `.7ZLAF V5` and `.7ZLAF V6` (applying distinct subtle accent styling via dynamic QSS property `setProperty("zlafVersion", version)` + `style()->unpolish()/polish()` if styled pills differentiate standard V5 from provenance-enabled V6).

   * **Encoder & Batch Converter Panel**: Update card titles, format specification subtitle/description text (e.g., V5 standard lossless + `7ZART` container vs V6 extended provenance/integrity container), output summary preview rows, and primary CTA button text (e.g., `Encode to .7ZLAF V5` vs `Encode to .7ZLAF V6`).

   * **CD Ripper Output Target**: When `.7ZLAF` is chosen as the CD rip destination format, dynamically reflect `.7ZLAF V5` or `.7ZLAF V6` in the rip target summary pill, format dropdown label, and pre-rip confirmation readout.

   * **Contextual Feature Hints & Tooltips**: Update tooltips and capability callouts (such as V6 provenance embedding indicators) so V6-specific metadata badges show as active/included when `V6` is selected and clearly marked inactive/omitted when `V5` is selected.

   * **Diagnostics & Job Queue Labels**: Ensure queued job entries and Diagnostics terminal status lines record the exact target version (`[ENCODE -> .7ZLAF v5]` vs `[ENCODE -> .7ZLAF v6]`) locked in when the job was enqueued.

3. **Strict Separation Between *Target Encoder Version* and *Loaded Track Container Version***

   * **Do not** overwrite read-only inspector badges that report an *already existing* file's container version in the Player Now-Playing badge or Tag Inspector header: if a user is playing a `.7ZLAF v4` or `.7ZLAF v5` track while switching the Encoder tab from `V5` to `V6`, the Player/Inspector must continue accurately reporting the loaded file's actual on-disk container version (`v4`/`v5`), while all Encoder/Converter/Ripper target badges switch cleanly to `V6`.

   * Similarly, keep About/format-support documentation strings that intentionally list supported historical versions (e.g., `"Decodes .7ZLAF v1–v6"`) intact.

## Part D — Android `7ZLAF Player` (`0.0.0.3-a` → `0.0.0.4-a`) Architecture

### Baseline (`0.0.0.3-a`) vs Target (`0.0.0.4-a`)

`0.0.0.3-a` is a solid decode-and-play companion (`com.github.tenpandabnm.zlafplayer`) supporting SAF queues, `.7ZLAF` v1–v5 + `7ZART` v1–v3, platform `MediaCodec` formats, `MediaSession`, read-only title/artist + cover art, and About/licenses. `0.0.0.4-a` brings Android up to **desktop Studio player parity** (excluding CD ripping and `.7ZLAF` encoding):

1. **Transport State Machine, Shuffle/Loop, Volume & Now-Playing**

   * **Files**: [`QueueStore.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/queue/QueueStore.kt), [`PlayerController.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/PlayerController.kt), [`ZlafMediaSessionService.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/ZlafMediaSessionService.kt), [`PlayerScreen.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/ui/PlayerScreen.kt).

   * **Loop Modes**: Support `OFF`, `ALL`, and `ONE` mapped 1:1 to Media3 `Player.REPEAT_MODE_OFF`, `REPEAT_MODE_ALL`, and `REPEAT_MODE_ONE`. Natural track completion repeats current URI on `ONE`, wraps end-to-start on `ALL`, and stops cleanly at `0 ms` after the final track on `OFF`.

   * **Non-Destructive Shuffle (`QueueStore.kt`)**: Keep canonical `items` immutable while maintaining a Fisher-Yates `playOrder: IntArray` permutation. Enabling Shuffle mid-track pins the active item at index `0` of the shuffled order; disabling Shuffle resumes linear order from the active item's canonical index.

   * **Volume & Mute**: Add `volume` (`0.0f..1.0f`) and `isMuted` (retaining pre-mute scalar for one-tap restore) in `PlayerController.kt`, applying smooth short-window (~5–10 ms) gain interpolation or `AudioTrack.setVolume()` in `AudioEngine.kt` to avoid clicks, plus auto-pause on `AudioManager.ACTION_AUDIO_BECOMING_NOISY`.

   * **Richer Metadata & V6 Provenance**: Render `album`, `year`, `genre`, codec/sample-rate badges, and read-only **`.7ZLAF` V6 provenance** fields when present. Keep `MediaMetadata` and `Player.Commands` (`COMMAND_SET_REPEAT_MODE`, `COMMAND_SET_SHUFFLE_MODE`, `COMMAND_SET_VOLUME`) synced with `ZlafMediaSessionService.kt` for lock-screen and Bluetooth AVRCP controls.

2. **Settings Screen & SharedPreferences Persistence**

   * Build a dedicated Compose `SettingsScreen.kt` backed by existing `SharedPreferences` helpers:

     * **Appearance**: Theme selector (System / Light / Dark), Material 3 Dynamic / Expressive palette toggle, and **Enable spectrum visualizer** toggle.

     * **Playback**: Default loop/shuffle mode persistence and queue restore on cold launch.

     * **Audio / DSP**: Master **Enable 10-band EQ** switch, preset picker (Flat, Bass Boost, Vocal, Treble, Custom), and per-band dB persistence.

     * **Privacy / Network**: **Allow online metadata lookup** toggle gating network tag queries.

3. **10-Band RBJ Peaking EQ & Real-Time Spectrum (`AudioEngine.kt`)**

   * **Zero-Cost Bypass**: When EQ is disabled (or all 10 band gains are within $\pm 0.01\text{ dB}$ of `0.0 dB`), bypass the biquad cascade completely in [`AudioEngine.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/AudioEngine.kt).

   * **RBJ Peaking Biquad Cascade**: Match desktop Studio's 10 center frequencies (**31 Hz, 62 Hz, 125 Hz, 250 Hz, 500 Hz, 1 kHz, 2 kHz, 4 kHz, 8 kHz, 16 kHz**; gain range `-12.0 dB` to `+12.0 dB`; $Q = 1.414$). Use Direct Form II Transposed with `Double` delay states (`z1`, `z2` per channel) to avoid low-frequency limit cycles at 31/62 Hz:

     $$
     A = 10^{G_{\text{dB}} / 40}, \quad \omega_0 = \frac{2\pi f_0}{f_s}, \quad \alpha = \frac{\sin\omega_0}{2Q}, \quad \frac{b_0, b_1, b_2}{a_0, a_1, a_2} = \frac{(1 + \alpha A),\; (-2\cos\omega_0),\; (1 - \alpha A)}{(1 + \alpha / A),\; (-2\cos\omega_0),\; (1 - \alpha / A)}
     $$

   * Recompute coefficients whenever sample rate $f_s$ changes, automatically bypass any band where $f_0 \ge 0.49 f_s$ (Nyquist guard), zero filter state on seek/track switch, and apply pre-gain headroom or soft clamping to prevent `> 0 dBFS` clipping.

   * **Real-Time FFT Spectrum**: Copy post-EQ mono-summed PCM samples into a lock-free ring buffer (zero heap allocations on the audio thread), execute a Hann-windowed 1024/2048-point radix-2 FFT on a background coroutine **only** while `PlayerScreen.kt` is `Lifecycle.State.STARTED` and spectrum visualization is enabled, and render log-frequency smoothed dBFS bars using $\Delta t$-normalized ballistics matching desktop Studio.

4. **Zero-Reencode `.7ZLAF` v5 Tag & `7ZART` Artwork Writer**

   * Support editing `title`, `artist`, `album`, `year`, `genre`, `trackNumber`, `comment`, and cover artwork (`7ZART` v1–v3 JPEG/PNG blocks validated for magic bytes and size cap) on **`.7ZLAF` v5** files without touching or re-encoding the compressed LZMA audio stream.

   * **Crash-Safe SAF Write Pipeline**:

     1. Check `DocumentFile.canWrite()`; if the SAF provider is read-only, offer `ACTION_CREATE_DOCUMENT` (**Save tagged copy**) rather than failing silently.

     2. Pause/release `AudioEngine` descriptors if the target URI is currently active.

     3. Assemble updated `.7ZLAF` v5 header + metadata + `7ZART` block + verbatim compressed audio payload inside `context.cacheDir`, verifying header magic and exact stream byte count.

     4. Stream atomically into `contentResolver.openOutputStream(uri, "wt")`, delete the cache temp file, and reload `QueueStore` + `MediaMetadata` at the prior playhead offset.

   * Keep `.7ZLAF` v1–v4 and platform `MediaCodec` formats (`FLAC`/`MP3`/`M4A`) read-only unless a zero-dependency pure-Kotlin SAF tag helper fits cleanly without FFmpeg/native libraries.

5. **Strict-TLS User-Initiated Online Metadata Lookup**

   * Add `<uses-permission android:name="android.permission.INTERNET" />` and enforce `android:usesCleartextTraffic="false"` via Network Security Config (TLS 1.2+ only; reject HTTP downgrade redirects).

   * Run queries **only** on explicit user tap inside the Tag Editor when online lookup is enabled (never automatically on queue import; never uploading audio bytes or acoustic fingerprints):

     * **MusicBrainz WS/2 (`https://musicbrainz.org/ws/2/recording/`)**: Include `User-Agent: 7ZLAF-Player/0.0.0.4-a ( https://github.com/TenPandaBNM )` and enforce a `>= 1100 ms` rate-limit gate.

     * **Cover Art Archive (`https://coverartarchive.org/release/{mbid}/front-500`)**: Follow strict HTTPS redirects for front cover art.

     * **Apple iTunes Search API (`https://itunes.apple.com/search`)**: Secondary metadata and artwork candidate source.

   * Present ranked candidates in a preview sheet for user confirmation before applying fields, and disclose `INTERNET` permission scope in the **About** screen.

6. **Identity, Dependencies & License Regeneration (`android/app/build.gradle.kts`)**

   * Bump `versionCode = 4` and `versionName = "0.0.0.4-a"` in [`android/app/build.gradle.kts`](android/app/build.gradle.kts).

   * Refresh `androidx.media3:*` from `1.11.1` to latest stable, confirm `org.tukaani:xz` remains on the current 0BSD release (upgrading only if a newer 0BSD version is available), verify `copyNamedDebugApk` outputs the `0.0.0.4-a` filename, and regenerate `OPEN_SOURCE_LICENSES.txt` / About notices.

7. **Android & Architecture Documentation**

   * Update [`android/README.md`](android/README.md), [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md) (Android EQ/FFT pipeline, atomic SAF `.7ZLAF` v5 tagger, strict-TLS lookup), licensing inventories, and release-notes APK entries.

## Part E — Changelog, Verification Matrix & Explicit Scope Boundaries

### Changelog & About Updates

Record all six pillars across project changelogs, release notes, and desktop/Android About views:

* `liblzma` **v5.8.5** static build + runtime version gate

* Desktop Qt **6.12.1** (Windows MSI, AppImage) and KDE Flatpak Platform **6.12**

* Desktop Spectrum Visualizer **60 FPS rendering & latency fix** on Windows and Linux

* Studio **reactive `.7ZLAF` V5 / V6 encoder version UI badges & labels**

* Studio Diagnostics verbose logging toggle + `<applicationDirPath>/ZLAF Logs` export

* Android `7ZLAF Player` **0.0.0.4-a** Studio-parity upgrade

### Verification Sign-Off Matrix

1. **Desktop Build & Unit Gate**: Force clean `build/_deps/xz-*` rebuild via `scripts/build.py --refresh-deps`, run `ctest --output-on-failure` confirming `test_lib7zlaf` prints `liblzma 5.8.5`, verify `Qt 6.12.1` in Studio About/Diagnostics, and validate WiX MSI packaging (`qt*-6.12.1.spdx`, `Qt6-LGPL-NOTICE.txt`, zero VirtualKeyboard/DXC files).

2. **Desktop Visualizer Performance Smoke (Windows & Linux)**: Play high-sample-rate `.7ZLAF` / FLAC tracks on Windows 11 (HiDPI scaling >= 125%) and Linux (both Wayland and X11/XWayland via Flatpak & AppImage); confirm smooth 60 FPS spectrum motion, tight transient sync with audio output, `< 2 ms` `paintEvent` time under verbose diagnostics, zero UI input lag when dragging sliders/resizing the window, and zero idle CPU drain when paused or minimized.

3. **Encoder V5 $\leftrightarrow$ V6 Dynamic UI Smoke**: Switch the encoder version selector between `V5` and `V6` across Encoder, Batch Convert, and CD Ripper surfaces; confirm every target format pill, header badge, specification description, CTA button label, and tooltip updates immediately without stale text; restart Studio to verify cold-start UI matches persisted `QSettings`; load an existing `.7ZLAF v5` track in the Player while `V6` encoder mode is active and confirm the Player/Inspector still displays `v5` for the loaded file while Encoder targets display `V6`.

4. **Desktop Diagnostics Smoke**: Toggle `diagnostics/verbose_logging` and `diagnostics/export_logs`, restart Studio to verify `QSettings` persistence, click **Export now**, confirm UTF-8 log creation under `<applicationDirPath>/ZLAF Logs`, and confirm a CD rip still writes `rip_log.txt` solely to the album rip directory.

5. **Linux Packaging Gate**: Build Flatpak against `org.kde.Platform//6.12` + `org.kde.Sdk//6.12` and AppImage against `aqtinstall` Qt `6.12.1`; launch both artifacts to verify theme plugins, file dialogs, visualizer smoothness, and audio playback.

6. **Android Unit & Build Gate**: Run `./gradlew :app:testDebugUnitTest :app:assembleDebug copyNamedDebugApk`, covering unit tests for RBJ biquad `0 dB` unity bypass, Fisher-Yates shuffle/unshuffle index restoration, and byte-identical compressed LZMA payload preservation across `.7ZLAF` v5 + `7ZART` tag rewrites.

7. **Android On-Device Smoke**: Verify Loop (`Off`/`All`/`One`), Shuffle, Volume/Mute + system MediaSession notification sync; toggle 10-band EQ bands and confirm audible filtering + live spectrum motion; edit/save tags and cover art on a SAF `.7ZLAF` v5 file; test online lookup candidate fill and clean offline error handling.

8. **Artifact Audit & CI**: Run `scripts/audit_artifacts.py` on desktop packages and the `0.0.0.4-a` APK; confirm all PR #45 CI workflows pass green.

### Explicitly Out of Scope (Deferred)

* Commercial-only Qt LTS builds beyond public **6.12.1**

* `.7ZLAF` encoding, V6 conversion, batch transcoding, or CD ripping / CTDB / optical drive APIs on Android

* Desktop-style exclusive hardware bit-perfect routing on Android (no direct ALSA/WASAPI equivalent in standard Android playback path)

* Desktop MSI `ProductVersion` or `beta2` → `beta3` version bump unless a separate release cut is requested