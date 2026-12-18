# Slint Beta 9 (`0.0.6.1-beta9`) Verification Matrix

Captured directly from `7ZLAF-Studio.exe` (`0.0.6.1-beta9`, Slint Royalty-Free Desktop 2.0) on Windows 11 via `ZLAF_SCREENSHOT_PAGE` and `ZLAF_SCREENSHOT_OUT` (`window().take_snapshot()`), using three first-party `.7ZLAF` test tracks with procedural `512×512` geometric cover art (`Sunset Prism`, `Glacial Aurora`, and `Pure White Sleeve Contrast Test`):

| File | Surface / Page | Key Configuration | Verification Focus |
|---|---|---|---|
| `01-settings-playback.png` | `Settings > Playback` | `audio/exclusive = true`, `ZLAF_SCREENSHOT_VERIFY = 1` | `Audio output device` selector, `Refresh audio devices`, `Verify bit-perfect capability`, and live WASAPI Exclusive verification readout |
| `02-player-exclusive-bypass.png` | `Music player` | `audio/exclusive = true`, `visualizer_art_colors = true` | Live `Exclusive (bit-perfect)` Output readout, dimmed/bypassed 10-band EQ & Volume sliders, and dual-hue album-art-recoloured visualizer |
| `03-fullscreen-blur-8px.png` | `Full screen` | `blurred_album_art_background = true`, `glass/blur = 8 px` | Shared `512 px` `soft_blur_backdrop()` Full Screen background + foreground cover art + `64 px` top-left thumbnail |
| `04-fullscreen-blur-0px.png` | `Full screen` | `blurred_album_art_background = true`, `glass/blur = 0 px` | `0 px` crisp unblurred `512 px` Full Screen background fast path |
| `05-fullscreen-blur-24px.png` | `Full screen` | `blurred_album_art_background = true`, `glass/blur = 24 px` | Maximum `24 px` deep soft-focus Full Screen wash |
| `06-fullscreen-art-bg-off.png` | `Full screen` | `blurred_album_art_background = false` | Background blur hidden (Aero light-shafts restored) while foreground center-stage cover art and `64 px` thumbnail stay preserved |
| `07-fullscreen-viz-art-colors.png` | `Full screen` | `fullscreen_mini_visualizer = true`, `visualizer_art_colors = true` | Frosted `76 px` stage visualizer tinted from `Sunset Prism` cover-art primary/secondary HSL hues above the bottom dock |
| `08-fullscreen-viz-classic.png` | `Full screen` | `fullscreen_mini_visualizer = true`, `visualizer_art_colors = false` | Classic Studio Aero visualizer palette (`#91bde0` bars, `#6ec8a0` / `#6ea0c8` L/R RMS) |
| `09-mini-short-title.png` | `Mini player (320×320)` | Short title (`Glacial Aurora`), `auto_hide = false` | Compact dynamic top vignette with tightly paired title/artist and visible transport dock |
| `10-mini-long-wrapped-bright-art.png` | `Mini player (320×320)` | Long wrapped title/artist over pure white top sleeve | Wrapped 3-line title + 2-line artist and dynamically expanded deeper/darker 5-stop top vignette |
| `11-mini-auto-hide-hidden.png` | `Mini player (320×320)` | `mini_player_auto_hide_controls = true`, `show-visualizer = true` | Bottom transport dock auto-hidden off hit-test while compact `44 px` visualizer glides down to the bottom edge |
| `12-mini-auto-hide-revealed-viz.png` | `Mini player (320×320)` | `mini_player_auto_hide_controls = true`, tap-revealed | Transport dock revealed above pointer/tap and compact `44 px` visualizer positioned cleanly above dock |
| `13-settings-appearance.png` | `Settings > Appearance` | Default appearance | Appearance settings modal and `0.0.6.1-beta9` runtime metadata line |
| `14-about-beta9.png` | `About` | Default appearance | `0.0.6.1-beta9` version identity, Beta 9 preview changelog entry, `AboutSlint`, and credit marks |
