# Slint Studio preview (WSL / Linux)

Captured on **Ubuntu-24.04 WSL2** with WSLg (`DISPLAY=:0`), binary from `~/build-slint-wsl/7zlaf-studio` on branch `cursor/slint-ui-migration` (original app logo restored).

| File | View |
|------|------|
| `01-player.png` | Music player |
| `01-stage.png` | Play queue |
| `02-settings.png` | Settings overlay (Appearance) |
| `03-about.png` | About overlay (changelog snippet + AboutSlint) |
| `04-changelog.png` | Full change log overlay |
| `05-cd-ripper.png` | CD ripper page |
| `05-mini-player-page.png` | Portrait mini player window |

Pages were opened via `ZLAF_SCREENSHOT_PAGE=…` and captured with an X11 window grab (WSLg does not expose the window to Win32 `EnumWindows` / root `ImageGrab`).

Also set `ZLAF_SCREENSHOT_OUT=/path/shot.bmp` to have the app render its own window to a BMP after 1.5 s and exit; this works on Windows and Linux without a desktop grab.
