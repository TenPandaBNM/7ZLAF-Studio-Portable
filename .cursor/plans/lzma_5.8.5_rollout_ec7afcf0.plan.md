---
name: LZMA 5.8.5 rollout
overview: "On Security-Update / PR #45: finish liblzma v5.8.5, Qt 6.12.1 desktop packaging, Diagnostics verbose + ZLAF Logs export, and raise Android 7ZLAF Player from decode-only 0.0.0.3-a to Studio-grade player parity as 0.0.0.4-a."
todos:
  - id: cache-refresh
    content: Invalidate or harden build/_deps xz FetchContent reuse so GIT_TAG v5.8.5 is actually built
    status: completed
  - id: version-gate
    content: Add test_lib7zlaf assert that linked liblzma is >= 5.8.5
    status: completed
  - id: copying-check
    content: Diff third_party/licenses/liblzma-COPYING.0BSD.txt against upstream v5.8.5; refresh if needed
    status: completed
  - id: qt-windows-612
    content: Build/package Windows Studio against Qt 6.12.1 and refresh SPDX + Qt6-LGPL-NOTICE from 6.8.3
    status: completed
  - id: qt-linux-612
    content: Bump Flatpak to org.kde.Platform/Sdk 6.12 and install Qt 6.12.1 for AppImage/CI Linux builds
    status: completed
  - id: qt-docs-audit
    content: Update README/HOW_IT_WORKS/licensing audits and MSI tests for Qt 6.12.1 version strings
    status: completed
  - id: verbose-log-toggle
    content: Add Diagnostics verbose-logging QSettings toggle and richer terminal detail when enabled
    status: completed
  - id: verbose-log-export
    content: Export/append session logs to ZLAF Logs under applicationDirPath with Diagnostics export control
    status: completed
  - id: android-player-parity
    content: "Android 0.0.0.4-a: shuffle/loop/volume, Settings, richer now-playing, EQ + spectrum"
    status: completed
  - id: android-tags-lookup
    content: "Android: .7ZLAF tag/art edit + strict-TLS MusicBrainz/iTunes/CAA lookup"
    status: completed
  - id: android-deps-docs
    content: Bump Android versionCode/name, refresh Media3/deps/licenses, update HOW_IT_WORKS/Android docs
    status: pending
  - id: changelog-note
    content: Record liblzma 5.8.5, Qt 6.12.1, verbose-log, and Android 0.0.0.4-a in changelog/About
    status: completed
  - id: verify-build
    content: Desktop rebuild/CTest/MSI + Android assemble/copyNamedDebugApk + PR CI on Security-Update
    status: completed
isProject: false
---

# Security + Qt + Diagnostics + Android player upgrade plan

## Target versions

| Component | Current | Target |
|---|---|---|
| FetchContent `liblzma` | pin 5.8.5 (cache may still be 5.8.1) | **v5.8.5** actually linked |
| Windows Qt / MSI | **6.8.3** | **6.12.1** |
| Linux Flatpak | `org.kde.Platform` **6.8** | **6.12** |
| Android app | **0.0.0.3-a** (`versionCode` 3) | **0.0.0.4-a** (`versionCode` 4) |

## Part A — liblzma v5.8.5

Already pinned in [`CMakeLists.txt`](CMakeLists.txt). Still: harden [`scripts/build.py`](scripts/build.py) FetchContent cache reuse; assert ≥ 5.8.5 in [`tests/cpp/test_lib7zlaf.cpp`](tests/cpp/test_lib7zlaf.cpp); diff COPYING vs upstream; leave [`src/xz_codec.cpp`](src/xz_codec.cpp) single-thread APIs unchanged.

## Part B — Verbose terminal + `ZLAF Logs`

Diagnostics toggles in Studio: `diagnostics/verbose_logging`, `diagnostics/export_logs` + Export now → `<applicationDirPath>/ZLAF Logs`. Extend [`zlaf_qt_styles.hpp`](apps/studio/zlaf_qt_styles.hpp) / [`zlaf_qt_window.cpp`](apps/studio/zlaf_qt_window.cpp). Do not move CD `rip_log.txt`.

## Part C — Qt 6.8.3 → 6.12.1

- Windows: SDK 6.12.1, rebuild + `windeployqt`, refresh [`Qt6-LGPL-NOTICE.txt`](third_party/licenses/Qt6-LGPL-NOTICE.txt) and `qt*-6.12.1.spdx`, keep VirtualKeyboard/DXC exclusions.
- Flatpak: [`linux-flatpak.yaml`](packaging/linux/linux-flatpak.yaml) `runtime-version: '6.12'`; CI installs Platform/Sdk 6.12.
- AppImage/CI: install Qt **6.12.1** via aqtinstall (not apt-only).
- Add `find_package(Qt6 6.12 REQUIRED …)` for the GUI target; update docs/audits/release notes that still say 6.8.3 / Platform 6.8.

## Part D — Android player to a higher standard (`0.0.0.4-a`)

### Baseline today (`0.0.0.3-a`)

Solid **decode-and-play** companion (`com.github.tenpandabnm.zlafplayer`): SAF queue, `.7ZLAF` v1–v5 + `7ZART` v1–v3, platform MediaCodec formats, MediaSession, read-only title/artist + art, About/licenses. **Missing** vs desktop Studio player: EQ, spectrum, volume/mute, shuffle/loop modes, Settings page, tag write, online lookup, encode/CD.

### Scope for this PR (Studio **player** parity — not full Studio)

Ship Android as a first-class **player**, not a ripper/encoder:

1. **Transport & queue** — Loop Off / All / One; shuffle; volume + mute; richer now-playing (album/year/genre + V6 provenance when present); keep MediaSession/notification in sync ([`PlayerController.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/PlayerController.kt), [`ZlafMediaSessionService.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/ZlafMediaSessionService.kt), [`PlayerScreen.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/ui/PlayerScreen.kt), [`QueueStore.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/queue/QueueStore.kt)).
2. **Settings surface** — real Settings screen (theme/expressive already partial; add playback defaults, online-lookup toggle, EQ enable). Persist with existing SharedPreferences patterns.
3. **10-band EQ + spectrum** — implement in the PCM path of [`AudioEngine.kt`](android/app/src/main/java/com/github/tenpandabnm/zlafplayer/player/AudioEngine.kt) (RBJ peaking bands aligned with desktop labels; FFT/spectrum bars on now-playing). Bypass EQ when not enabled.
4. **Tags & artwork** — edit/save common fields + cover for **`.7ZLAF` v5** (zero-reencode metadata update, matching desktop first-party tagger intent); keep read path for other formats; optional write for FLAC/MP3/M4A only if low-risk MediaStore/SAF write helpers fit without FFmpeg.
5. **Online lookup** — strict HTTPS MusicBrainz / Cover Art Archive / iTunes candidate search (user-initiated), with `INTERNET` permission and About disclosure; no auto-upload of audio.
6. **Identity & deps** — bump to `versionName 0.0.0.4-a` / `versionCode 4` in [`android/app/build.gradle.kts`](android/app/build.gradle.kts); refresh Media3 (currently 1.11.1) to current stable; keep `org.tukaani:xz` unless a newer 0BSD release is clearly better; regenerate `OPEN_SOURCE_LICENSES.txt` / About as needed.
7. **Docs** — [`android/README.md`](android/README.md), [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md) Android section, licensing inventories, release-notes APK line.

### Explicitly deferred (not this PR)

- `.7ZLAF` encode / V6 conversion / batch convert on Android
- CD ripping / CTDB / optical APIs
- Desktop bit-perfect exclusive routing (no direct ALSA/WASAPI analogue)

## Part E — Changelog and verification

Changelog / About entries for: liblzma 5.8.5, Qt 6.12.1 / Platform 6.12, Diagnostics verbose + `ZLAF Logs`, Android **0.0.0.4-a** player upgrade.

### Verification

1. Desktop: clean xz + Qt 6.12.1 build, CTest, MSI SPDX/notices, verbose log export smoke
2. Android: `./gradlew :app:assembleDebug` (or project copyNamedDebugApk); manual smoke — shuffle/loop/volume, EQ/spectrum visible, tag save on a `.7ZLAF`, lookup fills missing fields when online
3. `scripts/audit_artifacts.py` clean on new APK if used in CI
4. PR #45 CI green

## Out of scope

- Commercial-only Qt LTS builds beyond public **6.12.1**
- Android encode/CD Studio port
- Desktop MSI ProductVersion / beta2 → beta3 unless a separate release cut is requested
