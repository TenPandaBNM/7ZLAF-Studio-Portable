# ADR-002: Adopt Slint Royalty-Free Desktop 2.0 as Default Ship UI

- **Date:** 2026-12-16
- **Status:** Accepted
- **Supersedes:** ADR-001 §1.4 Slint licensing exclusion and the “Ultimate++ as unified default” ship decision. ADR-001 remains historical context for the retired Ultimate++ vertical-slice gates. Ultimate++ sources and the `upp` CMake UI option have been removed; Slint RF is the sole default desktop Studio UI.
- **Evaluated Candidates:** Slint `1.x` under **Royalty-Free Desktop, Mobile, and Web Applications License 2.0**; retired Ultimate++ `v2026.1` (`BSD-2-Clause`); optional Qt 6 Widgets (`LGPL-3.0`) dual-track / `win32` scaffold.

---

## 1. Context

ADR-001 excluded Slint because Royalty-Free Desktop is non-OSI source-available (with mandatory attribution) and the FOSS alternative is `GPL-3.0`. Project priorities have shifted toward a declarative UI toolkit with a modern C++ binding surface while **keeping the application MIT** and avoiding GPL infection of first-party code.

Slint Royalty-Free Desktop 2.0 permits proprietary or permissively licensed desktop applications when attribution conditions are met. First-party Studio code (`apps/studio/logic`, `apps/studio/platform`, `lib7zlaf`, packaging) remains MIT; Slint itself is not relicensed under MIT.

---

## 2. Decision

1. **Sole default ship UI:** Slint `1.x` (`-DZLAF_STUDIO_UI=slint`; `auto` requires Slint via installed package or `rustc`+`cargo` FetchContent and fails clearly otherwise).
2. **License path:** Royalty-Free Desktop 2.0 — **not** GPL-3.0 — for shipped Studio binaries.
3. **Attribution (mandatory):** Display the standard-widget `AboutSlint` control in Settings/About (reachable from the primary shell chrome). Stage `licenses/Slint-Royalty-Free-2.0.txt` in build/MSI/Linux payloads for Slint builds.
4. **Application license unchanged:** First-party code stays MIT; third-party notices remain under their upstream terms.
5. **Retention / removal:** Keep `zlaf_studio_logic` / `zlaf_studio_platform`. **Ultimate++ is removed** (`apps/studio/upp/`, `third_party/upp/`, `cmake/UppGui.cmake`, `ZLAF_STUDIO_UI=upp`). Optional dual-track remains `-DZLAF_STUDIO_UI=qt|win32` only.
6. **Windows packaging:** MSI-only releases (`*-x64.msi`). Slint runtime DLLs are allowed in Slint MSI stages; do not ship Burn `Setup.exe` unless explicitly requested.

---

## 3. Build Integration (Phase 0)

- CMake: `find_package(Slint)` and/or `FetchContent` (`GIT_TAG release/1`, `SOURCE_SUBDIR api/cpp`), `slint_target_sources`, link `Slint::Slint`, Windows `POST_BUILD` copy of `$<TARGET_RUNTIME_DLLS:...>`.
- `scripts/build.py --ui slint` (and `auto` → `slint` when available).
- Scaffold: `apps/studio/slint/` shell + `--self-test` for `test_7zlaf_studio_gui`.

---

## 4. Consequences

- **Positive:** Declarative UI, clearer separation from domain logic, RF path avoids GPL copyleft on the ship binary when `AboutSlint` is present.
- **Trade-offs:** Non-OSI Slint RF terms require ongoing attribution compliance; Windows/Linux builds need Rust/`cargo` (or a preinstalled Slint package) for FetchContent; runtime may include Slint shared libraries.
- **Follow-on:** Ultimate++ frontend and vendored tree deleted; CI/release/packaging default to `--ui slint`.
- **Non-goals for Phase 0:** Full page polish, audio/#54 work, legacy decoupling, and CI OIDC workflows owned by other tracks.
