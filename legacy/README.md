# Legacy Historical Python Implementations & Portable Archives (`legacy/`)

Starting with `0.0.6.1-beta1-cpp`, 7ZLAF Studio's primary desktop engine (`lib7zlaf` in `include/` and `src/`), Qt 6 Widgets desktop application (`apps/studio/`), and CLI (`apps/cli/`) are written in native C11/C++23 and built from the root `CMakeLists.txt` via `python scripts/build.py`.

This `legacy/` directory isolates the retired historical Python codebases and prebuilt portable archives so they do not clutter the main C++23 / Qt 6 / Android source tree while remaining available for bidirectional bit-exact parity testing (`tests/parity/test_native_c_major.py`) and release-history extraction (`scripts/sync_changelog.py`):

- **`python_qt_preview/`** — Historical Python / PySide6 prototype (`qt_preview.py`, `low_end_encoder.py`, `encoder_benchmark.py`, `media_services.py`, and its unit tests).
- **`python_classic/`** — Retired legacy Python / Tkinter Windows (`windows/`) and Linux (`linux/`) implementations, pinned Python requirement manifests (`requirements/`), and the standalone C11 v5 decoder (`codec/_7zlaf_fast.c`).
- **`linux_portable/`** — Historical tracked Linux portable runtime tree (`libs/`, `bin/`, `vendor/`, `bundle_manifest.json`); subject to the distribution quarantine documented in `docs/licensing/LICENSE_REVIEW.md`.
- **`archives/`** — Historical `.7z` portable release archives.
