# Linux builds and desktop smoke tests in Docker

Reproduces the ubuntu-24.04 CI Linux job from a Windows (Docker Desktop) host, then
smoke-tests the AppImage inside real KDE/Selkies desktops from
[linuxserver/webtop](https://docs.linuxserver.io/images/docker-webtop/).

## 1. Headless build + AppImage (`zlaf-linux-builder`)

```powershell
docker build -t zlaf-linux-builder:beta7 packaging/linux/docker

# Build the working tree (mounted read-only) ...
docker run --rm -v "${PWD}:/src:ro" -v zlaf-linux-work:/work `
  -v zlaf-cargo-registry:/root/.cargo/registry `
  -v "${PWD}/packaging/linux/dist/docker:/out" zlaf-linux-builder:beta7

# ... or a pushed branch/tag instead of the working tree
docker run --rm -e ZLAF_GIT_REF=cursor/slint-beta7-parity -v zlaf-linux-work:/work `
  -v zlaf-cargo-registry:/root/.cargo/registry `
  -v "${PWD}/packaging/linux/dist/docker:/out" zlaf-linux-builder:beta7
```

`build_in_container.sh` runs `scripts/build.py --ui slint --test` under Xvfb (CTest +
`--self-test`), packages the AppImage with the pinned `appimagetool` 1.9.1, re-runs
`--self-test` from the AppImage, and writes binaries, logs and `SHA256SUMS-linux.txt` to
`/out`. The named volumes keep the Slint/Cargo build, so reruns are incremental.

## 2. GUI smoke test in the webtop desktops

The `linux-desktops` compose project (`F:\Docker\compose\linux-desktops`) bind-mounts each
desktop's `/config` from `F:\Docker\distros\<distro>`, so artifacts are copied there:

| Container | Image | Web UI |
|---|---|---|
| `linux-kubuntu` | `lscr.io/linuxserver/webtop:ubuntu-kde` | http://localhost:3001 |
| `linux-manjaro` | `lscr.io/linuxserver/webtop:arch-kde` | http://localhost:3011 |
| `linux-fedora-kde` | `lscr.io/linuxserver/webtop:fedora-kde` | http://localhost:3021 |
| `linux-fedora-gnome` | `lscr.io/linuxserver/webtop:latest` (Selkies desktop) | http://localhost:3031 |

```powershell
$d = "F:\Docker\distros\kubuntu\zlaf-beta7"; New-Item -ItemType Directory -Force $d
Copy-Item packaging/linux/dist/docker/*.AppImage "$d\zlaf.AppImage"
[IO.File]::WriteAllText("$d\webtop_smoke.sh", ((Get-Content -Raw packaging/linux/docker/webtop_smoke.sh) -replace "`r",""))
docker exec -u abc linux-kubuntu bash /config/zlaf-beta7/webtop_smoke.sh /config/zlaf-beta7/zlaf.AppImage /config/zlaf-beta7/smoke
```

The script adopts the live session's `WAYLAND_DISPLAY` / `DISPLAY` / D-Bus address, isolates
settings with `XDG_CONFIG_HOME`, runs `--self-test`, and launches the GUI on each
`ZLAF_SCREENSHOT_PAGE` (default `player settings add-files`; `add-files` opens the real file
picker). Results land in `smoke/summary.txt` and `smoke/gui-<page>.log`.

## Known container limits

- No GPU: Mesa prints EGL/ZINK warnings and Slint renders through software GL.
- The KDE images run Plasma on Wayland; none ship `spectacle`/`grim`, and the Selkies
  stream does not appear in headless browser captures, so screenshots need a person at the
  web UI.
- `webtop:latest` is a Selkies/labwc desktop on Ubuntu, not GNOME. Its
  `org.freedesktop.portal.Desktop` is the Selkies server, which accepts FileChooser requests
  without a desktop dialog.
- No audio hardware or optical drive: playback devices and CD ripping are not covered.
