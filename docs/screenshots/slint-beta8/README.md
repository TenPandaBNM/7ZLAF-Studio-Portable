# Slint Beta 8 (`0.0.6.1-beta8`) Workspace Album-Art Blur Verification Matrix

Captured directly from `7ZLAF-Studio.exe` (`0.0.6.1-beta8`, Slint Royalty-Free Desktop 2.0) on Windows 11 via `ZLAF_SCREENSHOT_PAGE` and `ZLAF_SCREENSHOT_OUT` (`window().take_snapshot()`), using two first-party `.7ZLAF` test tracks with `800×800` procedural geometric cover art (`Sunset Prism` warm crimson/amber and `Glacial Aurora` cool emerald/cobalt):

| File | Page | `album_art_background` | `glass/blur` | Verification focus |
|---|---|---|---|---|
| `01-player-blur-8px.png` | `Player` | `true` | `8 px` | Default 512 px soft-focus workspace backdrop + frosted cards + clean outer shell chrome |
| `02-player-blur-0px.png` | `Player` | `true` | `0 px` | `r == 0` unblurred 512 px fast path |
| `03-player-blur-24px.png` | `Player` | `true` | `24 px` | Maximum 24 px deep soft-focus frosted wash |
| `04-player-art-bg-off.png` | `Player` | `false` | `8 px` | Backdrop hidden while dynamic crimson-amber chrome retheming stays active |
| `05-queue-blur-8px.png` | `Queue` | `true` | `8 px` | Transparent page wrapper with high-contrast Queue table well |
| `06-queue-art-bg-off.png` | `Queue` | `false` | `8 px` | Queue page with backdrop disabled and dynamic chrome preserved |
| `07-cd-ripper-blur-8px.png` | `CD ripper` | `true` | `8 px` | Transparent `ScrollView` wrapper + legible controls and input wells |
| `08-cd-ripper-art-bg-off.png` | `CD ripper` | `false` | `8 px` | CD ripper with backdrop disabled and dynamic chrome preserved |
| `09-settings-appearance.png` | `Settings > Appearance` | `true` | `8 px` | Settings modal over workspace backdrop (`0.0.6.1-beta8` runtime line) |
| `10-player-track2-transition.png` | `Player` (`Track 1 → Track 2`) | `true` | `8 px` | Forced track-change invalidation updates both soft-focus backdrop and dynamic palette |
| `11-about-beta8.png` | `About` | `true` | `8 px` | `0.0.6.1-beta8` identity, preview history, `AboutSlint`, and credit marks |
