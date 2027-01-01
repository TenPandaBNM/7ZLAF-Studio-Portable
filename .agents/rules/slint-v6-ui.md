---
trigger: model_decision
description: Apply when creating, editing, testing, or auditing Slint desktop UI files (apps/studio/slint/*), V6 themes/components, screenshot harnesses, or Slint ui-tests (ui-tests/*) in 7ZLAF Studio Portable.
---

# Slint V6 Desktop UI Guardrails

When modifying `apps/studio/slint/*`, `scripts/capture_v6_screenshots.py`, or `ui-tests/*`:

## 1. V6 Visual & Brand Invariants
- **Four preserved themes**: Keep `dark` (current teal-slate default) and `light` (current light) base tokens intact; `extra-dark` (`#0B1B33` navy) and `extra-light` (`#F2F6FB` pale) extend the same layout and components.
- **Polarity rule**: Surfaces, `GlassButton`s, `TransportPill`, `PlayOrb`, and `SpectrumVisualiser` wells stay **dark-in-dark and light-in-light**. `Theme.art-tint` / `Theme.art-tint-secondary` recolour rims, active fills, badges, sliders, and visualiser bars without inverting control polarity.
- **Light-theme glyph & pill contrast**: Never put white glyphs on bright silver/light `PlayOrb` cores or bright `art-tint` pills. Clamp light-polarity `PlayOrb` glyphs and `Library` pill ink to deep navy (`#0b1f36` / `#0d233d`-biased) so bright tints (Sunset, Teal, Green) clear **>= 3:1** (icons) and **>= 4.5:1** (text).
- **No-artwork fallback**: Always use wordmark-free `BrandAssets.app-emblem` (`assets/7zlaf-studio-emblem-256.png`) for missing-artwork wells, watermarks, and modal headers — never the wordmarked logo in cover placeholders.
- **Honest b5 feature truth**: Never invent controls or claims the backend lacks (no AccurateRip, no EQ preset combo, exact 4 V6 encoder strings, conditional 9th `Developer` Settings tab, concept-only disclosure on persistent library indexing).

## 2. Slint 1.19 Technical Pitfalls
- **`color.mix(other, factor)` argument order**: In Slint, `a.mix(b, f)` returns **`f * a + (1 - f) * b`** (`f` weights receiver `a`, opposite of CSS/GLSL `mix`). Verify mix weights mathematically (`tint.mix(#0d233d, 0.18)` = 18% tint + 82% `#0d233d`).
- **Separate `SharedGlobals` per `Window`**: `MiniPlayerWindow::create()` owns an independent `SharedGlobals` instance from `StudioShell::create()`, and `Theme` is not exported to C++. Always forward theme and palette updates explicitly via `MiniPlayerWindow::invoke_apply_color_theme(...)` and `invoke_apply_art_tint(...)`.
- **Custom button accessibility (`slint-testing`)**: Every `Rectangle`-based interactive control with `accessible-role: button` (`GlassButton`, `PlayOrb`, `IconToggle`, `TogglePill`, `ModeSegmentBtn`, `OrganiseMenuItem`) **must** set `accessible-enabled: root.enabled;` (or `true`), otherwise `slint-testing` reports `accessible_enabled == False`. Preserve all `StudioShell::nav-*`, `page-*`, and `transport-*` IDs.
- **Inline `Path` stretch & binding loops**: Slint `Path` defaults to `horizontal-stretch: 1; vertical-stretch: 1;` — explicitly set both to `0` on inline `Path` icons/chevrons inside buttons so pills stay compact. Use explicit heights (not `preferred-height`) on bars whose children depend on `root.width`, and prefer `ScrollView.content-y` over deprecated `viewport-y`.
- **Monochrome vector icons**: Author V6 icons under `assets/icons/v6/*.svg` with `viewBox="0 0 24 24"`, `fill="currentColor"`, and zero `stroke` attributes so Slint `Image.colorize` tints cleanly.
