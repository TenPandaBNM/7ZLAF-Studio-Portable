# Legacy Historical Python Reference Source (`legacy/`)

Starting with `0.0.6.1-beta2-cpp`, 7ZLAF Studio's primary desktop engine (`lib7zlaf` in `include/` and `src/`), Qt 6 Widgets desktop application (`apps/studio/`), and CLI (`apps/cli/`) are written in native C11/C++23 and built from the root `CMakeLists.txt` via `python scripts/build.py`.

This `legacy/` directory retains only first-party historical Python/C reference source files (zero third-party wheels, shared objects, FFmpeg binaries, or portable `.7z` archives) so they remain available for bidirectional bit-exact parity testing (`tests/parity/test_native_c_major.py`), registry fallback parity testing (`tests/parity/test_installer.py`), and release-history extraction (`scripts/sync_changelog.py`):

- **`python_qt_preview/`** — Historical first-party Python reference encoder/services (`low_end_encoder.py`, `encoder_benchmark.py`, `media_services.py`, etc.) used by `tests/parity/` to verify C++23 ↔ Python bit-exact container compatibility.
- **`python_classic/`** — Historical first-party Python / C11 source (`windows/`, `linux/`, `requirements/`, `codec/_7zlaf_fast.c`).

Historical prebuilt Linux runtime binaries (`linux_portable/`) and `.7z` portable archives (`archives/`) have been removed from the branch as part of the `0.0.6.1-beta2-cpp` licensing remediation (see `docs/licensing/LICENSE_REVIEW.md`).
