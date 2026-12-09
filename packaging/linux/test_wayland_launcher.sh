#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/zlaf-launcher-test.XXXXXXXX")"
trap 'rm -rf -- "$STAGE"' EXIT
mkdir -p "$STAGE/usr/bin"
cp "$ROOT/appimage/AppRun" "$STAGE/AppRun"
chmod +x "$STAGE/AppRun"
printf '%s\n' \
  '#!/bin/sh' \
  'set -eu' \
  'test "${QT_QPA_PLATFORM:-}" = wayland' \
  'if [ -z "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]; then test -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0"; fi' \
  'test -z "${DISPLAY:-}"' \
  > "$STAGE/usr/bin/7zlaf-studio"
chmod +x "$STAGE/usr/bin/7zlaf-studio"

for option in '' --qt-preview --first-run-setup; do
  if [[ -z "$option" ]]; then
    WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$STAGE/AppRun"
  else
    WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$STAGE/AppRun" "$option"
  fi
done
WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$STAGE/AppRun" "/tmp/My Track.7ZLAF"
if [[ -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0" ]]; then
  env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET "$STAGE/AppRun"
fi
if env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET XDG_RUNTIME_DIR="$STAGE" "$STAGE/AppRun" >/dev/null 2>&1; then
  echo 'Launcher accepted a missing Wayland session.' >&2
  exit 1
fi
if WAYLAND_DISPLAY=wayland-test "$STAGE/AppRun" --classic >/dev/null 2>&1; then
  echo 'Launcher accepted the X11 classic app.' >&2
  exit 1
fi
if WAYLAND_DISPLAY=wayland-test "$STAGE/AppRun" -platform xcb >/dev/null 2>&1; then
  echo 'Launcher accepted an X11 platform override.' >&2
  exit 1
fi
echo 'Wayland-only native C++23 launcher checks passed.'
