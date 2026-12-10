#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/zlaf-launcher-test.XXXXXXXX")"
trap 'rm -rf -- "$STAGE"' EXIT
mkdir -p "$STAGE/usr/bin" "$STAGE/app/bin"

tr -d '\r' < "$ROOT/appimage/AppRun" > "$STAGE/AppRun"
chmod +x "$STAGE/AppRun"

grep -qF 'exec "/app/bin/7zlaf-studio" "$@"' "$ROOT/flatpak/zlaf-studio-launcher" || {
  echo 'Flatpak launcher does not exec /app/bin/7zlaf-studio as expected.' >&2
  exit 1
}
tr -d '\r' < "$ROOT/flatpak/zlaf-studio-launcher" | sed "s|\"/app/bin/7zlaf-studio\"|\"$STAGE/app/bin/7zlaf-studio\"|" > "$STAGE/zlaf-studio-launcher"
chmod +x "$STAGE/zlaf-studio-launcher"

printf '%s\n' \
  '#!/bin/sh' \
  'set -eu' \
  'test "${QT_QPA_PLATFORM:-}" = wayland' \
  'if [ "${1:-}" != "--self-test" ] && [ -z "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]; then test -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0"; fi' \
  'test -z "${DISPLAY:-}"' \
  "printf '%s\\n' \"\$@\" > \"$STAGE/forwarded_args\"" \
  > "$STAGE/usr/bin/7zlaf-studio"
chmod +x "$STAGE/usr/bin/7zlaf-studio"
cp "$STAGE/usr/bin/7zlaf-studio" "$STAGE/app/bin/7zlaf-studio"
chmod +x "$STAGE/app/bin/7zlaf-studio"

check_launcher() {
  local label="$1"
  local launcher="$2"

  for option in '' --qt-preview --first-run-setup; do
    if [[ -z "$option" ]]; then
      WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher"
    else
      WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" "$option"
    fi
  done
  rm -f "$STAGE/forwarded_args"
  WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" "/tmp/My Track.7ZLAF"
  if ! grep -Fqx '/tmp/My Track.7ZLAF' "$STAGE/forwarded_args"; then
    echo "$label did not forward the audio file path to 7zlaf-studio." >&2
    exit 1
  fi
  rm -f "$STAGE/forwarded_args"
  WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" --qt-preview "/tmp/Album Side A.flac"
  if ! grep -Fqx '/tmp/Album Side A.flac' "$STAGE/forwarded_args"; then
    echo "$label dropped a file path when stripping --qt-preview." >&2
    exit 1
  fi
  env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET XDG_RUNTIME_DIR="$STAGE" DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" --self-test
  if [[ -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0" ]]; then
    env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET "$launcher"
  fi
  if env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET XDG_RUNTIME_DIR="$STAGE" "$launcher" >/dev/null 2>&1; then
    echo "$label accepted a missing Wayland session." >&2
    exit 1
  fi
  if WAYLAND_DISPLAY=wayland-test "$launcher" --classic >/dev/null 2>&1; then
    echo "$label accepted the X11 classic app." >&2
    exit 1
  fi
  if WAYLAND_DISPLAY=wayland-test "$launcher" -platform xcb >/dev/null 2>&1; then
    echo "$label accepted an X11 platform override." >&2
    exit 1
  fi
}

check_launcher "AppImage AppRun" "$STAGE/AppRun"
check_launcher "Flatpak zlaf-studio-launcher" "$STAGE/zlaf-studio-launcher"
echo 'Wayland-only native C++23 launcher checks passed (AppRun + zlaf-studio-launcher).'
