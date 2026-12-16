# Legacy Historical Python Reference Source (`legacy/`)

Starting with `0.0.6.1-beta2-cpp`, 7ZLAF Studio's primary desktop engine (`lib7zlaf` in `include/` and `src/`), desktop application (`apps/studio/`), and CLI (`apps/cli/`) are written in native C11/C++23 and built from the root `CMakeLists.txt` via `python scripts/build.py`.

**Phase 5 status:** changelog history, parity fixtures, installer checks, and the playback harness no longer import or compile sources from this tree. `legacy/` remains on disk only until Phase 5.4 (`git rm -r legacy/`) after CI is green with zero remaining reads.

Frozen replacements:

- `assets/changelog_history.json` — production release notes formerly in classic `CHANGELOG_DATA`
- `tests/parity/fixtures/legacy_v0/` — golden `.7zlaf` corpus + `manifest.json`
- `7zlaf-cli --headless-playback-test` — native null/default sink harness

Contents still present (do not reintroduce into CI setup):

- **`python_qt_preview/`** — Historical first-party Python reference encoder/services.
- **`python_classic/`** — Historical first-party Python / C11 source (`windows/`, `linux/`, `requirements/`, `codec/_7zlaf_fast.c`).

Historical prebuilt Linux runtime binaries (`linux_portable/`) and `.7z` portable archives (`archives/`) have already been removed (see `docs/licensing/LICENSE_REVIEW.md`).
