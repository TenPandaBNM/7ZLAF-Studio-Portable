<p align="center">
  <img src="assets/pandaco-logo.png" width="220" alt="PandaCo LZMA logo">
</p>

# PandaCo LZMA

A ground-up LZMA / LZMA2 compressor and library, based on the **public-domain
LZMA SDK 26.07** from 7-Zip (Igor Pavlov), engineered to beat **XZ Utils /
liblzma** on ratio, speed, threading, safety and API ergonomics.

The library itself is **libbamboozmr** — bamboo + ooze + ZMR: the
panda's food, Ace's slime, and the range coder at the algorithm's
heart (with a nod to "bamboozle"). The name was Ace's pick from the
project's naming session, agreed by Benjamin.

Separate project from 7ZLAF Studio Portable. No XZ Utils code is copied:
the baseline is the public-domain SDK, and new code is written for PandaCo.

## Building the CLI

Prerequisites: CMake, a C11 compiler, and a **7z tool on PATH**
(`7zz`/`7z` on Linux/macOS; 7-Zip on Windows) - the fetch script needs
it to extract the SDK archive.

```sh
scripts/fetch-sdk.sh          # download, verify and extract the LZMA SDK + spec vectors
cmake -S . -B build/cli -DCMAKE_BUILD_TYPE=Release
cmake --build build/cli       # produces build/cli/pandaco (pandaco.exe on Windows)
```

On Windows, run `scripts\fetch-sdk.ps1` (or `scripts\fetch-sdk.bat`)
instead of the shell script (it checks `7z.exe` on `PATH`, standard
7-Zip install folders, and Windows `tar.exe`), then run the CMake
commands from an **x64 Native Tools Command Prompt** (or after calling
`vcvars64.bat` for MSVC). Single-config generators (`NMake Makefiles`,
`Ninja`) produce `build\cli\pandaco.exe`; multi-config Visual Studio
generators require `cmake --build build/cli --config Release` and
produce `build\cli\Release\pandaco.exe`.

Works on Linux (gcc/clang) and Windows (MSVC or MinGW via CMake).
The CLI compresses/decompresses the classic .lzma format
(interoperable with `xz --format=lzma`), presets -0..-9, -z/-d/-t,
--json stats, strict flag checking, DOS theme and banner per DESIGN.

## Status
v0.0.5-alpha (in development) — 31 Dec 2026
- SDK 26.07 downloaded and checksum-verified (see `docs/BASELINE.md`)
- SDK extracted under `vendor/` (git-ignored; re-fetch with `scripts/fetch-sdk.sh`)
- Design, targets and benchmark protocol written before any optimisation claims

## The bar: XZ Utils 5.8.5
Latest upstream found 30 Dec 2026: **5.8.5 (2026-12-03)**.
We do not claim "better" until `bench/` shows it, on the same machine,
same corpora, same dictionary sizes. Targets are in `docs/DESIGN.md`.

## Build the upstream baseline first
```sh
scripts/fetch-sdk.sh          # verifies SHA-256, extracts to vendor/
scripts/build-baseline.sh     # builds the SDK's own LzmaUtil as-is
tests/roundtrip.sh            # encode/decode round-trip vs xz
```

## Layout
- `include/pandaco/` — public C11 API (to be designed, docs/DESIGN.md §4)
- `src/` — PandaCo code (new, not SDK copies once the fork point is tagged)
- `vendor/` — pristine SDK, git-ignored, checksum-pinned
- `bench/` — benchmark harness and corpora notes
- `docs/` — baseline facts, design, roadmap
