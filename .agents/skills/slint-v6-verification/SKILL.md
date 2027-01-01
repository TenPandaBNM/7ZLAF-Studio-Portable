---
name: slint-v6-verification
description: >-
  Build, self-test, UI-test, screenshot-capture, and WCAG-audit workflow for
  the 7ZLAF Studio Slint V6 desktop interface on Windows (build-slint). Use
  whenever verifying Slint UI changes, running ui-tests, or capturing V6
  screenshots.
---

# Slint V6 Verification & Screenshot Runbook

Follow these steps in order after editing `apps/studio/slint/*` so `build-slint\7ZLAF-Studio.exe` is never stale relative to `.slint` sources:

## 1. Standalone Slint Compile Check (Fast Syntax & Loop Gate)
```powershell
f:\7ZLAF-Studio-Portable\build-slint\_deps\slint-build\slint-compiler.exe f:\7ZLAF-Studio-Portable\apps\studio\slint\studio_shell.slint > $null
```
Fix any errors or new binding-loop warnings before running a full C++ link.

## 2. Incremental CMake Build, Self-Test & CTest
```powershell
cmake --build f:\7ZLAF-Studio-Portable\build-slint --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
f:\7ZLAF-Studio-Portable\build-slint\7ZLAF-Studio.exe --self-test
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
ctest --test-dir f:\7ZLAF-Studio-Portable\build-slint --output-on-failure
```

## 3. Live `slint-testing` Pytest Suite & Python/XD Regression
- Always pass `-o cache_dir="$env:TEMP\pytest_cache_zlaf"` to avoid read-only `.pytest_cache` errors under `ui-tests/`.
- In `slint_testing` tests, call `el.single_click(slint_testing.PointerEventButton.Left)` (positional `button` is required) or `el.invoke_accessible_default_action()`.
```powershell
$env:ZLAF_STUDIO_UI_TEST_BIN = "f:\7ZLAF-Studio-Portable\build-slint\7ZLAF-Studio.exe"
f:\7ZLAF-Studio-Portable\ui-tests\.venv\Scripts\pytest.exe -v -o cache_dir="$env:TEMP\pytest_cache_zlaf" f:\7ZLAF-Studio-Portable\ui-tests\tests
f:\7ZLAF-Studio-Portable\.venv\Scripts\python.exe -m unittest discover -s f:\7ZLAF-Studio-Portable\tests -p "test_*.py" -v
```

## 4. Parallel V6 Screenshot Matrix & Visual Audit Checklist
```powershell
f:\7ZLAF-Studio-Portable\.venv\Scripts\python.exe f:\7ZLAF-Studio-Portable\scripts\capture_v6_screenshots.py --capture
```
Inspect contact sheets and key light/dark/responsive shots (`1440×900`, `1200×800`, `860×620`, `200%`, `320×320` Mini, Fullscreen) verifying:
1. **Polarity & WCAG contrast**: dark-in-dark / light-in-light across `dark`, `light`, `extra-dark`, `extra-light`, especially on bright **Green** and **Sunset** art-tints (`PlayOrb` glyph `>= 3:1`, labels `>= 4.5:1`).
2. **Responsive fit**: zero clipped EQ band labels (`31..16k`), right-rail Visualiser, dialog footers (`#55`), or table columns at `1200×800`, `860×620`, and `200%`.
3. **Fallback & chrome**: wordmark-free `app-emblem` on no-art states, unmuted `70%` screenshot volume pose, and soft-focus album-art backdrop blur active behind frosted workspace cards.
